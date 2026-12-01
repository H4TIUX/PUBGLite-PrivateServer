#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include "game/FfaRemoteMotion.h"
#include <tuple>
#include "game/WeaponShotIntervals.h"
#include "game/WeaponWire.h"

namespace ogbg::game::ffa {
struct RemoteShotView {
    std::uint32_t rotation = 0;
    std::optional<std::array<std::uint16_t, 3>> aimOffsets;
};

// A server-owned combat snapshot. Actor references are resolved separately for
// each observer; owning-client NetGUIDs must never be copied to another peer.
struct RemoteCombat {
    std::uint64_t instance=0,reloadSequence=0,fireSequence=0,shotSequence=0;
    std::uint32_t view=0;
    std::optional<RemoteShotView> shotView;
    std::optional<std::array<std::uint16_t, 3>> aimOffsets;
    int movementState = 1 << 3;
    int item=0,magazine=0,capacity=0,fireMode=0,reloadMethod=0,ammoToReload=0;
    bool firing=false,reloading=false,cycling=false;
    bool aimingDownSight=false,shoulderFiring=false;
    std::uint8_t zoom=0;
    auto key()const{return std::tie(instance,reloadSequence,fireSequence,shotSequence,item,
        magazine,capacity,fireMode,reloadMethod,ammoToReload,firing,reloading,cycling,aimingDownSight,shoulderFiring,zoom);}
    bool operator==(const RemoteCombat& other)const{
        return key()==other.key()&&view==other.view&&aimOffsets==other.aimOffsets&&movementState==other.movementState;
    }
    bool operator!=(const RemoteCombat& other)const{return !(*this==other);}
    int simulatedStates()const{return movementState|(firing?128:0)|(reloading?256:0)|(aimingDownSight?(1<<9):0)|(shoulderFiring?(1<<29):0);}
    int freshWeaponState() const {
        if (reloading) return 7;
        if (cycling) return 10; // PostFire
        return firing ? 6 : 2;
    }
};

class RemoteCombatPulse {
    using Clock = std::chrono::steady_clock;
    static constexpr auto kShortFire = std::chrono::milliseconds(50);
    Clock::time_point end_{};
    Clock::time_point cycleStart_{}, cycleEnd_{};
    int startingMagazine_ = 0;
    std::optional<RemoteShotView> pulseView_;

    static void applyView(RemoteCombat& state, const RemoteShotView& view) {
        state.view = view.rotation;
        state.aimOffsets = view.aimOffsets;
    }

public:
    RemoteCombat present(RemoteCombat state, const std::optional<RemoteCombat>& previous,
                         Clock::time_point now) {
        const bool sameWeapon = previous && state.instance && state.instance == previous->instance &&
            state.item == previous->item;
        const bool newFire = !sameWeapon || state.fireSequence != previous->fireSequence;
        const bool confirmedShot = sameWeapon && state.shotSequence && state.shotSequence != previous->shotSequence;
        if (!sameWeapon || state.reloading) {
            end_ = {};
            pulseView_.reset();
            cycleStart_ = {};
            cycleEnd_ = {};
        } else if (state.firing) {
            end_ = {};
            if (confirmedShot && state.shotView) applyView(state, *state.shotView);
        } else if ((newFire && state.magazine < previous->magazine) || confirmedShot) {
            // A single shot can start and stop in one receive tick. Keep its
            // fire state visible while the observer receives the ammo update.
            startingMagazine_ = (std::max)(previous->magazine, state.magazine);
            pulseView_ = confirmedShot ? state.shotView : std::nullopt;
            end_ = now + kShortFire;
        }
        if (now < end_) {
            state.firing = true;
            state.magazine = startingMagazine_;
            if (pulseView_) applyView(state, *pulseView_);
        }
        // The S1897 pumps if another shell can be chambered. Give Fire its
        // own client frame before starting the native post-fire cue.
        if (state.item == 104002 && state.firing && !state.reloading && newFire &&
            state.magazine > 1) {
            const auto interval = std::chrono::duration<float>(training::weaponShotInterval(state.item));
            cycleStart_ = now + kShortFire;
            cycleEnd_ = now + std::chrono::duration_cast<Clock::duration>(interval);
        }
        state.cycling = state.item == 104002 && now >= cycleStart_ && now < cycleEnd_;
        return state;
    }
};

inline void writeRemoteControlRotation(net::BitWriter& props, std::uint32_t view, unsigned handle = 86) {
    props.writeIntPacked(handle);
    for (const auto angle : {view & 65535u, view >> 16, 0u}) {
        props.writeBit(angle != 0);
        if (angle) props.writeIntWrapped(static_cast<int>(angle), 65536);
    }
}

inline void remoteCombatPawn(net::BitWriter& w,const RemoteCombat& state,
                             std::uint32_t observerWeapon,bool reloadChanged=true){
    net::BitWriter props(160);props.writeBit(0);
    if (state.aimOffsets) {
        props.writeIntPacked(50); // AimOffsets
        for (const auto angle : *state.aimOffsets) props.writeIntWrapped(angle, 65536);
    }
    props.writeIntPacked(65);props.writeUInt8(state.zoom);
    writeRemoteControlRotation(props, state.view);
    props.writeIntPacked(87);props.writeInt32(state.simulatedStates());
    props.writeIntPacked(0);weapon::content(w,props,true);
    if(!reloadChanged)return;
    // The stock character reload RPC is shared with the owning reload path.
    net::BitWriter args(64);args.writeBit(state.reloading);
    if(state.reloading)args.writeIntPacked(observerWeapon);
    net::BitWriter rpc(96);rpc.writeIntWrapped(112,172);
    rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));
    rpc.serializeBits(args.data(),args.numBits());weapon::content(w,rpc,false);
}

inline void remoteCombatWeapon(net::BitWriter& w,const RemoteCombat& state,
                               bool startReload,bool sendFreshState){
    // Measured original STExtraShootWeapon FRepLayout. These observer fields
    // do not create an owning inventory entry or invoke owning ammo RPCs.
    net::BitWriter props(128);props.writeBit(0);
    props.writeIntPacked(54);props.writeInt32(state.magazine);
    props.writeIntPacked(55);props.writeInt32(state.capacity);
    props.writeIntPacked(56);props.writeUInt8(static_cast<unsigned char>(state.fireMode));
    props.writeIntPacked(0);weapon::content(w,props,true);
    if(sendFreshState)weapon::freshState(w,state.freshWeaponState(),38);
    if(startReload){
        net::BitWriter method(16);method.writeBit(state.reloadMethod!=0);
        if(state.reloadMethod)method.writeUInt8(static_cast<unsigned char>(state.reloadMethod));
        weapon::rpc(w,33,method);
        net::BitWriter animation(64);animation.writeBit(1);
        animation.writeIntWrapped(state.reloadMethod?0:1,4);
        animation.writeBit(1);animation.writeUInt32(static_cast<std::uint32_t>(state.ammoToReload));
        weapon::rpc(w,35,animation);
    }
}
}

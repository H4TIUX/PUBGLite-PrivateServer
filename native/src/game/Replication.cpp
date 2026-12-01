#include "game/Replication.h"

#include <fstream>
#include <cstdlib>

#include "core/Log.h"
#include "game/ReplicationCapture.h"
#include "game/InventoryWire.h"
#include "game/NativeTrainingStartup.h"

namespace ogbg::game {
namespace {

// bin/replay.bin v2: per source datagram u32 timeMs, u16 bunchCount, then per bunch u16 channel,
// u16 flags, u32 bits and the payload bytes (research/extract_capture.py).
std::vector<Replication::ReplayGroup> loadReplay() {
    std::vector<Replication::ReplayGroup> out;
    std::ifstream file("bin/replay.bin", std::ios::binary);
    if (!file) {
        return out;
    }
    for (;;) {
        unsigned char head[6];
        if (!file.read(reinterpret_cast<char*>(head), sizeof(head))) {
            break;
        }
        Replication::ReplayGroup group;
        group.ms = static_cast<std::uint32_t>(head[0]) | static_cast<std::uint32_t>(head[1]) << 8 |
                   static_cast<std::uint32_t>(head[2]) << 16 | static_cast<std::uint32_t>(head[3]) << 24;
        const std::size_t count = head[4] | head[5] << 8;
        for (std::size_t i = 0; i < count; ++i) {
            unsigned char bh[8];
            if (!file.read(reinterpret_cast<char*>(bh), sizeof(bh))) {
                return out;
            }
            Replication::ReplayBunch bunch;
            bunch.channel = bh[0] | bh[1] << 8;
            bunch.flags = bh[2] | bh[3] << 8;
            bunch.bits = static_cast<std::uint32_t>(bh[4]) | static_cast<std::uint32_t>(bh[5]) << 8 |
                         static_cast<std::uint32_t>(bh[6]) << 16 | static_cast<std::uint32_t>(bh[7]) << 24;
            const std::size_t bytes = (bunch.bits + 7) / 8;
            bunch.payload.resize(bytes);
            if (!file.read(reinterpret_cast<char*>(bunch.payload.data()), bytes)) {
                return out;
            }
            group.bunches.push_back(std::move(bunch));
        }
        out.push_back(std::move(group));
    }
    return out;
}

}  // namespace

namespace {

// The recording is another player's session. Replaying its movement-component updates onto our
// player makes the character act on its own: it climbs into vehicles and throws punches the user
// never asked for. The client's own movement is already driven by ClientAckGoodMove, so the
// recorded CharacterMovementComponent traffic is dropped. Content block header is
// bHasRepLayout(1) bIsActor(1) then the packed netguid (datachannel_418.cpp:2688); guid 16 is the
// movement component in this recording, measured over every server content block.
bool isRecordedMovement(const Replication::ReplayBunch& bunch) {
    if (bunch.channel == 0 || bunch.bits < 10 || bunch.payload.empty()) {
        return false;
    }
    const auto bit = [&bunch](std::size_t at) {
        return (bunch.payload[at >> 3] >> (at & 7)) & 1;
    };
    if (bit(0) != 0 || bit(1) != 0) {
        return false;  // RepLayout block or the channel's own actor, not a component RPC/update
    }
    std::uint32_t guid = 0;
    std::size_t at = 2;
    for (int chunk = 0; chunk < 5 && at + 8 <= bunch.bits; ++chunk, at += 8) {
        unsigned byte = 0;
        for (int i = 0; i < 8; ++i) {
            byte |= bit(at + i) << i;
        }
        guid |= (byte >> 1) << (7 * chunk);
        if ((byte & 1) == 0) {
            return guid == 16;
        }
    }
    return false;
}

}  // namespace

void Replication::emitGroup(const ReplayGroup& group) {
    for (const ReplayBunch& source : group.bunches) {
        if (isRecordedMovement(source)) {
            continue;
        }
        if (nativeActors_ && (source.channel < 4 || source.channel == 28 || source.channel == 48)) {
            continue;
        }
        net::UeNetConnection::Bunch bunch;
        bunch.chIndex = source.channel;
        if (nativeActors_) {
            if (source.channel == 4) bunch.chIndex = 50;
            else if (source.channel == 5) bunch.chIndex = 51;
        }
        bunch.chType = source.channel == 0 ? net::UeNetConnection::kChTypeControl
                                           : net::UeNetConnection::kChTypeActor;
        bunch.open = source.flags & 1;
        bunch.close = source.flags & 2;
        bunch.reliable = source.flags & 4;
        bunch.partial = source.flags & 8;
        bunch.partialInitial = source.flags & 16;
        bunch.partialFinal = source.flags & 32;
        bunch.hasPackageMapExports = source.flags & 64;
        bunch.hasMustBeMappedGuids = source.flags & 128;
        if (nativeActors_) {
            connection_.registerReplayActor(bunch.chIndex, source.payload.data(), source.bits, source.flags);
        }
        const std::vector<unsigned char>& payload = source.payload;
        const std::uint32_t bits = source.bits;
        if (!connection_.queueBunch(bunch, [&payload, bits](net::BitWriter& writer) {
                writer.serializeBits(payload.data(), bits);
            })) {
            connection_.close("replay bunch did not fit a datagram");
            return;
        }
    }
    connection_.flush();
}

void Replication::onHello() {
    nativeControl_ = std::getenv("LITE_CPP_NATIVE_STARTUP") != nullptr;
    const char* startup=std::getenv("LITE_CPP_NATIVE_STARTUP");
    nativeActors_=startup && std::string(startup)=="full";
    if (nativeActors_) {
        ogbg::log::info("replication", "native startup: recorded session loading disabled");
        return;
    }
    groups_ = loadReplay();
    if (groups_.empty()) {
        return;
    }
    for (const auto& group : groups_) for (const auto& bunch : group.bunches) {
        if ((bunch.flags & 64) && !connection_.reserveBootstrapObjects(bunch.payload.data(), bunch.bits)) {
            connection_.close("invalid bootstrap object exports");
            return;
        }
    }
    ogbg::log::info("replication", "replaying the engine dialog (" +
                                       std::to_string(groups_.size()) + " datagrams) for " +
                                       connection_.address());
    if (!nativeControl_) emitGroup(groups_[0]);
}

void Replication::onLoginMessage() {
    if (!nativeActors_ && groups_.size() > 1) {
        emitGroup(groups_[1]);
    }
}

void Replication::onJoin() {
    if (sent_) {
        return;
    }
    sent_ = true;
    if(nativeActors_){
        nativeStartup_=std::make_unique<NativeTrainingStartup>(connection_,playerName_,lateJoinAtTables_,ffaPlayerId_,bodieSeat_,bodieSidesSwapped_,matchAppearance_);actorStart_=std::chrono::steady_clock::now();
        const bool started = erangelObserver_ ? nativeStartup_->startErangelObserver(observerStart_()) : nativeStartup_->start();
        if(!started)connection_.close("native controller startup failed");
        else {nativePawn_=nativeStartup_->pawn();nativePhase_=1;ogbg::log::info("startup","controller generated; waiting for client readiness");}return;
    }
    if (groups_.size() > 2) {
        actorPhase_ = true;
        replayAt_ = 2;
        actorBaseMs_ = groups_[2].ms;
        actorStart_ = std::chrono::steady_clock::now();
        return;
    }
    openPlayerControllerChannel();
}

void Replication::tick(const ffa::RoundClock& clock) {
    if(nativeActors_ && sent_ && (nativePawn_ || erangelObserver_) && !connection_.isClosed()){
        const auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-actorStart_).count();
        if(elapsed>=nativePings_*5000){NativeTrainingStartup::ping(connection_,++nativePings_);connection_.flush();}
    }
    if(nativeActors_ && nativeStartup_ && !connection_.isClosed()){
        nativeStartup_->tickBattleRoyaleDescentPresentation();
        if (nativePhase_ >= 4 && !matchId_.empty() && matchId_ != publishedMatchId_ &&
            nativeStartup_->publishMatchId(matchId_))
            publishedMatchId_ = matchId_;
        const bool sharedFfa = std::getenv("LITE_CPP_TEST_PERIVERKA_FFA") &&
                               std::getenv("LITE_CPP_TEST_FFA_SHARED_CLOCK");
        const auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-actorStart_).count();
        if(nativePhase_==1 && (connection_.nativeControllerReady()||elapsed>=5000)){
            if (erangelObserver_) {
                if (!nativeStartup_->spawnPlayerState(true)) { connection_.close("native observer state startup failed"); return; }
                nativePhase_ = 3;
            } else {
                if(!nativeStartup_->spawnPawn()){connection_.close("native pawn startup failed");return;}
                nativePhase_=2;ogbg::log::info("startup","pawn generated; waiting for client possession");
            }
        }else if(nativePhase_==2 && (connection_.nativePossessionReady()||elapsed>=10000)){
            if(!nativeStartup_->spawnPlayerState()){connection_.close("native player-state startup failed");return;}nativePhase_=3;ogbg::log::info("startup","player state generated after possession stage");
        }else if(nativePhase_==3){
            if(!nativeStartup_->spawnWorldState(clock,matchId_, erangelObserver_)){connection_.close("native world-state startup failed");return;}
            publishedMatchId_ = matchId_;
            nativeWorldStart_=std::chrono::steady_clock::now();
            if (erangelObserver_) {
                if (!nativeStartup_->enterErangelObserver(observerStart_())) { connection_.close("native observer camera startup failed"); return; }
                observerStart_ = {};
                nativePhase_ = 5;
                ogbg::log::info("observer", "Erangel observer world ready");
                return;
            }
            ogbg::log::info("startup",std::getenv("LITE_CPP_MATCH_ERANGEL_BR")
                ? "Erangel game state generated; waiting for Battle Royale preparation"
                : std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")
                ? "Experimental FFA game-state export queued; DM rules require verification"
                : "Training game state generated; world begun play and match in progress");
            if(!NativeTrainingStartup::retryPossession(
                connection_,nativePawn_,true,!sharedFfa||!connection_.nativePossessionReady())){
                connection_.close("native world readiness failed");return;
            }
            if(!NativeTrainingStartup::configurePerspective(connection_)){connection_.close("native initial perspective failed");return;}
            nativePhase_=4;
            if(groups_.size()>5){
                actorPhase_=true;
                replayAt_=5;
                actorBaseMs_=groups_[5].ms>static_cast<std::uint32_t>(elapsed+300)?groups_[5].ms-static_cast<std::uint32_t>(elapsed+300):0;
            }
            connection_.flush();
        }else if(nativePhase_==4 && elapsed>=12000){
            if (std::getenv("LITE_CPP_MATCH_ERANGEL_BR") && !matchId_.empty() &&
                !nativeStartup_->publishBattleRoyaleHudIdentity(matchId_)) {
                connection_.close("native Erangel HUD identity failed");
                return;
            }
            if(std::getenv("LITE_CPP_TEST_PERIVERKA_WEAPON_START")){
                // The assigned spawn already sets the table-facing view. Players
                // can move and aim before the shared countdown is ready.
                if(!sharedFfa&&!nativeStartup_->configureReadyView()){
                    connection_.close("native ready view failed");return;
                }
            }
            else if(!bodieSeat_&&std::getenv("LITE_CPP_TEST_LOOK_AT_LOOT"))connection_.testTrainingLook();
            if(std::getenv("LITE_CPP_TEST_EQUIP")&&!connection_.testTrainingEquip())
                ogbg::log::warn("startup","test weapon fixture could not be equipped");
            connection_.flush();nativePhase_=5;
            ogbg::log::info("startup","native initial state complete; gameplay verification required");
        }
        if(nativePhase_>=4&&!erangelObserver_&&!(std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")&&std::getenv("LITE_CPP_TEST_FFA_SHARED_CLOCK"))){
            const auto seconds=static_cast<unsigned>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now()-nativeWorldStart_).count());
            if(seconds>nativeWorldSeconds_){nativeWorldSeconds_=seconds;if(std::getenv("LITE_CPP_TEST_FFA_WARMUP")&&seconds>=12&&seconds<=30)ogbg::log::info("ffa-probe","world elapsed="+std::to_string(seconds)+" ready="+std::to_string(seconds<15?15-static_cast<int>(seconds):((std::getenv("LITE_CPP_TEST_FFA_FAST_TRANSITION")&&seconds>=16)||(seconds>=23&&std::getenv("LITE_CPP_TEST_FFA_DELAY_RESET"))||(seconds>=20&&!std::getenv("LITE_CPP_TEST_FFA_DELAY_RESET")&&std::getenv("LITE_CPP_TEST_FFA_READY_RESET"))?-1:0)));if(!nativeStartup_->tickWorld(seconds)){connection_.close("native world clock update failed");return;}if(seconds>=15&&!ffaFightSpawnScheduled_&&std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")&&std::getenv("LITE_CPP_TEST_FFA_FIGHT_SPAWN")){ffaFightSpawnScheduled_=true;connection_.schedulePeriverkaFightStart();}connection_.flush();}
        }
    }
    if (!actorPhase_ || connection_.isClosed()) {
        return;
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - actorStart_)
                             .count();
    // Diagnostic only: isolate the bootstrap from later recorded player actions.
    // The default remains unchanged until a real gameplay trial validates a boundary.
    const char* limitText = std::getenv("LITE_HEADLESS_REPLAY_LIMIT_MS");
    if (limitText && *limitText) {
        char* end = nullptr;
        const long limit = std::strtol(limitText, &end, 10);
        if (end && *end == '\0' && limit >= 1000 && elapsed >= limit) {
            actorPhase_ = false;
            if(std::getenv("LITE_CPP_TEST_LOOK_AT_LOOT")) connection_.testTrainingLook();
            if(std::getenv("LITE_CPP_TEST_EQUIP")) connection_.testTrainingEquip();
            // Isolated compatibility experiment: synthesize a NEW inventory update from
            // semantic C++ state. No recorded gameplay packet, no client helper. The
            // frozen Training bootstrap creates BackpackComponent GUID 8 on ch2.
            // This is NOT a pickup/equip implementation and is never enabled normally.
            if (std::getenv("LITE_CPP_TEST_INVENTORY")) {
                const auto item=inventory::m416(1001);
                net::BitWriter state(4096);
                inventory::delta(state,2,{{1,item,0x7ffffe}});
                net::UeNetConnection::Bunch update;
                update.chIndex=2;update.chType=net::UeNetConnection::kChTypeActor;
                update.reliable=true;update.hasMustBeMappedGuids=true;
                const bool queued=connection_.queueBunch(update,[&state](net::BitWriter&w){
                    inventory::u16(w,1);w.writeIntPacked(7);
                    w.writeBit(1);w.writeBit(0);w.writeIntPacked(8);w.writeBit(0);w.writeIntPacked(7);
                    w.writeIntPacked(static_cast<std::uint32_t>(state.numBits()));w.serializeBits(state.data(),state.numBits());
                });
                connection_.flush();
                ogbg::log::info("inventory",std::string("generated inventory probe queued=")+(queued?"true":"false")+
                    " backpack=8 item=101004 instance=1001 count=1 payload_bits="+std::to_string(state.numBits()));
            }
            ogbg::log::info("replication", "diagnostic replay limit reached at " + std::to_string(elapsed) + " ms");
            return;
        }
    }
    const std::size_t maxGroup = nativeActors_ ? (groups_.size() < 44 ? groups_.size() : 44) : groups_.size();
    while (replayAt_ < maxGroup &&
           static_cast<std::int64_t>(groups_[replayAt_].ms) - actorBaseMs_ <= elapsed) {
        emitGroup(groups_[replayAt_++]);
        if (connection_.isClosed()) {
            return;
        }
    }
    if (replayAt_ >= maxGroup) {
        actorPhase_ = false;
        ogbg::log::info("replication", "engine replay finished for " + connection_.address());
    }
}

void Replication::openPlayerControllerChannel() {
    // Fallback when no capture is present: the measured player-controller open sequence.
    for (const capture::Bunch& source : capture::kBunches) {
        if (source.channel != kPlayerControllerChannel) {
            continue;
        }
        net::UeNetConnection::Bunch bunch;
        bunch.chIndex = source.channel;
        bunch.chType = net::UeNetConnection::kChTypeActor;
        bunch.open = source.open;
        bunch.close = source.close;
        bunch.reliable = source.reliable;
        bunch.partial = source.partial;
        bunch.partialInitial = source.partialInitial;
        bunch.partialFinal = source.partialFinal;
        bunch.hasPackageMapExports = source.hasExports;
        bunch.hasMustBeMappedGuids = source.mustBeMapped;
        if (!connection_.queueBunch(bunch, [&source](net::BitWriter& writer) {
                writer.serializeBits(source.data, source.bits);
            })) {
            connection_.close("player controller bunch did not fit a datagram");
            return;
        }
        connection_.flush();
    }
    ogbg::log::info("replication",
                    "player controller channel " + std::to_string(kPlayerControllerChannel) +
                        " opened from the measured engine capture for " + connection_.address());
}

void Replication::onChannelFailure(std::int32_t chIndex) {
    if (chIndex == kPlayerControllerChannel) {
        ogbg::log::error("replication",
                         "the client could not spawn the player controller on channel " +
                             std::to_string(chIndex) + "; it stays without an actor of its own");
        return;
    }
    ogbg::log::warn("replication", "channel " + std::to_string(chIndex) +
                                       " failed on the client but is not ours");
}

}  // namespace ogbg::game

#pragma once
#include <algorithm>
#include <atomic>
#include "game/PeriverkaReadyArea.h"
#include "game/PeriverkaSpawns.h"
#include "game/PeriverkaMovementBaseData.h"
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <random>
#include <string>
#include "core/Log.h"
#include "game/NativeControllerStartupWire.h"
#include "game/BodieTeamRules.h"
#include "game/InventoryWire.h"
#include "game/TrainingAvatarWire.h"
#include "game/TrainingRepMovementWire.h"
#include "game/FfaScoreProbe.h"
#include "game/FfaClockWire.h"
#include "game/FfaItemNotifyWire.h"
#include "game/FfaFatalNoticeWire.h"
#include "game/FfaPersonalMedals.h"
#include "game/FfaRemoteWeaponWire.h"
#include "game/FfaPeekState.h"
#include "game/ErangelBattleRoyale.h"
#include "game/ErangelPeerVisibility.h"
#include "game/ErangelRemoteDescentWire.h"
#include "game/ErangelObserverMap.h"
#include "game/ErangelSupplyWire.h"
#include "game/TrainingRifles.h"
#include "game/WeaponWire.h"

namespace ogbg::game {
// Semantic Lite Training startup. No capture file, packet arrays or recorded timings.
class NativeTrainingStartup {
    using Connection=net::UeNetConnection;
    using Writer=net::BitWriter;
    struct Ref {std::uint32_t guid=0,outer=0,checksum=0;std::string path;unsigned flags=5;};
    Connection& c_;
    std::string name_;
    unsigned observerFollowId_ = 0;
    std::uint32_t observerRemoteStateArch_ = 0;
    std::optional<std::uint8_t> observerPingSent_;
    std::optional<std::uint32_t> observerFollowView_;
    std::optional<std::uint32_t> observerFollowRidingState_;
    std::chrono::steady_clock::time_point observerLastFollowView_{};
    std::chrono::steady_clock::time_point observerLastFollowAnchor_{};
    std::uint32_t publishedObserverActor_ = 0;
    Connection::ObserverCameraMode publishedObserverMode_ = Connection::ObserverCameraMode::Follow;
    std::vector<erangel::ObserverMapPlayer> observerMapPlayers_;
    struct ObserverPlayerState { std::uint32_t actor=0;int channel=0; };
    std::map<unsigned,ObserverPlayerState> observerPlayerStates_;
    std::vector<unsigned char> observerInventoryPublished_;
    std::size_t observerInventoryBits_=0;
    training::AvatarAppearance appearance_;
    bool useClothingAssociations_;

    unsigned ffaPlayerId_;
    unsigned bodieTeam_;
    std::optional<std::size_t> bodieSeat_;
    bool bodieSidesSwapped_;
    ffa::ReadySpawn readySpawn_=ffa::readySpawn(0);
    ffa::ReadySpawn roundReadySpawn_=readySpawn_;
    static bool useReadyArea(){const char* map=std::getenv("LITE_CPP_TEST_MAP");return map&&std::string(map)=="periverka"&&std::getenv("LITE_CPP_TEST_PERIVERKA_WEAPON_START");}
    static unsigned compressedAngle(float degrees){return static_cast<unsigned>(std::lround(degrees*65536.f/360.f))&65535u;}

    std::uint32_t pc_=0,pawn_=0,bag_=0,pcArch_=0,pawnArch_=0,bagClass_=0,move_=0,hudClass_=0,state_=0,stateArch_=0;
    std::vector<Ref> refs_;
    std::vector<std::uint32_t> controllerComponents_;
    Writer initialBag_{kControllerStartupBufferBits};
    std::uint32_t attributes_=0,avatar_=0,weaponManager_=0,skill_=0,breathe_=0;
    bool worldReady_=false;
    std::uint32_t ffaGameState_=0;
    std::uint32_t ffaItemNotify_=0;
    std::uint32_t battleRoyaleAircraft_=0;
    bool battleRoyaleAircraftOpen_=false;
    float battleRoyaleAircraftYaw_=0.f;
    enum class SupplyVisual { Plane, FallingCrate, GroundedCrate, Smoke };
    std::array<bool, 3 * erangel::kMaximumSupplyFlights + 1> supplyActors_{};
    std::uint32_t battleRoyaleSkydive_=0;
    std::uint32_t battleRoyaleSkydiveClass_=0;
    std::optional<std::array<float,8>> battleRoyaleRoute_;
    using BattleRoyaleZoneStage = std::pair<std::size_t, bool>;
    std::optional<BattleRoyaleZoneStage> battleRoyaleZoneNotice_;
    enum class DescentState : unsigned { Idle, Skydiving, Opening, Gliding, Collapsing };
    std::optional<DescentState> battleRoyaleDescentTransition_;
    bool battleRoyaleWaitForLandingMontage_ = false;
    std::optional<BattleRoyaleRound::PlayerPhase> battleRoyaleDescentControllerPhase_;
    net::ReliableAckBarrier battleRoyaleDescentControllerBarrier_;
    bool battleRoyaleDescentControllerQueued_=false;
    std::optional<std::chrono::steady_clock::time_point> battleRoyaleExitCorrectionAt_;
    bool battleRoyalePreservedOwningPawn_ = false;
    bool battleRoyaleAttachedToAircraft_ = false;
    bool battleRoyaleCanJumpSent_ = false;
    std::optional<std::chrono::steady_clock::time_point> battleRoyaleBoardCorrectionAt_;
    std::chrono::steady_clock::time_point battleRoyaleDescentTransitionAt_{};
    bool lateJoinPromptVisible_=false;
    struct RemoteWeaponActor {ffa::RemoteWeapon state;std::uint32_t actor=0;int channel=0;std::map<int,std::pair<int,std::uint64_t>> attachments;};
    struct RemotePawn {
        std::uint32_t pawn=0,avatar=0,weaponManager=0,skillManager=0,movementBase=0;
        std::uint32_t teamState=0;
        int teamStateChannel=0;
        int observerKills=-1;
        unsigned team=0;
        int channel=0,weaponBagLevel=-1,boostSkill=-1,boostPropChannel=0;
        std::uint8_t pose=0,movementMode=0;
        std::int8_t peek=0;
        bool fullModel=false,dead=false;
        int gender=0;
        float position[3]{};
        std::uint32_t skydive=0,skydiveClass=0;
        std::optional<BattleRoyaleRound::PlayerPhase> battleRoyalePhase;
        DescentState descentState=DescentState::Idle;
        std::chrono::steady_clock::time_point descentOrigin{},descentPhaseAt{};
        bool airborne=false;
        bool packedParachuteVisible=false;
        std::map<std::string,RemoteWeaponActor> weapons;
        std::optional<ffa::RemoteCombat> combat;
        ffa::RemoteCombatPulse combatPulse;
    };
    std::map<unsigned,RemotePawn> remotePawns_;
    std::map<std::string,std::uint32_t> testRemoteMovementBases_;
    int pawnChannel_=3,nextRemotePawnChannel_=1000,testRespawnCount_=0;
    int testRemoteWeaponChannel_=3000,testRemoteWeaponOperation_=0;
    std::uint32_t testFfaSharedArch_=0;
    std::vector<std::uint32_t> testFfaSharedActors_;
    std::vector<int> testFfaSharedRowIds_;
    bool exportRef(const Ref& ref) {
        refs_.push_back(ref);return true;
    }
    std::uint32_t asset(const char*package,const char*name,std::uint32_t checksum) {
        auto p=c_.allocateObject(0,package,false),a=c_.allocateObject(p,name,false);
        if(!p||!a||!exportRef({p,0,0,package,5})||!exportRef({a,p,checksum,name,5}))return 0;return a;
    }
    std::uint32_t component(std::uint32_t owner,const char*name,std::uint32_t checksum) {
        auto id=c_.allocateObject(owner,name,true);if(!id||!exportRef({id,owner,checksum,name,7}))return 0;return id;
    }
    static void vector(Writer&w,float x,float y,float z) {
        int values[]={static_cast<int>(std::round(x*10)),static_cast<int>(std::round(y*10)),static_cast<int>(std::round(z*10))};
        unsigned maximum=0;for(auto v:values)maximum=(std::max)(maximum,static_cast<unsigned>(std::abs(v)));
        unsigned bit=0;while(bit<22 && (1u<<(bit+1))<=maximum)++bit;
        w.writeIntWrapped(bit,24);const int bias=1<<(bit+1);for(auto v:values)w.writeIntWrapped(v+bias,1<<(bit+2));
    }
    static void rawVector(Writer&w,float x,float y,float z){w.writeFloat(x);w.writeFloat(y);w.writeFloat(z);}
    static float testFallStartZ(){
        const char* text=std::getenv("LITE_CPP_TEST_FALL_START");char* end=nullptr;
        const float value=text?std::strtof(text,&end):0.f;
        return end&&*end=='\0'&&std::isfinite(value)&&value>=800.f&&value<=10000.f?value:3600.f;
    }
    static void block(Writer&w,const Writer&body,bool props=true,bool actor=true,std::uint32_t component=0,std::uint32_t cls=0){
        w.writeBit(props);w.writeBit(actor);
        if(!actor){w.writeIntPacked(component);w.writeBit(cls==0);if(cls)w.writeIntPacked(cls);}
        w.writeIntPacked(static_cast<std::uint32_t>(body.numBits()));w.serializeBits(body.data(),body.numBits());
    }
    static void rpc(Writer&w,int field,const Writer&params,int fieldCount=268){Writer body(1024);body.writeIntWrapped(field,fieldCount);body.writeIntPacked(static_cast<std::uint32_t>(params.numBits()));body.serializeBits(params.data(),params.numBits());block(w,body,false);}
    bool actor(int channel,std::uint32_t id,std::uint32_t archetype,bool controller,const Writer&properties,
               const ffa::Spawn* arenaSpawn=nullptr){
        Connection::Bunch b;b.chIndex=channel;b.chType=Connection::kChTypeActor;b.reliable=true;b.open=true;b.hasMustBeMappedGuids=true;
        if(controller){b.open=false;b.partial=true;b.partialFinal=true;}
        const bool withBackpack = controller && bagClass_;
        const auto writePayload=[&](Writer&w){inventory::u16(w,withBackpack?2:1);w.writeIntPacked(archetype);if(withBackpack)w.writeIntPacked(bagClass_);w.writeIntPacked(id);w.writeIntPacked(archetype);
            w.writeBit(1);
            // Isolated diagnostics only: start near the Training map water plane.
            if(arenaSpawn)vector(w,arenaSpawn->x,arenaSpawn->y,arenaSpawn->z);
            else if(!controller&&std::getenv("LITE_CPP_TEST_COVER_START")&&std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND"))vector(w,49170.f,32300.f,1189.59f);
            else if(!controller&&std::getenv("LITE_CPP_TEST_FALL_START")&&std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND"))vector(w,45212.4f,20389.5f,testFallStartZ());
            else if (!controller && bodieTeam_) {
                const auto& spawn = bodieSpawn();
                vector(w, spawn.x, spawn.y, spawn.z);
            }
            else if(!controller&&std::getenv("LITE_CPP_TEST_MAP")&&std::string(std::getenv("LITE_CPP_TEST_MAP"))=="periverka"){
                if(useReadyArea())vector(w,readySpawn_.x,readySpawn_.y,readySpawn_.z);
                else vector(w,38162.7f,49420.6f,220.6f);
            }
            else if(!controller&&std::getenv("LITE_CPP_TEST_MAP")&&std::string(std::getenv("LITE_CPP_TEST_MAP"))=="miramar")vector(w,475508.0f,221161.6f,3826.6f);
            else if(!controller&&std::getenv("LITE_CPP_TEST_ERANGEL")){
                const auto spawn = erangel::preparationSpawn(ffaPlayerId_);
                vector(w,spawn.x,spawn.y,spawn.z);
            }
            else if(std::getenv("LITE_CPP_TEST_WATER_START"))vector(w,11220.7f,18494.9f,-450.0f);
            else if(!controller&&std::getenv("LITE_CPP_TEST_TRAINING_WEAPON_START"))vector(w,43030.f,20399.8f,720.f);
            else if(!controller&&std::getenv("LITE_CPP_TEST_M762_START"))vector(w,43035.0f,21007.6f,720.0f);
            else if(!controller&&std::getenv("LITE_CPP_TEST_GRENADE_START"))vector(w,47305.0f,30340.0f,720.0f);
            else if(!controller&&std::getenv("LITE_CPP_TEST_PILLS_START"))vector(w,46080.0f,20990.4f,750.0f);
            else if(!controller&&std::getenv("LITE_CPP_TEST_DRINK_START"))vector(w,45973.0f,21135.0f,750.0f);
            else if(!controller&&std::getenv("LITE_CPP_TEST_BAG_START"))vector(w,43500.5f,19690.0f,740.0f);
            else if(!controller&&std::getenv("LITE_CPP_TEST_HELMET_START"))vector(w,43516.2f,20945.0f,740.0f);
            else if(!controller&&std::getenv("LITE_CPP_TEST_VEST_START"))vector(w,43511.1f,21500.0f,730.0f);
            else if(!controller&&std::getenv("LITE_CPP_TEST_WALL_START"))vector(w,42546.7f,21069.4f,800.6f);
            else if(controller)vector(w,45000,20240,802);else vector(w,45212.4f,20389.5f,721.5f);
            const auto yaw = bodieTeam_ ? bodieYaw() :
                useReadyArea() ? compressedAngle(readySpawn_.yaw) : controller ? 16819 : 16111;
            const bool sendPitch = controller && !bodieTeam_;
            w.writeBit(1);w.writeBit(sendPitch);
            if(sendPitch)w.writeIntWrapped(useReadyArea()?compressedAngle(readySpawn_.pitch):64600,65536);
            w.writeBit(1);w.writeIntWrapped(yaw,65536);
            w.writeBit(0);w.writeBit(0);w.writeBit(0);
            if(controller){w.writeString("0.1.0.0");w.writeUInt8(0);}block(w,properties);
            if(withBackpack){Writer empty(1);for(auto component:controllerComponents_)block(w,empty,false,false,component);block(w,initialBag_,true,false,bag_,bagClass_);}
            if(channel==pawnChannel_){
                Writer active(32);active.writeBit(0);active.writeIntPacked(1);active.writeBit(1);active.writeIntPacked(0);block(w,active,true,false,move_);
                Writer attrs(512);training::attributes(attrs);block(w,attrs,true,false,attributes_);
                Writer empty(1);block(w,empty,false,false,weaponManager_);
                if (std::getenv("LITE_CPP_NATIVE_AVATAR")) {
                    Writer model(4096);
                    const bool battleRoyale = std::getenv("LITE_CPP_MATCH_ERANGEL_BR") != nullptr;
                    training::avatar(model, appearance_, battleRoyale);
                    block(w, model, true, false, avatar_);
                }
                Writer skill(64);skill.writeBit(0);skill.writeIntPacked(1);skill.writeBit(1);skill.writeIntPacked(2);skill.writeBit(1);skill.writeIntPacked(0);block(w,skill,true,false,skill_);block(w,empty,false,false,breathe_);
            }
        };
        if (!controller) return c_.queueBunch(b, writePayload);
        Writer payload(kControllerStartupBufferBits);
        writePayload(payload);
        return queueControllerStartupPayload(c_, b, payload);
    }
public:
    NativeTrainingStartup(Connection&connection,std::string name,bool lateJoinAtTables=false,unsigned ffaPlayerId=0,
                          std::optional<std::size_t> bodieSeat={},bool bodieSidesSwapped=false,
                          const std::optional<training::AvatarAppearance>& savedAppearance={})
        :c_(connection),name_(std::move(name)),
         appearance_(savedAppearance.value_or(training::defaultAppearance(training::maleOutfit()))),
         useClothingAssociations_(savedAppearance.has_value() || training::maleOutfit()),ffaPlayerId_(ffaPlayerId),
         bodieTeam_(bodieSeat?static_cast<unsigned>(bodie::teamForSeat(*bodieSeat)):0),
         bodieSeat_(bodieSeat),bodieSidesSwapped_(bodieSidesSwapped){
        if(useReadyArea()){
            static std::atomic<unsigned> seat{0};
            const auto assigned=seat.fetch_add(1);
            roundReadySpawn_=ffa::readySpawn(assigned);
            readySpawn_=lateJoinAtTables?ffa::lateReadySpawn(assigned):roundReadySpawn_;
        }
    }
    void setBodieSidesSwapped(bool sidesSwapped) { bodieSidesSwapped_=sidesSwapped; }
    std::size_t bodieSpawnIndex() const { return bodie::physicalSeat(*bodieSeat_,bodieSidesSwapped_); }
    unsigned bodieYaw() const { return bodie::teamForSeat(bodieSpawnIndex()) == bodie::Team::Red ? 32768 : 0; }
    const ffa::Spawn& bodieSpawn() const { return bodie::kSpawns[bodieSpawnIndex()]; }
    bool publishBodieTeammates() {
        if (!bodieTeam_) return true;
        std::vector<std::uint32_t> states{state_};
        for (const auto& [id,pawn]:remotePawns_) {
            if (pawn.teamState && pawn.team == bodieTeam_) states.push_back(pawn.teamState);
        }
        Connection::Bunch own;
        own.chIndex=4;
        own.chType=Connection::kChTypeActor;
        own.reliable=true;
        return c_.queueBunch(own,[&](Writer& w){
            Writer props(256);
            props.writeBit(0);
            props.writeIntPacked(51); // STExtraPlayerState.TeamMatePlayerStateList
            inventory::u16(props,static_cast<std::uint16_t>(states.size()));
            for (unsigned i=0;i<states.size();++i) {
                props.writeIntPacked(i+1);
                props.writeIntPacked(states[i]);
            }
            props.writeIntPacked(0);
            props.writeIntPacked(0);
            block(w,props,true);
        })&&c_.flush();
    }

    // Each connection owns one simulated pawn per other participant.
    bool testSpawnRemotePawn(const std::string& remoteName,const float (&position)[3],unsigned remoteId=1,
                             const Connection::FfaEquipmentSnapshot& initialEquipment = {},bool fullModel=false,
                             const training::AvatarAppearance* appearance=nullptr,unsigned remoteTeam=0,
                             bool namedPlayerState=false){
        if(!remoteId||!pawnArch_||remoteName.empty()||nextRemotePawnChannel_>=3000||remotePawns_.count(remoteId))return false;
        RemotePawn remoteState;
        remoteState.channel=nextRemotePawnChannel_++;
        remoteState.fullModel=fullModel;
        remoteState.team=remoteTeam;
        const bool teamPlayerState = bodieTeam_ && remoteTeam;
        const auto playerKey = bodieTeam_ ? 256u+remoteId : namedPlayerState ? 257u+remoteId : 258u;
        if (namedPlayerState && observerRemoteStateArch_) {
            const auto* global=ensureObserverPlayerState(remoteId,remoteName);
            if (!global) return false;
            remoteState.teamState=global->actor;remoteState.teamStateChannel=global->channel;
        } else if(teamPlayerState || namedPlayerState) {
            if(nextRemotePawnChannel_>=3000) return false;
            remoteState.teamStateChannel=nextRemotePawnChannel_++;
            remoteState.teamState=c_.allocateObject(0,"RemotePlayerState_"+std::to_string(remoteId)+
                "_"+std::to_string(remoteState.teamStateChannel),true);
            if(!remoteState.teamState)return false;
            Writer state(768);
            state.writeBit(0);
            state.writeIntPacked(13);state.writeIntWrapped(1,4);
            state.writeIntPacked(22);state.writeInt32(playerKey);
            state.writeIntPacked(23);state.writeString(remoteName);
            state.writeIntPacked(26);state.writeInt32(16);state.writeString(remoteName);
            state.writeIntPacked(31);state.writeInt32(teamPlayerState ? remoteTeam : remoteId);
            state.writeIntPacked(39);state.writeBit(1);
            state.writeIntPacked(54);state.writeString(remoteName);
            if (teamPlayerState) {
                state.writeIntPacked(86);state.writeInt32(remoteTeam);
            }
            state.writeIntPacked(0);
            const auto playerStateArch = observerRemoteStateArch_ ? observerRemoteStateArch_ : stateArch_;
            if(!actor(remoteState.teamStateChannel,remoteState.teamState,playerStateArch,false,state)||!c_.flush())
                return false;
        }
        auto model = appearance ? *appearance : training::defaultAppearance(true);
        remoteState.gender = model.female ? 1 : 0;
        const auto remote=c_.allocateObject(0,"RemoteProbe_"+remoteName+"_"+std::to_string(remoteState.channel),true);if(!remote)return false;
        remoteState.pawn=remote;
        if(std::getenv("LITE_CPP_TEST_FFA_HIT_TRACE"))ogbg::log::info("ffa-hit-trace","remote pawn guid="+std::to_string(remote));
        for (const auto& [slot, item] : initialEquipment) {
            if (slot >= 5 && slot <= 7) model.outfit[slot - 5] = item.first;
        }
        Writer props(2048);props.writeBit(0);
        props.writeIntPacked(13);props.writeIntWrapped(1,4); // simulated proxy
        if(remoteState.teamState){props.writeIntPacked(17);props.writeIntPacked(remoteState.teamState);}
        props.writeIntPacked(45);props.writeBit(model.female);
        props.writeIntPacked(46);
        auto remoteItems=training::initialAppearanceItems(model);
        if(std::getenv("LITE_CPP_MATCH_ERANGEL_BR"))remoteItems.push_back(training::kDefaultParachuteItem);
        training::initialItems(props,remoteItems);
        props.writeIntPacked(47);props.writeUInt32(playerKey);
        props.writeIntPacked(48);props.writeString(remoteName);
        props.writeIntPacked(49);props.writeInt32(remoteTeam ? static_cast<int>(remoteTeam) :
                                               ffaPlayerId_ ? static_cast<int>(remoteId) : 1);
        props.writeIntPacked(87);props.writeInt32(8);
        props.writeIntPacked(99);props.writeIntWrapped(6,8);props.writeIntPacked(0);
        Connection::Bunch actor;actor.chIndex=remoteState.channel;actor.chType=Connection::kChTypeActor;actor.reliable=true;actor.open=true;actor.hasMustBeMappedGuids=true;
        if(!c_.queueBunch(actor,[&](Writer&w){inventory::u16(w,1);w.writeIntPacked(pawnArch_);w.writeIntPacked(remote);w.writeIntPacked(pawnArch_);
            w.writeBit(1);vector(w,position[0],position[1],position[2]);
            w.writeBit(1);w.writeBit(0);w.writeBit(1);w.writeIntWrapped(16111,65536);w.writeBit(0);w.writeBit(0);w.writeBit(0);
            block(w,props);
        }))return false;
        if(!c_.flush())return false;
        // Diagnostic only: a simulated pawn can have its base mesh hidden
        // until its avatar component receives the same data as a local pawn.
        if(appearance||fullModel||std::getenv("LITE_CPP_TEST_REMOTE_AVATAR")){
            const auto remoteAvatar=c_.allocateObject(remote,"CharacterAvatarComp_BP",true);if(!remoteAvatar)return false;
            remoteState.avatar=remoteAvatar;
            Connection::Bunch exports;exports.chIndex=remoteState.channel;exports.chType=Connection::kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;
            if(!c_.queueBunch(exports,[&](Writer&w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(remoteAvatar);w.writeUInt8(7);w.writeIntPacked(remote);w.writeUInt8(0);w.writeString("CharacterAvatarComp_BP");w.writeUInt32(143274534u);})||!c_.flush())return false;
            Connection::Bunch update;update.chIndex=remoteState.channel;update.chType=Connection::kChTypeActor;update.reliable=true;
            std::vector<training::AvatarSlot> equipment;
            equipment.reserve(initialEquipment.size());
            for (const auto& [slot, item] : initialEquipment) {
                if (slot < 5 || slot > 7) equipment.push_back({slot,item.first,item.second,remoteState.gender,0,5});
            }
            if(!c_.queueBunch(update,[&](Writer&w){Writer data(4096);training::avatar(data,model,false,equipment);block(w,data,true,false,remoteAvatar);})||!c_.flush())return false;
        }
        if(fullModel||std::getenv("LITE_CPP_TEST_REMOTE_WEAPONS")){
            remoteState.weaponManager=c_.allocateObject(remote,"CharacterWeaponManager",true);if(!remoteState.weaponManager)return false;
            Connection::Bunch exports;exports.chIndex=remoteState.channel;exports.chType=Connection::kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;
            if(!c_.queueBunch(exports,[&](Writer&w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(remoteState.weaponManager);w.writeUInt8(7);w.writeIntPacked(remote);w.writeUInt8(0);w.writeString("CharacterWeaponManager");w.writeUInt32(2628650232u);})||!c_.flush())return false;
            Connection::Bunch update;update.chIndex=remoteState.channel;update.chType=Connection::kChTypeActor;update.reliable=true;
            if(!c_.queueBunch(update,[&](Writer&w){Writer empty(32);empty.writeBit(0);empty.writeIntPacked(0);block(w,empty,true,false,remoteState.weaponManager);})||!c_.flush())return false;
        }
        std::copy(position, position+3, remoteState.position);
        const auto remoteChannel = remoteState.channel;
        remotePawns_.emplace(remoteId, std::move(remoteState));
        c_.testRegisterRemotePawn(remoteId, remote, remoteChannel);
        return !bodieTeam_ || remoteTeam!=bodieTeam_ || publishBodieTeammates();
    }
    bool testUpdateRemotePawn(const float (&position)[3],bool reliable=false,unsigned remoteId=1,
                              std::optional<std::uint32_t> view=std::nullopt){
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end())return false;
        auto& remoteState=found->second;
        std::copy(position,position+3,remoteState.position);
        const float velocity[3]{};
        const auto packedView=view.value_or(remoteState.combat?remoteState.combat->view:0u);
        const float rotation[3]={0.f,static_cast<float>(packedView>>16)*360.f/65536.f,0.f};
        Writer motion(256);if(!training::repMovement(motion,position,velocity,rotation,2,0,1))return false;
        Connection::Bunch update;update.chIndex=remoteState.channel;update.chType=Connection::kChTypeActor;
        update.reliable=reliable;
        return c_.queueBunch(update,[&](Writer&w){
            Writer body(512);body.writeBit(0);
            body.writeIntPacked(9);body.writeBit(1);
            body.writeIntPacked(14);body.serializeBits(motion.data(),motion.numBits());
            if(view){
                body.writeIntPacked(18);
                body.writeUInt8(static_cast<unsigned char>(packedView>>8));
            }
            body.writeIntPacked(0);block(w,body,true);
        });
    }
    bool publishRemoteBattleRoyalePlayer(BattleRoyaleRound::PlayerPhase phase,const ffa::RemoteMotion& motion,unsigned remoteId){
        using P=BattleRoyaleRound::PlayerPhase;
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end()||!motion.valid)return false;
        auto& remote=found->second;
        const bool airborne=erangel::airbornePeer(phase);
        if(!airborne&&!remote.skydive)return true;
        const auto now=std::chrono::steady_clock::now();
        Connection::Bunch update;
        update.chIndex=remote.channel;update.chType=Connection::kChTypeActor;update.reliable=true;
        // The stock proxy creates its canopy from the equipped parachute avatar
        // slot. The grounded avatar intentionally sends PutOff for this slot;
        // restore the actual item BEFORE the skydive state notification.
        if(airborne&&remote.avatar&&!remote.packedParachuteVisible) {
            if(!c_.queueBunch(update,[&](Writer& writer){
                Writer pack(512);training::equipmentAvatar(pack,training::packedParachute(remote.gender==0,true));
                block(writer,pack,true,false,remote.avatar);
            }))return false;
            remote.packedParachuteVisible=true;
        }
        if(!remote.skydive) {
            const auto first=refs_.size();
            const auto cls=battleRoyaleSkydiveClass_?battleRoyaleSkydiveClass_:
                asset("/Game/LitePC/Blueprints/Pawns/BP_SkydiveComponent","BP_SkydiveComponent_C",0);
            const auto component=c_.allocateObject(remote.pawn,"BattleRoyaleSkydive",true);
            if(!cls||!component||!exportBattleRoyaleObjects(first))return false;
            auto open=update;open.hasMustBeMappedGuids=true;
            if(!c_.queueBunch(open,[&](Writer& writer){
                inventory::u16(writer,1);writer.writeIntPacked(cls);
                Writer props(48);props.writeBit(0);props.writeIntPacked(2);props.writeBit(1);props.writeIntPacked(0);
                block(writer,props,true,false,component,cls);
            }))return false;
            if(!c_.queueBunch(update,[&](Writer& writer){
                Writer props(64);props.writeBit(0);props.writeIntPacked(100);props.writeIntPacked(component);props.writeIntPacked(0);
                block(writer,props);
            }))return false;
            remote.skydive=component;remote.skydiveClass=cls;remote.descentOrigin=now;
            ogbg::log::info("battle-royale","remote descent component created; player="+std::to_string(remoteId));
        }
        const bool phaseChanged=remote.battleRoyalePhase!=phase;
        const auto phaseAt=phaseChanged?now:remote.descentPhaseAt;
        const auto age=now-phaseAt;
        const auto state=phase==P::Falling?DescentState::Skydiving:
            phase==P::Parachuting?(age<std::chrono::milliseconds(850)?DescentState::Opening:DescentState::Gliding):
            phase==P::Landed&&age<std::chrono::milliseconds(350)?DescentState::Collapsing:DescentState::Idle;
        const bool changed=phaseChanged||state!=remote.descentState;
        if(!airborne&&!changed)return true;
        update.reliable=changed;
        Writer descent(1024);
        const auto ticks=std::chrono::duration_cast<std::chrono::milliseconds>(now-remote.descentOrigin).count()*60/1000;
        if(!erangel::remoteDescentProperties(descent,static_cast<unsigned>(state),motion,static_cast<std::uint16_t>(ticks)))return false;
        if(!c_.queueBunch(update,[&](Writer& writer){
            if(changed) {
                Writer props(160);props.writeBit(0);
                props.writeIntPacked(8);props.writeBit(0);
                props.writeIntPacked(30);props.writeUInt8(airborne?(phase==P::Parachuting?18:17):motion.mode);
                props.writeIntPacked(85);props.writeIntWrapped(airborne?10:motion.pose(),12);
                props.writeIntPacked(87);props.writeInt32(airborne?1<<23:1<<3);
                props.writeIntPacked(98);props.writeUInt8(phase==P::Falling?1:phase==P::Parachuting?2:state==DescentState::Idle?0:3);
                props.writeIntPacked(0);block(writer,props);
            }
            block(writer,descent,true,false,remote.skydive,remote.skydiveClass);
            if(state==DescentState::Idle&&remote.avatar&&remote.packedParachuteVisible) {
                Writer pack(512);training::equipmentAvatar(pack,training::packedParachute(remote.gender==0,false));
                block(writer,pack,true,false,remote.avatar);
            }
        }))return false;
        remote.battleRoyalePhase=phase;remote.descentPhaseAt=phaseAt;
        remote.descentState=state;remote.airborne=airborne;
        if(state==DescentState::Idle)remote.packedParachuteVisible=false;
        if(changed)ogbg::log::info("battle-royale","remote descent state; player="+std::to_string(remoteId)+
            " phase="+std::to_string(static_cast<unsigned>(phase))+" descent="+std::to_string(static_cast<unsigned>(state)));
        return true;
    }
    bool testUpdateRemoteMotion(const ffa::RemoteMotion& current,unsigned remoteId=1,bool reliable=false){
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end())return false;
        auto& remoteState=found->second;
        if(!current.valid)return false;
        const float rotation[3]={0.f,static_cast<float>(current.view>>16)*360.f/65536.f,0.f};
        const bool erangelMatch = std::getenv("LITE_CPP_MATCH_ERANGEL_BR") != nullptr;
        const float worldLimit = erangelMatch ? erangel::kMapWidth : 400000.f;
        Writer motion(256);if(!training::repMovement(motion,current.location,current.velocity,rotation,2,0,1,worldLimit))return false;
        const bool replicateBase=current.allowGroundPrediction &&
            std::getenv("LITE_CPP_TEST_REMOTE_MOVEMENT_BASE") != nullptr;
        std::uint32_t baseGuid=0;float basedPosition[3];std::copy(current.location,current.location+3,basedPosition);
        if(replicateBase&&current.deathBoxBaseId){
            const auto base=c_.testFfaDeathBoxBase(current.deathBoxBaseId);
            if(!base)return false; // The observer's matching marker must exist first.
            baseGuid=base->component;
            for(int i=0;i<3;++i)basedPosition[i]-=base->origin[i];
        }else if(replicateBase&&current.baseGuid){
            const ffa::MovementBaseData* base=nullptr;
            for(const auto& candidate:ffa::kPeriverkaMovementBases){
                if(current.baseLevel==candidate.level&&current.baseOwner==candidate.owner&&current.baseComponent==candidate.component){base=&candidate;break;}
            }
            // Only known map objects may be loaded by an observer. Preserve the
            // complete package/world/level identity instead of a short-name guess.
            if(!base||current.basePackage!="/Game/Maps/PUBG_School/"+current.baseLevel)return false;
            if(base->relative){basedPosition[0]-=base->x;basedPosition[1]-=base->y;basedPosition[2]-=base->z;}
            const auto key=current.basePackage+":"+current.baseOwner+":"+current.baseComponent;
            const auto known=testRemoteMovementBases_.find(key);
            if(known!=testRemoteMovementBases_.end())baseGuid=known->second;
            else{
                std::vector<Ref> objects;std::uint32_t outer=0;
                for(const auto& path:{current.basePackage,current.baseLevel,std::string("PersistentLevel"),current.baseOwner,current.baseComponent}){
                    const auto guid=c_.allocateObject(outer,path,false);if(!guid)return false;
                    objects.push_back({guid,outer,0,path,1});outer=guid;
                }
                Connection::Bunch exports;exports.chIndex=remoteState.channel;exports.chType=Connection::kChTypeActor;
                exports.reliable=true;exports.hasPackageMapExports=true;
                if(!c_.queueBunch(exports,[&](Writer&w){
                    w.writeBit(0);w.writeUInt32(static_cast<std::uint32_t>(objects.size()));
                    for(const auto& object:objects){w.writeIntPacked(object.guid);w.writeUInt8(object.flags);w.writeIntPacked(object.outer);if(object.outer)w.writeUInt8(0);w.writeString(object.path);}
                }))return false;
                baseGuid=outer;testRemoteMovementBases_[key]=baseGuid;
            }
        }
        Writer based(256);if(replicateBase&&!training::repMovementVector(based,basedPosition,2))return false;
        std::copy(current.location,current.location+3,remoteState.position);
        const auto pose=remoteState.airborne?std::uint8_t(10):current.pose();
        Connection::Bunch update;update.chIndex=remoteState.channel;update.chType=Connection::kChTypeActor;
        update.reliable=reliable||pose!=remoteState.pose||current.mode!=remoteState.movementMode||
            current.peek!=remoteState.peek||(replicateBase&&baseGuid!=remoteState.movementBase);
        const bool queued=c_.queueBunch(update,[&](Writer&w){
            // Based movement strings and aim offsets can fill the old 512-bit
            // buffer before the crouch/prone pose at the end of the update.
            Writer body(768);body.writeBit(0);
            body.writeIntPacked(9);body.writeBit(1);
            body.writeIntPacked(14);body.serializeBits(motion.data(),motion.numBits());
            body.writeIntPacked(18);body.writeUInt8(static_cast<unsigned char>(current.view>>8));
            body.writeIntPacked(20);body.writeBit(!remoteState.airborne&&(current.pose()==1||current.pose()==4));
            if(replicateBase){
                body.writeIntPacked(23);inventory::name(body,"None");
                body.writeIntPacked(24);body.writeBit(0);
                body.writeIntPacked(25);body.writeBit(baseGuid!=0);
                body.writeIntPacked(26);body.writeBit(std::any_of(current.velocity,current.velocity+3,[](float v){return v!=0.f;}));
                body.writeIntPacked(27);body.serializeBits(based.data(),based.numBits());
                body.writeIntPacked(28);body.writeIntPacked(baseGuid);
                body.writeIntPacked(29);
                for(float angle:rotation){const auto value=compressedAngle(angle);body.writeBit(value!=0);if(value)body.writeIntWrapped(value,65536);}
            }
            // For authoritative preparation routes, use the same no-base
            // presentation as DM. Native floor prediction otherwise adds
            // gravity or step corrections between the sampled positions.
            body.writeIntPacked(30);
            const bool predict = current.allowGroundPrediction && (replicateBase || erangelMatch || bodieTeam_);
            body.writeUInt8(predict || current.mode != 1 ? current.mode : 0);
            if (current.serverTransformTime > 0.f) {
                body.writeIntPacked(31); // ReplicatedServerLastTransformUpdateTimeStamp
                body.writeFloat(current.serverTransformTime);
            }
            if(current.aimOffsets){
                body.writeIntPacked(50);
                for(auto axis:*current.aimOffsets)body.writeIntWrapped(axis,65536);
            }
            body.writeIntPacked(60);body.writeBit(current.sprinting);
            body.writeIntPacked(85);body.writeIntWrapped(pose,12);
            if (current.aimOffsets && remoteId == observerFollowId_ &&
                c_.observerCameraMode() != Connection::ObserverCameraMode::Free)
                ffa::writeRemoteControlRotation(body, current.view);
            if (current.peek != remoteState.peek) {
                const int states = remoteState.combat ? remoteState.combat->simulatedStates() : 1 << 3;
                body.writeIntPacked(87); // ServerSimulateStates, including the native lean gate.
                body.writeInt32(ffa::withPeekSimulatedState(states, current.peek));
            }
            body.writeIntPacked(0);block(w,body,true);
            ffa::writePeekTransition(remoteState.peek, current.peek, [&](const Writer& parameters) {
                rpc(w,97,parameters,172); // STExtraBaseCharacter::NM_SetPeekState
            });
        });
        if(queued){
            remoteState.pose=pose;remoteState.movementMode=current.mode;
            remoteState.movementBase=baseGuid;remoteState.peek=current.peek;
        }
        return queued;
    }
    bool testRemoteVault(const Connection::FfaVaultNotice& notice,unsigned remoteId=1){
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end())return false;
        auto& remoteState=found->second;
        Connection::Bunch update;update.chIndex=remoteState.channel;update.chType=Connection::kChTypeActor;
        update.reliable=true;
        return c_.queueBunch(update,[&](Writer&w){
            Writer args(544);movement::writeVaultTask(args,notice.task);
            // The original pawn's native NetMulti_HandleVault_CP entry.
            Writer body(576);
            body.writeIntWrapped(91,172);
            body.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));
            body.serializeBits(args.data(),args.numBits());
            block(w,body,false);
        });
    }
private:
    bool queueRemoteSkill(RemotePawn& remoteState,int skillId,int phase){
        Connection::Bunch update;update.chIndex=remoteState.channel;update.chType=Connection::kChTypeActor;
        update.reliable=true;
        const bool initialize=!remoteState.skillManager;
        if(!remoteState.skillManager){
            const auto skill=c_.allocateObject(remoteState.pawn,"UAESkillManager",true);
            if(!skill)return false;
            auto exports=update;exports.hasPackageMapExports=true;
            if(!c_.queueBunch(exports,[&](Writer&w){
                w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(skill);w.writeUInt8(7);
                w.writeIntPacked(remoteState.pawn);w.writeUInt8(0);w.writeString("UAESkillManager");w.writeUInt32(146659184u);
            }))return false;
            remoteState.skillManager=skill;
        }
        return c_.queueBunch(update,[&](Writer&w){
            Writer body(128);body.writeBit(0);
            if(initialize){body.writeIntPacked(1);body.writeBit(1);body.writeIntPacked(2);body.writeBit(1);}
            body.writeIntPacked(12);body.writeInt32(skillId);
            body.writeIntPacked(13);body.writeInt32(phase);
            body.writeIntPacked(0);block(w,body,true,false,remoteState.skillManager);
        });
    }
public:
    bool testRemoteMelee(const ffa::MeleeAttack& attack,unsigned remoteId=1){
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end())return false;
        // The original manager uses one-based phase indices on the wire.
        // Clear the previous strike so a repeated click retriggers its montage.
        return queueRemoteSkill(found->second,-1,-1)&&queueRemoteSkill(found->second,attack.skill,attack.phase);
    }
    bool syncRemoteBoost(int skill,unsigned remoteId){
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end())return false;
        auto& remote=found->second;
        if(remote.boostSkill==skill)return true;
        if(!c_.syncTrainingBoostProp(skill,remote.pawn,remote.boostPropChannel)||
           !queueRemoteSkill(remote,skill,skill<0?-1:1))return false;
        remote.boostSkill=skill;
        return true;
    }
private:
    bool stopRemoteCombat(RemotePawn& remote) {
        if (!remote.combat) return true;
        auto idle = *remote.combat;
        idle.firing = idle.reloading = idle.cycling = false;
        idle.aimingDownSight = idle.shoulderFiring = false;
        for (const auto& [slot, weaponActor] : remote.weapons) {
            if (!idle.instance || weaponActor.state.instance != idle.instance || weaponActor.state.item != idle.item)
                continue;
            Connection::Bunch weapon;weapon.chIndex=weaponActor.channel;weapon.chType=Connection::kChTypeActor;weapon.reliable=true;
            if (!c_.queueBunch(weapon,[&](Writer& w){ffa::remoteCombatWeapon(w,idle,false,true);})) return false;
            break;
        }
        Connection::Bunch pawn;pawn.chIndex=remote.channel;pawn.chType=Connection::kChTypeActor;pawn.reliable=true;
        if (!c_.queueBunch(pawn,[&](Writer& w){ffa::remoteCombatPawn(w,idle,0);})) return false;
        remote.combat.reset();
        remote.combatPulse = {};
        return true;
    }
public:
    bool testUpdateRemoteWeapons(const ffa::RemoteWeapons& current,int bagLevel,unsigned remoteId=1){
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end())return false;
        auto& remoteState=found->second;
        if(!remoteState.weaponManager||bagLevel<0||bagLevel>3)return false;
        if (remoteState.combat && remoteState.combat->instance) {
            const auto& combat = *remoteState.combat;
            const bool stillHeld = std::any_of(current.begin(),current.end(),[&](const auto& entry){
                return entry.second.active && entry.second.instance == combat.instance && entry.second.item == combat.item;
            });
            if (!stillHeld && !stopRemoteCombat(remoteState)) return false;
        }
        bool managerChanged=bagLevel!=remoteState.weaponBagLevel||current.size()!=remoteState.weapons.size();
        for(const auto& entry:current){const auto old=remoteState.weapons.find(entry.first);
            if(old==remoteState.weapons.end()||old->second.state.item!=entry.second.item||old->second.state.instance!=entry.second.instance||old->second.state.active!=entry.second.active||old->second.state.avatar!=entry.second.avatar)managerChanged=true;
        }
        std::vector<int> retired;
        for(auto old=remoteState.weapons.begin();old!=remoteState.weapons.end();){
            const auto now=current.find(old->first);
            if(now==current.end()||now->second.item!=old->second.state.item||now->second.instance!=old->second.state.instance){
                retired.push_back(old->second.channel);old=remoteState.weapons.erase(old);
            }else ++old;
        }
        for(const auto& entry:current)if(!remoteState.weapons.count(entry.first)){
            const auto* rifle=training::rifle(entry.second.item);
            std::string packageName,archetypeName;std::uint32_t checksum=0;
            if(rifle){packageName=rifle->package;archetypeName=rifle->archetype;checksum=rifle->checksum;}
            else if(entry.first=="GrenadeSlot"&&entry.second.item>=602001&&entry.second.item<=602004){
                const char* kind=entry.second.item==602001?"Stun":entry.second.item==602002?"Smoke":entry.second.item==602003?"Burn":"Shoulei";
                const std::string leaf=std::string("BP_Grenade_")+kind+"_Weapon";
                packageName=std::string("/Game/Arts_PlayerBluePrints/Weapon/Grenade/Grenade_")+kind+"/"+leaf;
                archetypeName="Default__"+leaf+"_C";
            }else return false;
            if(testRemoteWeaponChannel_>=6000)return false;
            const auto package=c_.allocateObject(0,packageName,false),archetype=c_.allocateObject(package,archetypeName,false);
            const auto actor=c_.allocateObject(0,"RemoteWeapon_"+std::to_string(++testRemoteWeaponOperation_),true);
            if(!package||!archetype||!actor)return false;
            Connection::Bunch exports;exports.chIndex=remoteState.channel;exports.chType=Connection::kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;
            if(!c_.queueBunch(exports,[&](Writer&w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(archetype);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(packageName);w.writeUInt32(0);w.writeString(archetypeName);w.writeUInt32(checksum);})||!c_.flush())return false;
            const int channel=testRemoteWeaponChannel_++;
            Connection::Bunch open;open.chIndex=channel;open.chType=Connection::kChTypeActor;open.reliable=true;open.open=true;open.hasMustBeMappedGuids=true;
            if(!c_.queueBunch(open,[&](Writer&w){inventory::u16(w,1);w.writeIntPacked(archetype);weapon::State state;state.actor=actor;state.archetype=archetype;state.pawn=remoteState.pawn;weapon::initial(w,state);})||!c_.flush())return false;
            Connection::Bunch props;props.chIndex=channel;props.chType=Connection::kChTypeActor;props.reliable=true;
            if(!c_.queueBunch(props,[&](Writer&w){Writer body(128);body.writeBit(0);body.writeIntPacked(13);body.writeIntWrapped(1,4);body.writeIntPacked(31);body.writeIntPacked(remoteState.pawn);body.writeIntPacked(32);body.writeIntPacked(remoteState.pawn);if(entry.second.avatar){body.writeIntPacked(33);body.writeInt32(entry.second.avatar);}body.writeIntPacked(0);weapon::content(w,body,true);weapon::initialAttachments(w,entry.second.item,entry.second.instance);})||!c_.flush())return false;
            remoteState.weapons[entry.first]={entry.second,actor,channel};
        }
        for(const auto& entry:current){
            auto& actor=remoteState.weapons.at(entry.first);
             if(actor.state.avatar!=entry.second.avatar){
                 Connection::Bunch cosmetic;cosmetic.chIndex=actor.channel;cosmetic.chType=Connection::kChTypeActor;cosmetic.reliable=true;
                 if(!c_.queueBunch(cosmetic,[&](Writer&w){Writer body(64);body.writeBit(0);body.writeIntPacked(33);body.writeInt32(entry.second.avatar);body.writeIntPacked(0);weapon::content(w,body,true);}))return false;
             }
            if(actor.attachments==entry.second.attachments)continue;
            auto items=weapon::factoryAttachments(entry.second.item,entry.second.instance);std::set<int> sockets;
            for(const auto& old:actor.attachments)sockets.insert(old.first);
            for(const auto& now:entry.second.attachments){sockets.insert(now.first);inventory::ItemId id;id.type=2;id.specific=now.second.first;id.instance=now.second.second;items.emplace(now.first,id);}
            for(int socket:sockets){
                const auto now=entry.second.attachments.find(socket);const auto old=actor.attachments.find(socket);
                if(now!=entry.second.attachments.end()&&old!=actor.attachments.end()&&now->second==old->second)continue;
                inventory::ItemId changed;changed.type=2;const auto& value=now==entry.second.attachments.end()?old->second:now->second;changed.specific=value.first;changed.instance=value.second;
                Connection::Bunch update;update.chIndex=actor.channel;update.chType=Connection::kChTypeActor;update.reliable=true;
                if(!c_.queueBunch(update,[&](Writer&w){weapon::attachments(w,items,socket,changed,now==entry.second.attachments.end());})||!c_.flush())return false;
            }
            actor.attachments=entry.second.attachments;
        }
        if(!managerChanged){for(const auto& entry:current)remoteState.weapons.at(entry.first).state=entry.second;return c_.flush();}
        std::uint32_t active=0;std::string activeSlot="None";
        for(const auto& entry:current)if(entry.second.active){active=remoteState.weapons.at(entry.first).actor;activeSlot=entry.first;}
        const int operation=++testRemoteWeaponOperation_;
        Connection::Bunch update;update.chIndex=remoteState.channel;update.chType=Connection::kChTypeActor;update.reliable=true;
        if(!c_.queueBunch(update,[&](Writer&w){
            Writer body(8192);body.writeBit(0);body.writeIntPacked(3);body.writeIntPacked(active);body.writeIntPacked(4);inventory::name(body,activeSlot);
            const std::pair<unsigned,const char*> slots[]={{5,"GrenadeSlot"},{16,"MeleeSlot"},{27,"MainSlot1"},{38,"MainSlot2"},{49,"SubSlot"}};
            for(const auto& slot:slots){const auto state=current.find(slot.second);const auto actor=remoteState.weapons.find(slot.second);
                ffa::remoteWeaponSlot(body,slot.first,slot.second,state==current.end()?ffa::RemoteWeapon{}:state->second,actor==remoteState.weapons.end()?0:actor->second.actor,operation,bagLevel);
            }
            body.writeIntPacked(0);block(w,body,true,false,remoteState.weaponManager);
        })||!c_.flush())return false;
        for(int channel:retired){Connection::Bunch close;close.chIndex=channel;close.chType=Connection::kChTypeActor;close.reliable=true;close.close=true;if(!c_.queueBunch(close,[](Writer&){}))return false;}
        for(const auto& entry:current)remoteState.weapons.at(entry.first).state=entry.second;
        remoteState.weaponBagLevel=bagLevel;
        return c_.flush();
    }
    bool testUpdateRemoteCombat(const ffa::RemoteCombat& snapshot,unsigned remoteId=1){
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end())return false;
        auto& remoteState=found->second;
        if(!remoteState.weaponManager)return false;
        if(remoteState.dead)return true;
        const RemoteWeaponActor* weaponActor=nullptr;
        if(snapshot.instance){
            for(const auto& entry:remoteState.weapons)if(entry.second.state.active&&entry.second.state.instance==snapshot.instance&&entry.second.state.item==snapshot.item){weaponActor=&entry.second;break;}
            // Slot creation is paced separately. Retry after that actor exists.
            if(!weaponActor)return false;
        }
        if (remoteState.combat && remoteState.combat->instance &&
            remoteState.combat->instance != snapshot.instance && !stopRemoteCombat(remoteState)) return false;
        auto pulse=remoteState.combatPulse;
        auto current=pulse.present(snapshot,remoteState.combat,std::chrono::steady_clock::now());
        current.movementState=ffa::withPeekSimulatedState(current.movementState,remoteState.peek);
        if(remoteState.combat&&*remoteState.combat==current){
            remoteState.combatPulse=pulse;
            return true;
        }
        const bool startReload=current.reloading&&(!remoteState.combat||
            !remoteState.combat->reloading||remoteState.combat->instance!=current.instance||
            remoteState.combat->reloadSequence!=current.reloadSequence);
        const bool actionsChanged=!remoteState.combat||remoteState.combat->key()!=current.key();
        const bool reloadChanged=startReload||!remoteState.combat||remoteState.combat->reloading!=current.reloading||remoteState.combat->instance!=current.instance;
        Connection::Bunch pawn;
        pawn.chIndex=remoteState.channel;
        pawn.chType=Connection::kChTypeActor;
        pawn.reliable=!observerRemoteStateArch_ || actionsChanged ||
            current.movementState!=remoteState.combat->movementState;
        const auto sendPawn = [&] {
            return c_.queueBunch(pawn, [&](Writer& writer) {
                ffa::remoteCombatPawn(writer, current, weaponActor ? weaponActor->actor : 0, reloadChanged);
            });
        };
        // Put the observer's pose and aim on the wire before the weapon's fire cue.
        if (observerRemoteStateArch_ && !sendPawn()) return false;
        if(weaponActor&&actionsChanged){
            // Ammo can arrive during the pump cycle. Publish its value without
            // restarting the native post-fire action on the same weapon.
            const bool sendFreshState=!remoteState.combat||!current.cycling||
                remoteState.combat->instance!=current.instance||
                remoteState.combat->freshWeaponState()!=current.freshWeaponState();
            Connection::Bunch weapon;weapon.chIndex=weaponActor->channel;weapon.chType=Connection::kChTypeActor;weapon.reliable=true;
            if(!c_.queueBunch(weapon,[&](Writer&w){ffa::remoteCombatWeapon(w,current,startReload,sendFreshState);}))return false;
        }
        if (!observerRemoteStateArch_ && !sendPawn()) return false;
        remoteState.combatPulse=pulse;
        remoteState.combat=current;
        return true;
    }
    // Mirror the peer's actual equipped items, not a fixed cosmetic loadout.
    // This is restricted to the two-peer test path until verified in-game.
    bool testUpdateRemoteEquipment(const Connection::FfaEquipmentSnapshot& current,const Connection::FfaEquipmentSnapshot& previous,unsigned remoteId=1){
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end())return false;
        auto& remoteState=found->second;
        if(!remoteState.avatar)return false;
        std::set<int> slots;for(const auto& e:current)slots.insert(e.first);for(const auto& e:previous)slots.insert(e.first);
        for(int slot:slots){
            const auto old=previous.find(slot),now=current.find(slot);
            if(old!=previous.end()&&now!=current.end()&&old->second==now->second)continue;
            if(old!=previous.end()){
                Connection::Bunch b;b.chIndex=remoteState.channel;b.chType=Connection::kChTypeActor;b.reliable=true;
                if(!c_.queueBunch(b,[&](Writer&w){Writer data(512);training::equipmentAvatar(data,{slot,old->second.first,old->second.second,remoteState.gender,1,5});block(w,data,true,false,remoteState.avatar);}))return false;
            }
            if(now!=current.end()){
                Connection::Bunch b;b.chIndex=remoteState.channel;b.chType=Connection::kChTypeActor;b.reliable=true;
                if(!c_.queueBunch(b,[&](Writer&w){Writer data(512);training::equipmentAvatar(data,{slot,now->second.first,now->second.second,remoteState.gender,0,5});block(w,data,true,false,remoteState.avatar);}))return false;
            }
        }
        return c_.flush();
    }
    bool testFfaItemNotices(const ffa::ItemNotices& notices){
        if(!ffaItemNotify_||!worldReady_)return false;
        Writer props(1024);if(!ffa::itemNotifyProperties(props,notices))return false;
        Connection::Bunch b;b.chIndex=5;b.chType=Connection::kChTypeActor;b.reliable=true;
        return c_.queueBunch(b,[&](Writer&w){block(w,props,true,false,ffaItemNotify_);})&&c_.flush();
    }
    bool testRemoteFatalDamage(float damage,bool head,int damageType=0,unsigned remoteId=1,unsigned instigatorId=0){
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end())return false;
        auto& remoteState=found->second;
        if(!std::getenv("LITE_CPP_TEST_FFA_DEATH_MULTICAST"))return false;
        if(!stopRemoteCombat(remoteState))return false;
        Connection::Bunch update;update.chIndex=remoteState.channel;update.chType=Connection::kChTypeActor;update.reliable=true;
        if(!c_.queueBunch(update,[&](Writer&w){
            Writer props(128);props.writeBit(0);props.writeIntPacked(72);props.writeFloat(0.f);props.writeIntPacked(74);props.writeIntWrapped(2,4);props.writeIntPacked(0);block(w,props,true);
            using Damage = ffa::FatalDamageType;
            const auto cause = static_cast<Damage>(damageType);
            const auto source = cause == Damage::Burning || cause == Damage::VehicleImpact
                ? c_.ffaPawnGuid(instigatorId) : 0;
            Writer args(128);args.writeBit(1);args.writeFloat(damage);
            args.writeBit(0);args.writeBit(source!=0);if(source)args.writeIntPacked(source);
            args.writeBit(0);args.writeBit(1);args.writeBit(head?1:0);
            int field = 43; // BroadcastClientsSimulatePointDamage
            switch (cause) {
            case Damage::Burning: field = 39; break;
            case Damage::Fall: if (std::getenv("LITE_CPP_TEST_FFA_FALL_CONTEXT")) field = 41; break;
            case Damage::Melee: field = 42; break;
            case Damage::BlueZone: field = 44; break; // BroadcastClientsSimulatePoisonDamage
            case Damage::VehicleImpact: field = 46; break; // BroadcastClientsSimulateVehicleDamage
            default: break;
            }
            Writer rpc(192);rpc.writeIntWrapped(field,172);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());block(w,rpc,false);
        }))return false;
        remoteState.dead = true;
        return c_.flush();
    }
    bool publishBodieRespawnProtection(float seconds, unsigned remoteId) {
        if (seconds <= 0.f) return false;
        auto channel = pawnChannel_;
        if (remoteId) {
            const auto pawn = remotePawns_.find(remoteId);
            if (pawn == remotePawns_.end()) return false;
            channel = pawn->second.channel;
        }
        Connection::Bunch update;
        update.chIndex = channel;
        update.chType = Connection::kChTypeActor;
        update.reliable = true;
        return c_.queueBunch(update, [&](Writer& writer) {
            Writer duration(40);
            duration.writeBit(1);
            duration.writeFloat(seconds);
            rpc(writer, 48, duration, 172); // BroadcastNotifyRespawnInvincible
        });
    }

    bool testUpdateRemoteHealth(float healthAfter,bool flush=true,unsigned remoteId=1){
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end())return false;
        auto& remoteState=found->second;
        if(!std::isfinite(healthAfter)||healthAfter<0.f||healthAfter>100.f)return false;
        if(healthAfter==0.f&&!stopRemoteCombat(remoteState))return false;
        Connection::Bunch update;update.chIndex=remoteState.channel;update.chType=Connection::kChTypeActor;update.reliable=true;
        if(!c_.queueBunch(update,[&](Writer&w){
            Writer props(128);props.writeBit(0);props.writeIntPacked(72);props.writeFloat(healthAfter);
            if(healthAfter<=0.f){props.writeIntPacked(74);props.writeIntWrapped(2,4);}
            props.writeIntPacked(0);block(w,props,true);
        }))return false;
        remoteState.dead = healthAfter == 0.f;
        return !flush||c_.flush();
    }
    bool testUpdatePlayerHealth(float health){
        if(!worldReady_||!state_||!std::isfinite(health)||health<0.f||health>100.f)return false;
        Connection::Bunch update;update.chIndex=4;update.chType=Connection::kChTypeActor;update.reliable=true;
        return c_.queueBunch(update,[&](Writer&w){
            Writer props(96);props.writeBit(0);props.writeIntPacked(46);props.writeFloat(health);props.writeIntPacked(0);block(w,props,true);
        })&&c_.flush();
    }
    bool testRemoteRadialDeath(float damage,const Connection::FfaBlast& blast,unsigned instigatorId,unsigned remoteId){
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end())return false;
        auto& remoteState=found->second;
        if(!std::getenv("LITE_CPP_TEST_FFA_DAMAGE_CONTEXT"))return testRemoteFatalDamage(damage,false,0,remoteId);
        if(!stopRemoteCombat(remoteState))return false;
        if(std::getenv("LITE_CPP_TEST_FFA_REMOTE_HEALTH")&&!testUpdateRemoteHealth(0.f,false,remoteId))return false;
        remoteState.dead = true;
        return c_.sendFfaRadialDeath(remoteState.channel,damage,blast,remoteId,instigatorId,remoteState.position)&&c_.flush();
    }
    bool testRemotePointDamage(float damage,int weaponId,const std::string& bone,std::uint32_t attackId,const ffa::ReportedImpact& impact,float healthAfter,unsigned remoteId,unsigned instigatorId){
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end())return false;
        auto& remoteState=found->second;
        // Native damage events drive visuals; simulated peers also need the
        // authoritative health property, including damage without a bullet RPC.
        if(!testUpdateRemoteHealth(healthAfter,false,remoteId))return false;
        return c_.sendFfaPointDamage(remoteState.channel,damage,weaponId,bone,attackId,impact,remoteId,instigatorId,healthAfter)&&c_.flush();
    }
    bool showBattleRoyalePreparationImpact(int weaponId,std::uint32_t attackId,const ffa::ReportedImpact& impact,
                                          unsigned victim,unsigned shooter) {
        constexpr float visualHit = 8.f;
        if (!victim) {
            const auto health = c_.testFfaHealthSnapshot();
            return health && *health > 0.f && c_.sendFfaPointDamage(pawnChannel_,visualHit,weaponId,"spine_03",
                attackId,impact,0,shooter,*health) && c_.flush();
        }
        const auto source = remotePawns_.find(shooter);
        if (source == remotePawns_.end()) return false;
        for (const auto& [slot, weapon] : source->second.weapons) {
            if (weapon.state.active && weapon.state.item == weaponId)
                return c_.sendBattleRoyalePreparationImpact(weapon.channel,weapon.actor,victim,impact) && c_.flush();
        }
        return false;
    }
    bool testCloseRemotePawn(unsigned remoteId=1){
        const auto found=remotePawns_.find(remoteId);
        if(found==remotePawns_.end())return false;
        auto& remoteState=found->second;
        if(!std::getenv("LITE_CPP_TEST_FFA_RESPAWN")&&!remoteState.fullModel)return false;
        if(!stopRemoteCombat(remoteState))return false;
        if(!c_.syncTrainingBoostProp(-1,remoteState.pawn,remoteState.boostPropChannel))return false;
        for(const auto& entry:remoteState.weapons){Connection::Bunch close;close.chIndex=entry.second.channel;close.chType=Connection::kChTypeActor;close.reliable=true;close.close=true;if(!c_.queueBunch(close,[](Writer&){}))return false;}
        Connection::Bunch b;b.chIndex=remoteState.channel;b.chType=Connection::kChTypeActor;b.reliable=true;b.close=true;
        if(!c_.queueBunch(b,[](Writer&){} )||!c_.flush())return false;
        c_.testRetireRemotePawn(remoteId);
        const bool teammate = bodieTeam_ && remoteState.teamState && remoteState.team == bodieTeam_;
        if(remoteState.teamStateChannel && !observerPlayerStates_.count(remoteId)) {
            b.chIndex=remoteState.teamStateChannel;
            if(!c_.queueBunch(b,[](Writer&){} )||!c_.flush())return false;
        }
        remotePawns_.erase(found);
        return !teammate || publishBodieTeammates();
    }
    // Stock fatal-damage notification. The damage category must match the item:
    // the kill-log widget resolves weapon icons differently for guns and grenades.
    bool testFfaKillfeed(const std::string& killer,const std::string& victim,int weapon,bool head,int kills,
                         ffa::FatalDamageRelationship relationship = ffa::FatalDamageRelationship::NotRelated){
        if(!std::getenv("LITE_CPP_TEST_FFA_KILLFEED")||killer.empty()||victim.empty()||weapon<0||kills<=0)return false;
        const bool melee=weapon==0||(weapon>=108001&&weapon<=108999);
        const auto type=weapon==602004?ffa::FatalDamageType::Grenade:weapon==602003?ffa::FatalDamageType::Burning:
            melee?ffa::FatalDamageType::Melee:ffa::FatalDamageType::Shot;
        // The original unarmed action has no inventory item. -1 selects its
        // dedicated fist icon instead of a weapon-table lookup.
        return sendFfaFatalNotice({killer,victim,ffa::damageType(type),weapon==0?-1:weapon,kills,head,true,relationship});
    }
    bool testFfaEnvironmentNotice(const std::string& victim,int type,int item){
        if(!std::getenv("LITE_CPP_TEST_FFA_KILLFEED")||!std::getenv("LITE_CPP_TEST_FFA_ENVIRONMENT_FEED")||(type!=15&&type!=17&&type!=18))return false;
        return sendFfaFatalNotice({"",victim,type,item,0,false,false});
    }
    bool sendFfaFatalNotice(const ffa::FatalNotice& notice){
        Writer args(2048);if(!ffa::fatalNotice(args,notice))return false;
        Connection::Bunch b;b.chIndex=2;b.chType=Connection::kChTypeActor;b.reliable=true;
        if(!c_.queueBunch(b,[&](Writer&w){
            rpc(w,116,args);
        }))return false;
        return c_.flush();
    }
    bool testFfaMedals(const std::vector<ffa::PersonalMedal>& medals){
        if(!worldReady_||!std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")||
           (!bodieTeam_&&!std::getenv("LITE_CPP_TEST_FFA_PLAYER_STATE"))||medals.empty())return false;
        Writer args(64);
        args.writeBit(1);
        inventory::u16(args,static_cast<std::uint16_t>(medals.size()));
        for(const auto medal:medals)args.writeIntWrapped(static_cast<unsigned>(medal),32);
        Connection::Bunch medal;medal.chIndex=4;medal.chType=Connection::kChTypeActor;medal.reliable=true;
        // DeathMatchPlayerState.ClientNotifyKillInfo, inherited by FreeForAllPlayerState.
        return c_.queueBunch(medal,[&](Writer&w){rpc(w,86,args,87);})&&c_.flush();
    }
    // Experimental shared DM state. Handles are derived from the live
    // client's reflected RepLayout and must be checked on the client.
    bool testFfaScoreRoster(const std::vector<FfaScoreProbeRow>& rows,unsigned ownerId){
        const bool dynamic=bodieTeam_||std::getenv("LITE_CPP_PERIVERKA_CONTINUOUS")!=nullptr;
        if(!std::getenv("LITE_CPP_TEST_FFA_SHARED_SCORE")||!worldReady_||!testFfaSharedArch_||
           rows.size()<(dynamic?1u:2u)||rows.size()>8+ffa::kMaxPeriverkaBotCount)return false;
        const auto oldActorCount=testFfaSharedActors_.size();
        const bool first=oldActorCount==0;
        if(!dynamic&&!first&&oldActorCount!=rows.size())return false;
        std::vector<int> rowIds;
        for(const auto& row:rows)rowIds.push_back(row.id);
        const bool rosterChanged=first||(dynamic&&testFfaSharedRowIds_!=rowIds);
        const FfaScoreProbeRow* ownRow=nullptr;
        for(const auto& row:rows)if(static_cast<unsigned>(row.id)==ownerId){if(ownRow)return false;ownRow=&row;}
        if(!ownRow||ownRow->id<=0)return false;
        // Keep the owning PlayerState consistent with the shared roster.
        // Wire handle 29 is AUAEPlayerState.Kills in the live FFA RepLayout.
        Connection::Bunch own;own.chIndex=4;own.chType=Connection::kChTypeActor;own.reliable=true;
        if(!c_.queueBunch(own,[&](Writer&w){Writer props(128);props.writeBit(0);
            if(first){props.writeIntPacked(22);props.writeInt32(ownRow->id);}
            props.writeIntPacked(29);props.writeInt32(ownRow->kills);
            props.writeIntPacked(0);block(w,props,true);})||!c_.flush())return false;
        for(std::size_t i=oldActorCount;i<rows.size();++i){
            const auto id=c_.allocateObject(0,"FfaSharedPlayerSlot_"+std::to_string(i),true);
            if(!id)return false;
            testFfaSharedActors_.push_back(id);
        }
        for(std::size_t i=0;i<rows.size();++i){
            const auto& row=rows[i];if(row.id<=0||row.name.empty()||row.kills<0||row.deaths<0)return false;
            const bool newActor=i>=oldActorCount;
            int rank=1;for(const auto& other:rows)if(ffaScoreRanksBefore(other,row))++rank;
            Writer props(1024);props.writeBit(0);
            // The public announcement resolves the game instance through the shared player's owner.
            if(newActor&&dynamic){props.writeIntPacked(12);props.writeIntPacked(ffaGameState_);}
            if(newActor){props.writeIntPacked(13);props.writeIntWrapped(1,4);}
            if(rosterChanged){props.writeIntPacked(16);props.writeString(row.name);} // AccountId
            if(bodieTeam_){
                props.writeIntPacked(17);props.writeInt32(row.assists); // DeathMatchSharedPlayerState.AssistCount
            }
            props.writeIntPacked(20);props.writeInt32(row.deaths);
            props.writeIntPacked(22);props.writeInt32(row.kills);
            if(rosterChanged){props.writeIntPacked(23);props.writeString(row.name);} // NetId (LAN identity)
            props.writeIntPacked(25);props.writeInt32(row.id);
            auto displayName=row.name;
            if(&row==ownRow&&row.result==FfaScoreResult::Defeat)
                displayName="DEFEAT #"+std::to_string(rank);
            else if(row.result==FfaScoreResult::Draw)
                displayName="DRAW  "+row.name;
            props.writeIntPacked(26);props.writeString(displayName);
            props.writeIntPacked(28);props.writeInt32(rank);
            if(rosterChanged){props.writeIntPacked(30);props.writeInt32(row.team ? static_cast<int>(row.team) : row.id);}
            props.writeIntPacked(0);
            if(newActor){if(!actor(510+static_cast<int>(i),testFfaSharedActors_[i],testFfaSharedArch_,false,props))return false;}
            else {Connection::Bunch b;b.chIndex=510+static_cast<int>(i);b.chType=Connection::kChTypeActor;b.reliable=true;if(!c_.queueBunch(b,[&](Writer&w){block(w,props,true);}))return false;}
        }
        if(!c_.flush())return false;
        Connection::Bunch b;b.chIndex=5;b.chType=Connection::kChTypeActor;b.reliable=true;b.hasMustBeMappedGuids=rosterChanged;
        if(!c_.queueBunch(b,[&](Writer&w){
            if(rosterChanged){inventory::u16(w,static_cast<std::uint16_t>(rows.size()));for(std::size_t i=0;i<rows.size();++i)w.writeIntPacked(testFfaSharedActors_[i]);}
            Writer props(2048);props.writeBit(0);
            if(rosterChanged){props.writeIntPacked(70);inventory::u16(props,static_cast<std::uint16_t>(rows.size()));
                for(std::size_t i=0;i<rows.size();++i){props.writeIntPacked(static_cast<std::uint32_t>(i+1));props.writeIntPacked(testFfaSharedActors_[i]);}
                props.writeIntPacked(0);
            }
            if (!bodieTeam_) {
                std::vector<std::size_t> order(rows.size());for(std::size_t i=0;i<rows.size();++i)order[i]=i;
                std::sort(order.begin(),order.end(),[&](std::size_t a,std::size_t c){return ffaScoreRanksBefore(rows[a],rows[c]);});
                props.writeIntPacked(80);inventory::u16(props,static_cast<std::uint16_t>(order.size()));
                for(std::size_t i=0;i<order.size();++i){props.writeIntPacked(static_cast<std::uint32_t>(i+1));props.writeInt32(static_cast<int>(order[i]));}
                props.writeIntPacked(0);
            }
            props.writeIntPacked(0);block(w,props,true);
        }))return false;
        if(!c_.flush())return false;
        testFfaSharedRowIds_=std::move(rowIds);
        return true;
    }
    bool restartDmMap(){
        Connection::Bunch travel;
        travel.chIndex=2;
        travel.chType=Connection::kChTypeActor;
        travel.reliable=true;
        return c_.queueBunch(travel,[](Writer& writer){
            Writer args(256);
            args.writeBit(1);
            args.writeString("?restart"); // Reuse the client's current server, port and options.
            args.writeBit(1);
            args.writeIntWrapped(2,4); // TRAVEL_Relative
            args.writeBit(0); // Reload the world, releasing the result UI and its input focus.
            args.writeBit(0); // No map package GUID override.
            rpc(writer,56,args); // APlayerController::ClientTravelInternal
        }) && c_.flush();
    }
    bool showFfaRoundWinner(const FfaScoreProbeRow& winner){
        const auto row=std::find(testFfaSharedRowIds_.begin(),testFfaSharedRowIds_.end(),winner.id);
        if(row==testFfaSharedRowIds_.end())return false;
        Connection::Bunch banner;
        banner.chIndex=510+static_cast<int>(row-testFfaSharedRowIds_.begin());
        banner.chType=Connection::kChTypeActor;
        banner.reliable=true;
        // DeathMatchSharedPlayerState.BroadCastNotifyKillInfo
        return c_.queueBunch(banner,[&](Writer& w){
            Writer args(512);
            args.writeBit(1);
            args.writeIntWrapped(3,4); // EAllNotifyEventType::Promotion_Slaughterer
            args.writeBit(1);
            args.writeString(winner.name);
            rpc(w,13,args,26);
        })&&c_.flush();
    }
    static bool ping(Connection&c,int sequence){
        const auto utc=std::chrono::system_clock::now().time_since_epoch();
        const auto ticks=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(utc).count()/100)+621355968000000000ull;
        Connection::Bunch b;b.chIndex=2;b.chType=Connection::kChTypeActor;b.reliable=true;
        b.observerImmediate = true;
        return c.queueBunch(b,[&](Writer&w){Writer args(128);args.writeBit(1);args.writeInt32(sequence);args.writeBit(1);inventory::u64(args,ticks);rpc(w,167,args);});
    }
    static bool useFpp(){const char* value=std::getenv("LITE_CPP_PERSPECTIVE");return !value||std::string(value)!="TPP";}
    static unsigned testFfaWarmupSeconds(){
        return std::getenv("LITE_CPP_PERIVERKA_CONTINUOUS")||std::getenv("LITE_CPP_TEST_FFA_FAST_TRANSITION")?30u:90u;
    }
    static unsigned testFfaPlaySeconds(){
        // Continuous test hosts can override the original ten-minute clock.
        if(!std::getenv("LITE_CPP_PERIVERKA_CONTINUOUS")&&!std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND"))return 600u;
        const char* value=std::getenv("LITE_CPP_TEST_FFA_PLAY_SECONDS");char* end=nullptr;
        const auto seconds=value?std::strtoul(value,&end,10):0;
        return end&&!*end&&seconds>=30&&seconds<=600?static_cast<unsigned>(seconds):600u;
    }
    static bool configurePerspective(Connection&c){
        Connection::Bunch view;view.chIndex=3;view.chType=Connection::kChTypeActor;view.reliable=true;
        if(!c.queueBunch(view,[](Writer&w){Writer props(32);props.writeBit(0);props.writeIntPacked(77);props.writeBit(useFpp()?1:0);props.writeIntPacked(0);block(w,props);}))return false;
        view.chIndex=2;
        return c.queueBunch(view,[](Writer&w){Writer props(64);props.writeBit(0);props.writeIntPacked(64);props.writeInt32(1);props.writeIntPacked(0);block(w,props);});
    }
    static bool retryPossession(Connection&c,std::uint32_t pawn,bool reconnect=false,bool restartPawn=true){
        Connection::Bunch b;b.chIndex=2;b.chType=Connection::kChTypeActor;b.reliable=true;
        return c.queueBunch(b,[&](Writer&w){
            if(restartPawn){Writer args(64);args.writeBit(1);args.writeIntPacked(pawn);rpc(w,40,args);}
            if(reconnect){Writer ready(33);ready.writeBit(1);ready.writeInt32(257);rpc(w,163,ready);
                Writer world(600);world.writeBit(1);rawVector(world,0,0,0);world.writeIntWrapped(3,4);world.writeInt32(0);for(int i=0;i<4;++i)rawVector(world,0,0,0);rpc(w,243,world);}
        });
    }
    bool start(){
        if(!c_.beginNativeObjects())return false;
        pc_=c_.allocateObject(0,"PlayerController",true);pawn_=c_.allocateObject(0,"PlayerPawn",true);state_=c_.allocateObject(0,"PlayerState",true);bag_=c_.allocateObject(pc_,"BackpackComponent_BP_C_0",true);
        pcArch_=asset("/Game/BluePrints/Core/PcLite/BP_STExtraPlayerControllerPC","Default__BP_STExtraPlayerControllerPC_C",2489608008u);
        pawnArch_=asset("/Game/BluePrints/Core/PcLite/BP_PlayerPawnPC","Default__BP_PlayerPawnPC_C",1550643539u);
        bagClass_=asset("/Game/BluePrints/Backpack/BackpackComponent_BP","BackpackComponent_BP_C",59981508u);
        const bool battleRoyale=std::getenv("LITE_CPP_MATCH_ERANGEL_BR")!=nullptr;
        if(battleRoyale)
            hudClass_=asset("/Game/LitePC/Blueprints/Game/BP_LitePCSurviveHUD","BP_LitePCSurviveHUD_C",0);
        else if (bodieTeam_)
            hudClass_=asset("/Game/LitePC/Blueprints/Game/BP_TeammatchHUD","BP_TeammatchHUD_C",0);
        else if(std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")&&std::getenv("LITE_CPP_TEST_FFA_HUD"))
            hudClass_=asset("/Game/LitePC/Blueprints/Game/BP_FreeForAllHUD","BP_FreeForAllHUD_C",0);
        else hudClass_=asset("/Game/LitePC/Blueprints/Game/BP_LitePCShootingRangeHUD","BP_LitePCShootingRangeHUD_C",4125789495u);
        if (bodieTeam_)
            stateArch_=asset("/Script/ShadowTrackerExtra","Default__TeamMatchPlayerState",0);
        else if(std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")&&std::getenv("LITE_CPP_TEST_FFA_PLAYER_STATE"))
            stateArch_=asset("/Script/ShadowTrackerExtra","Default__FreeForAllPlayerState",0);
        else stateArch_=asset("/Script/ShadowTrackerExtra","Default__TslLPCPlayerState",3722860839u);
        if(std::getenv("LITE_CPP_TEST_FFA_SHARED_SCORE"))testFfaSharedArch_=asset("/Script/ShadowTrackerExtra","Default__DeathMatchSharedPlayerState",0);
        if(!pc_||!pawn_||!bag_||!pcArch_||!pawnArch_||!bagClass_||!hudClass_)return false;
        move_=component(pawn_,"CharMoveComp",1734155007u);if(!move_)return false;
        attributes_=component(pawn_,"AttrModifyComponent",3217898126u);avatar_=component(pawn_,"CharacterAvatarComp_BP",143274534u);weaponManager_=component(pawn_,"CharacterWeaponManager",2628650232u);skill_=component(pawn_,"UAESkillManager",146659184u);breathe_=component(pawn_,"TslBreatheComp",2765252928u);
        for(auto entry:{std::make_pair("BP_VehicleUser",624167608u),std::make_pair("BP_CommonBtn",3214677446u),std::make_pair("BP_ServerSwitcher",3214677446u)}){auto id=component(pc_,entry.first,entry.second);if(!id)return false;controllerComponents_.push_back(id);}
        Connection::PlayerObjects objects;objects.controller=pc_;objects.pawn=pawn_;objects.backpack=bag_;objects.backpackClass=bagClass_;objects.movement=move_;objects.avatar=avatar_;objects.state=state_;objects.vehicleUser=controllerComponents_[0];objects.inventoryInstance=1;c_.setPlayerObjects(objects);
        Connection::Bunch exports;exports.chIndex=2;exports.chType=Connection::kChTypeActor;exports.reliable=true;exports.open=true;exports.partial=true;exports.partialInitial=true;exports.hasPackageMapExports=true;
        if(!c_.queueBunch(exports,[&](Writer&w){w.writeBit(0);w.writeUInt32(static_cast<std::uint32_t>(refs_.size()));for(const auto&ref:refs_){w.writeIntPacked(ref.guid);w.writeUInt8(ref.flags);w.writeIntPacked(ref.outer);if(ref.outer)w.writeUInt8(0);w.writeString(ref.path);if(ref.flags&4)w.writeUInt32(ref.checksum);}}))return false;
        Writer pc(4096);pc.writeBit(0);
        pc.writeIntPacked(13);pc.writeIntWrapped(2,4); // RemoteRole autonomous proxy
        pc.writeIntPacked(16);pc.writeIntPacked(pawn_);
        pc.writeIntPacked(17);pc.writeIntPacked(state_);
        pc.writeIntPacked(18);rawVector(pc,45000,20240,802);
        pc.writeIntPacked(23);pc.writeBit(!battleRoyale);
        pc.writeIntPacked(24);
        if (bodieTeam_) {
            const auto& spawn = bodieSpawn();
            rawVector(pc, spawn.x, spawn.y, spawn.z);
        }
        else if(std::getenv("LITE_CPP_TEST_COVER_START")&&std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND"))rawVector(pc,49170.f,32300.f,1189.59f);else if(std::getenv("LITE_CPP_TEST_MAP")&&std::string(std::getenv("LITE_CPP_TEST_MAP"))=="periverka"){if(useReadyArea())rawVector(pc,readySpawn_.x,readySpawn_.y,readySpawn_.z);else rawVector(pc,38162.7f,49420.6f,220.6f);}else if(std::getenv("LITE_CPP_TEST_MAP")&&std::string(std::getenv("LITE_CPP_TEST_MAP"))=="miramar")rawVector(pc,475508.0f,221161.6f,3826.6f);else if(std::getenv("LITE_CPP_TEST_ERANGEL"))rawVector(pc,796360.19f,19990.86f,528.53f);else if(std::getenv("LITE_CPP_TEST_TRAINING_WEAPON_START"))rawVector(pc,43030.f,20399.8f,720.f);else if(std::getenv("LITE_CPP_TEST_M762_START"))rawVector(pc,43035.0f,21007.6f,720.0f);else if(std::getenv("LITE_CPP_TEST_GRENADE_START"))rawVector(pc,47305.0f,30340.0f,720.0f);else if(std::getenv("LITE_CPP_TEST_PILLS_START"))rawVector(pc,46080.0f,20990.4f,750.0f);else if(std::getenv("LITE_CPP_TEST_DRINK_START"))rawVector(pc,45973.0f,21135.0f,750.0f);else if(std::getenv("LITE_CPP_TEST_BAG_START"))rawVector(pc,43500.5f,19690.0f,740.0f);else if(std::getenv("LITE_CPP_TEST_HELMET_START"))rawVector(pc,43516.2f,20945.0f,740.0f);else if(std::getenv("LITE_CPP_TEST_VEST_START"))rawVector(pc,43511.1f,21500.0f,730.0f);else if(std::getenv("LITE_CPP_TEST_WALL_START"))rawVector(pc,42546.7f,21069.4f,800.6f);else rawVector(pc,45212.4f,20389.5f,721.5f);
        // Keep the controller's character selection in sync with the possessed pawn.
        pc.writeIntPacked(25);pc.writeBit(appearance_.female);
        auto controllerItems = training::initialAppearanceItems(appearance_, useClothingAssociations_);
        controllerItems.insert(controllerItems.begin() + 2, training::kDefaultParachuteItem);
        pc.writeIntPacked(31);training::initialItems(pc,controllerItems);
        pc.writeIntPacked(37);pc.writeIntPacked(bag_);
        pc.writeIntPacked(40);pc.writeBit(0);pc.writeIntPacked(41);pc.writeBit(1);pc.writeIntPacked(43);pc.writeBit(!battleRoyale);
        if (battleRoyale) {
            pc.writeIntPacked(46); pc.writeFloat(120000.f);
            pc.writeIntPacked(47); pc.writeFloat(750.f);
            pc.writeIntPacked(49); pc.writeFloat(erangel::kAutomaticParachuteHeight);
            pc.writeIntPacked(54); pc.writeFloat(erangel::kAircraftHeight);
        }
        pc.writeIntPacked(55);inventory::name(pc,battleRoyale?"ActiveState":"FightingState");pc.writeIntPacked(60);pc.writeIntPacked(pawn_);pc.writeIntPacked(0);
        inventory::Item parent;parent.id.instance=1;parent.id.type=1073741825;parent.id.specific=1;parent.type=0;parent.maxCount=0;parent.associationCount=6;
        const std::vector<std::string> slotNames={"2","EAvatarSlotType::EAvatarSlotType_HairEquipemtSlot","1","EAvatarSlotType::EAvatarSlotType_HeadEquipemtSlot","11","EAvatarSlotType::EAvatarSlotType_ParachuteEquipemtSlot"};
        for(unsigned i=0;i<6;++i){inventory::ItemId clothing;clothing.type=4;clothing.instance=i<2?6:i<4?2:7;clothing.specific=i<2?appearance_.hair:i<4?appearance_.face:703001;parent.associations.push_back({static_cast<std::uint16_t>(i),slotNames[i],clothing,0});}
        const auto clothes = training::clothingSlots(appearance_);
        if (useClothingAssociations_) {
            constexpr const char* slotLabels[] = {"Hat", "Face", "Clothes", "Pants", "Shoes"};
            for (const auto& slot : clothes) {
                inventory::ItemId clothing;
                clothing.type = 4;
                clothing.instance = slot.instance;
                clothing.specific = slot.specific;
                parent.associations.push_back({parent.associationCount++, std::to_string(slot.index), clothing, 0});
                parent.associations.push_back({parent.associationCount++,
                    std::string("EAvatarSlotType::EAvatarSlotType_") + slotLabels[slot.index - 3] + "EquipemtSlot", clothing, 0});
            }
        }
        const auto top = std::find_if(clothes.begin(), clothes.end(), [](const auto& slot) { return slot.index == 5; });
        c_.setMatchWardrobe(parent.associationCount, appearance_.female, top->specific, top->instance);
        Writer parentData(kControllerStartupBufferBits);inventory::delta(parentData,1,{{0,parent,0x7ffffe}});if(parentData.isError())return false;
        initialBag_.writeBit(0);initialBag_.writeIntPacked(3);initialBag_.writeFloat(70);
        net::BitReader parentReader(parentData.data(),parentData.numBits());parentReader.readBit();while(!parentReader.atEnd())initialBag_.writeBit(parentReader.readBit());if(initialBag_.isError())return false;
        if(!actor(2,pc_,pcArch_,true,pc))return false;
        Connection::Bunch client;
        client.chIndex=2;client.chType=Connection::kChTypeActor;client.reliable=true;
        if(!c_.queueBunch(client,[&](Writer&w){Writer args(64);args.writeBit(1);args.writeIntPacked(hudClass_);rpc(w,47,args);Writer empty(1);rpc(w,59,empty);Writer voice(1);voice.writeBit(0);rpc(w,19,voice);Writer cap(33);cap.writeBit(1);cap.writeInt32(100000);rpc(w,16,cap);Writer rotation(64);rotation.writeBit(1);rotation.writeBit(useReadyArea());if(useReadyArea())rotation.writeIntWrapped(compressedAngle(readySpawn_.pitch),65536);rotation.writeBit(1);rotation.writeIntWrapped(bodieTeam_?bodieYaw():useReadyArea()?compressedAngle(readySpawn_.yaw):16111,65536);rotation.writeBit(0);rotation.writeBit(0);rpc(w,11,rotation);rpc(w,149,empty);}))return false;
        return c_.flush();
    }
    bool startErangelObserver(const std::array<float,3>& camera) {
        if (!c_.beginNativeObjects()) return false;
        pc_ = c_.allocateObject(0, "PlayerController", true);
        state_ = c_.allocateObject(0, "PlayerState", true);
        pcArch_ = asset("/Game/BluePrints/Core/PcLite/BP_STExtraPlayerControllerPC",
                        "Default__BP_STExtraPlayerControllerPC_C", 2489608008u);
        pawnArch_ = asset("/Game/BluePrints/Core/PcLite/BP_PlayerPawnPC",
                          "Default__BP_PlayerPawnPC_C", 1550643539u);
        // The PC HUD, map grid and ping widget require the native PC player state.
        stateArch_ = asset("/Script/ShadowTrackerExtra", "Default__TslLPCPlayerState", 3722860839u);
        hudClass_ = asset("/Game/LitePC/Blueprints/Game/BP_LitePCSurviveHUD", "BP_LitePCSurviveHUD_C", 0);
        observerRemoteStateArch_ = asset("/Script/ShadowTrackerExtra", "Default__TslLPCPlayerState", 3722860839u);
        if (!pc_ || !state_ || !pcArch_ || !pawnArch_ || !stateArch_ || !hudClass_ || !observerRemoteStateArch_) return false;
        Connection::PlayerObjects objects;
        objects.controller = pc_;
        objects.state = state_;
        objects.pawn = objects.backpack = objects.backpackClass = objects.movement = 0;
        c_.setPlayerObjects(objects);

        Connection::Bunch exports;
        exports.chIndex = 2;
        exports.chType = Connection::kChTypeActor;
        exports.reliable = exports.open = exports.partial = exports.partialInitial = exports.hasPackageMapExports = true;
        if (!c_.queueBunch(exports, [&](Writer& writer) {
            writer.writeBit(0);
            writer.writeUInt32(static_cast<std::uint32_t>(refs_.size()));
            for (const auto& ref : refs_) {
                writer.writeIntPacked(ref.guid); writer.writeUInt8(ref.flags); writer.writeIntPacked(ref.outer);
                if (ref.outer) writer.writeUInt8(0);
                writer.writeString(ref.path); writer.writeUInt32(ref.checksum);
            }
        })) return false;
        Writer controller(256);
        controller.writeBit(0);
        controller.writeIntPacked(13); controller.writeIntWrapped(2, 4);
        controller.writeIntPacked(17); controller.writeIntPacked(state_);
        if (std::getenv("LITE_CPP_MATCH_ERANGEL_BR")) {
            controller.writeIntPacked(21); controller.writeBit(1); // Observer before HUD creation.
        }
        controller.writeIntPacked(22); controller.writeBit(1);
        controller.writeIntPacked(24); rawVector(controller, camera[0], camera[1], camera[2]);
        controller.writeIntPacked(53); controller.writeIntWrapped(1, 16); // FromBeginning
        controller.writeIntPacked(0);
        if (!actor(2, pc_, pcArch_, true, controller)) return false;

        Connection::Bunch startup;
        startup.chIndex = 2;
        startup.chType = Connection::kChTypeActor;
        startup.reliable = true;
        return c_.queueBunch(startup, [&](Writer& writer) {
            Writer hud(64); hud.writeBit(1); hud.writeIntPacked(hudClass_);
            rpc(writer, 47, hud); // ClientSetHUD
            Writer voice(1); rpc(writer, 59, voice); // ClientVoiceHandshakeComplete
        }) && c_.flush();
    }

    bool enterErangelObserver(const std::array<float,3>& camera) {
        Connection::Bunch observer;
        observer.chIndex = 2;
        observer.chType = Connection::kChTypeActor;
        observer.reliable = true;
        if (!c_.queueBunch(observer, [&](Writer& writer) {
            Writer controller(256);
            controller.writeBit(0);
            if (std::getenv("LITE_CPP_MATCH_ERANGEL_BR")) {
                controller.writeIntPacked(21); controller.writeBit(0); // Free-camera heading reads local ControlRotation.
            }
            controller.writeIntPacked(22); controller.writeBit(0); // Keep the native view-rotation selector out of follow mode.
            controller.writeIntPacked(0);
            block(writer, controller);
            Writer state(128);
            state.writeBit(1); inventory::name(state, "Spectating");
            rpc(writer, 24, state); // ClientGotoState
            Writer waiting(1); waiting.writeBit(0);
            rpc(writer, 48, waiting); // ClientSetSpectatorWaiting
            Writer allowed(1); allowed.writeBit(1);
            rpc(writer, 143, allowed); // ClientSetCanAllSpectate
            Writer teleport(160);
            teleport.writeBit(1); rawVector(teleport, camera[0], camera[1], camera[2]);
            rpc(writer, 141, teleport); // ClientResponseObserverTeleport (initial free camera only).
        }) || !c_.testTrainingLook(-30.f,0.f) || !c_.flush()) return false;
        publishedObserverMode_ = Connection::ObserverCameraMode::Free;
        publishedObserverActor_ = pc_;
        c_.beginObserverPresentation(camera);
        ogbg::log::info("observer", "Observer initial circle camera; x=" + std::to_string(camera[0]) +
            " y=" + std::to_string(camera[1]) + " z=" + std::to_string(camera[2]) + " delay_ms=2000");
        return true;
    }

    bool queueObserverProperties(int channel, const Writer& fields) {
            if (fields.isError()) return false;
            Writer payload(fields.numBits() + 64);
            block(payload, fields);
            if (payload.isError()) return false;
            constexpr std::size_t fragmentBits = 1180 * 8;
            Connection::Bunch bunch;
            bunch.chIndex = channel;
            bunch.chType = Connection::kChTypeActor;
            bunch.reliable = true;
            bunch.partial = payload.numBits() > fragmentBits;
            for (std::size_t offset = 0; offset < payload.numBits(); offset += fragmentBits) {
                const auto bits = (std::min)(fragmentBits, payload.numBits() - offset);
                bunch.partialInitial = bunch.partial && offset == 0;
                bunch.partialFinal = bunch.partial && offset + bits == payload.numBits();
                if (!c_.queueBunch(bunch, [&](Writer& writer) {
                    writer.serializeBits(payload.data() + offset / 8, bits);
                })) return false;
            }
            return true;
    }

    const ObserverPlayerState* ensureObserverPlayerState(unsigned id,const std::string& name) {
        if (const auto it=observerPlayerStates_.find(id);it!=observerPlayerStates_.end()) return &it->second;
        if (!observerRemoteStateArch_ || nextRemotePawnChannel_>=3000) return nullptr;
        ObserverPlayerState state;
        state.channel=nextRemotePawnChannel_++;
        state.actor=c_.allocateObject(0,"ObserverPlayerState_"+std::to_string(id),true);
        if (!state.actor) return nullptr;
        Writer props(1536);props.writeBit(0);
        props.writeIntPacked(13);props.writeIntWrapped(1,4);
        props.writeIntPacked(22);props.writeInt32(257u+id);
        props.writeIntPacked(23);props.writeString(name);
        props.writeIntPacked(26);props.writeInt32(16);props.writeString(name);
        props.writeIntPacked(39);props.writeBit(1); // isReconnected, matching normal PC startup.
        props.writeIntPacked(54);props.writeString(name); // PC AccountId, stable per participant.
        props.writeIntPacked(61);props.writeBit(0); // Clear PC bQuitter for connected participants; native map prunes quitters.
        props.writeIntPacked(0);
        if (!actor(state.channel,state.actor,observerRemoteStateArch_,false,props)) return nullptr;
        return &observerPlayerStates_.emplace(id,state).first->second;
    }

    bool publishErangelObserverMap(const std::vector<erangel::ObserverMapPlayer>& players) {
        // The PC map consumes GameState.PlayerArray and STExtraPlayerState.ServerSelfLocAndRot.
        // The mobile OBState/TotalPlayers arrays are not used by this map grid.
        for (const auto& item : players) {
            if (item.key<257u) return false;
            const auto id=item.key-257u;
            const auto* global=ensureObserverPlayerState(id,item.name);
            if (!global) return false;
            const auto old=std::find_if(observerMapPlayers_.begin(),observerMapPlayers_.end(),
                [&](const auto& previous){return previous.key==item.key;});
            if (old!=observerMapPlayers_.end() && erangel::sameObserverRoster(*old,item) &&
                erangel::sameObserverPosition(*old,item)) continue;
            Writer props(512);
            if (!erangel::writePcObserverState(props,item)) return false;
            if (!queueObserverProperties(global->channel,props)) return false;
        }
        for (const auto& old:observerMapPlayers_) {
            if (std::any_of(players.begin(),players.end(),[&](const auto& item){return item.key==old.key;})) continue;
            const auto global=observerPlayerStates_.find(old.key-257u);
            if (global==observerPlayerStates_.end()) continue;
            Writer props(48);props.writeBit(0);
            props.writeIntPacked(40);props.writeIntWrapped(5,8); // InDied: retire its map icon.
            props.writeIntPacked(46);props.writeFloat(0.f);props.writeIntPacked(0);
            if (!queueObserverProperties(global->second.channel,props)) return false;
        }
        observerMapPlayers_=players;
        return true;
    }

    bool publishObserverInventory(const std::vector<inventory::Item>& items) {
        if (items.size() > 256) return false;
        Writer fields(512 * 1024);
        fields.writeBit(0);
        fields.writeIntPacked(52); // STExtraPlayerController.ObservedItemList (native FRepLayout).
        inventory::u16(fields, static_cast<std::uint16_t>(items.size()));
        for (std::size_t index=0;index<items.size();++index) {
            for (unsigned field=1;field<=23;++field) {
                fields.writeIntPacked(static_cast<std::uint32_t>(index*23+field));
                inventory::field(fields,items[index],field);
            }
        }
        fields.writeIntPacked(0);fields.writeIntPacked(0);
        const std::vector<unsigned char> encoded(fields.data(),fields.data()+fields.numBytes());
        if (observerInventoryBits_==fields.numBits() && observerInventoryPublished_==encoded) return true;
        if (!queueObserverProperties(2,fields)) return false;
        observerInventoryBits_=fields.numBits();observerInventoryPublished_=encoded;
        return true;
    }

    unsigned requestedObserverTarget() {
        const auto guid = c_.takeRequestedObserverActor();
        if (guid) {
            for (const auto& [id, actor] : remotePawns_)
                if (actor.pawn == guid) return id;
        }
        return 0;
    }

    bool updateObserverView(std::optional<int> kills = {}) {
        const auto mode = c_.observerCameraMode();
        const bool free = mode == Connection::ObserverCameraMode::Free;
        bool refreshRidingView=false;
        if(free)observerFollowRidingState_.reset();
        else if(const auto pawn=remotePawns_.find(observerFollowId_);pawn!=remotePawns_.end()&&pawn->second.combat){
            constexpr std::uint32_t ridingMask=(1u<<19)|(1u<<20);
            const auto riding=pawn->second.combat->simulatedStates()&ridingMask;
            refreshRidingView=observerFollowRidingState_&&*observerFollowRidingState_!=riding;
            observerFollowRidingState_=riding;
        }
        if (free || observerFollowId_) followErangelObserverTarget(observerFollowId_,refreshRidingView);
        if (const auto ping = c_.observerPing(); ping && ping != observerPingSent_) {
            Connection::Bunch update;
            update.chIndex = 4;
            update.chType = Connection::kChTypeActor;
            update.reliable = true;
            update.observerImmediate = true;
            if (!c_.queueBunch(update, [&](Writer& writer) {
                Writer state(48);
                state.writeBit(0);
                state.writeIntPacked(21); state.writeUInt8(*ping); // APlayerState::Ping (RTT / 4)
                state.writeIntPacked(0);
                block(writer, state);
            })) return false;
            observerPingSent_ = ping;
        }
        if (!free) {
            const auto pawn = remotePawns_.find(observerFollowId_);
            const auto anchorNow=std::chrono::steady_clock::now();
            if(pawn!=remotePawns_.end() && anchorNow>=observerLastFollowAnchor_+std::chrono::milliseconds(250)){
                const auto& p=pawn->second.position;
                if(std::all_of(p,p+3,[](float v){return std::isfinite(v)&&std::abs(v)<2100000.f;})){
                    Connection::Bunch anchor;anchor.chIndex=2;anchor.chType=Connection::kChTypeActor;
                    anchor.observerFollowOnly=true;
                    if(!c_.queueBunch(anchor,[&](Writer&w){
                        Writer fields(256);fields.writeBit(0);
                        fields.writeIntPacked(18);rawVector(fields,p[0],p[1],p[2]);
                        fields.writeIntPacked(24);rawVector(fields,p[0],p[1],p[2]);
                        fields.writeIntPacked(0);block(w,fields);
                    }))return false;
                    observerLastFollowAnchor_=anchorNow;
                }
            }
            if (pawn != remotePawns_.end() && pawn->second.combat) {
                const auto view = pawn->second.combat->view;
                const auto now = std::chrono::steady_clock::now();
                constexpr auto angleUpdateInterval = std::chrono::milliseconds(45);
                constexpr auto idleRefreshInterval = std::chrono::milliseconds(250);
                const auto interval = view != observerFollowView_ ? angleUpdateInterval : idleRefreshInterval;
                if (now >= observerLastFollowView_ + interval) {
                    Connection::Bunch camera;
                    camera.chIndex = 2;
                    camera.chType = Connection::kChTypeActor;
                    camera.observerFollowOnly = true;
                    if (!c_.queueBunch(camera, [&](Writer& writer) {
                        Writer props(80);
                        props.writeBit(0);
                        // APlayerController::TargetViewRotation is the stock
                        // spectator POV input. ControlRotation belongs to free view.
                        ffa::writeRemoteControlRotation(props, view, 19);
                        props.writeIntPacked(0);
                        block(writer, props);
                    })) return false;
                    constexpr float degrees = 360.f / 65536.f;
                    // The minimap uses controller heading, while the POV uses TargetViewRotation.
                    if (!c_.testTrainingLook((view & 65535u) * degrees,
                            (view >> 16) * degrees, false, true)) return false;
                    observerFollowView_ = view;
                    observerLastFollowView_ = now;
                }
            }
        }
        if (!free && kills) {
            auto pawn = remotePawns_.find(observerFollowId_);
            if (pawn != remotePawns_.end() && pawn->second.teamStateChannel && pawn->second.observerKills != *kills) {
                // The stock observer player card reads Kills from the followed PlayerState.
                Connection::Bunch score;
                score.chIndex = pawn->second.teamStateChannel;
                score.chType = Connection::kChTypeActor;
                score.reliable = true;
                if (!c_.queueBunch(score, [&](Writer& writer) {
                    Writer state(128);
                    state.writeBit(0);
                    state.writeIntPacked(29); state.writeInt32(*kills);
                    state.writeIntPacked(68); state.writeInt32(*kills);
                    state.writeIntPacked(0);
                    block(writer, state);
                })) return false;
                pawn->second.observerKills = *kills;
            }
        }
        return true;
    }

    bool followErangelObserverTarget(unsigned id,bool forceRefresh=false) {
        if(observerFollowId_!=id)observerFollowRidingState_.reset();
        observerFollowId_ = id;
        const auto mode = c_.observerCameraMode();
        const bool free = mode == Connection::ObserverCameraMode::Free;
        const auto found = remotePawns_.find(id);
        const auto target = free ? pc_ : (id ? (found == remotePawns_.end() ? 0u : found->second.pawn) : battleRoyaleAircraft_);
        if (!target) return false;
        if (!forceRefresh && target == publishedObserverActor_ && mode == publishedObserverMode_) return true;
        if (publishedObserverActor_ && publishedObserverActor_ != pc_) {
            for (const auto& [oldId, oldPawn] : remotePawns_) {
                if (oldPawn.pawn != publishedObserverActor_) continue;
                Connection::Bunch oldView;oldView.chIndex=oldPawn.channel;
                oldView.chType=Connection::kChTypeActor;oldView.reliable=true;
                if (!c_.queueBunch(oldView,[&](Writer& writer) {
                    Writer props(32);props.writeBit(0);props.writeIntPacked(77);props.writeBit(0);
                    props.writeIntPacked(0);block(writer,props);
                })) return false;
                break;
            }
        }
        if (free) {
            Connection::Bunch clear;clear.chIndex=2;clear.chType=Connection::kChTypeActor;
            clear.reliable=true;clear.observerImmediate=true;
            if (!c_.queueBunch(clear,[&](Writer& writer) {
                Writer props(64);props.writeBit(0);
                // These client view selectors choose the minimap heading source.
                // Observer authority remains on the PlayerState and server connection.
                if(std::getenv("LITE_CPP_MATCH_ERANGEL_BR")){props.writeIntPacked(21);props.writeBit(0);}
                props.writeIntPacked(22);props.writeBit(0);
                props.writeIntPacked(60);props.writeIntPacked(0);
                props.writeIntPacked(0);block(writer,props);
            })) return false;
            // STSpectatorPawn has already detached locally. Rebuilding or targeting
            // the controller here would reset its current camera and input.
            publishedObserverActor_ = target;
            publishedObserverMode_ = mode;
            return true;
        }
        Connection::Bunch update;
        update.chType = Connection::kChTypeActor;
        update.reliable = true;
        if (id) {
            update.chIndex = found->second.channel;
            if (!c_.queueBunch(update, [&](Writer& writer) {
                Writer pawn(32);
                pawn.writeBit(0);
                pawn.writeIntPacked(77); pawn.writeBit(mode == Connection::ObserverCameraMode::Player);
                pawn.writeIntPacked(0);
                block(writer, pawn);
            })) return false;
        }
        update.chIndex = 2;
        update.observerFollowOnly = true;
        if (!c_.queueBunch(update, [&](Writer& writer) {
            Writer props(64);props.writeBit(0);
            if(std::getenv("LITE_CPP_MATCH_ERANGEL_BR")){props.writeIntPacked(21);props.writeBit(1);}
            props.writeIntPacked(22);props.writeBit(1);
            props.writeIntPacked(60);props.writeIntPacked(id ? target : 0); // Observed character; no possession.
            props.writeIntPacked(0);block(writer,props);
            Writer style(128);
            style.writeBit(1); inventory::name(style, "Default");
            rpc(writer, 44, style);
            Writer view(64);
            view.writeBit(1); view.writeIntPacked(target); view.writeBit(0);
            rpc(writer, 49, view);
            Writer changed(1);changed.writeBit(0);
            rpc(writer,249,changed); // STExtraPlayerController::SpectatorCameraChange_Broadcast(false).
        }) || !c_.flush()) return false;
        publishedObserverActor_ = target;
        publishedObserverMode_ = mode;
        observerFollowView_.reset();
        observerLastFollowView_ = {};
        observerLastFollowAnchor_ = {};
        return true;
    }

    bool configureReadyView(){
        if (bodieTeam_)
            return c_.testTrainingLook(0.f,bodieYaw() ? 180.f : 0.f);
        return !useReadyArea()||c_.testTrainingLook(readySpawn_.pitch,readySpawn_.yaw);
    }
    struct PreservedVitals { float health; float boost; };
    bool spawnPawn(const ffa::Spawn* arenaSpawn=nullptr, std::optional<PreservedVitals> vitals=std::nullopt){
        if (bodieTeam_) c_.setBodiePreparationGate(arenaSpawn ? std::nullopt : std::optional{bodieSpawnIndex()});
        Writer pawn(2048);pawn.writeBit(0);pawn.writeIntPacked(11);pawn.writeIntPacked(pawn_);pawn.writeIntPacked(13);pawn.writeIntWrapped(2,4);pawn.writeIntPacked(16);pawn.writeIntPacked(pc_);pawn.writeIntPacked(17);pawn.writeIntPacked(state_);
        pawn.writeIntPacked(45);pawn.writeBit(appearance_.female);
        pawn.writeIntPacked(46);
        auto pawnItems = training::initialAppearanceItems(appearance_, useClothingAssociations_);
        if (std::getenv("LITE_CPP_MATCH_ERANGEL_BR")) pawnItems.push_back(training::kDefaultParachuteItem);
        training::initialItems(pawn, pawnItems);
        pawn.writeIntPacked(47);pawn.writeUInt32(257); // first Training player key
        pawn.writeIntPacked(48);pawn.writeString(name_);
        pawn.writeIntPacked(49);pawn.writeInt32(bodieTeam_ ? static_cast<int>(bodieTeam_) :
                                                ffaPlayerId_ ? static_cast<int>(ffaPlayerId_) : 1);
        // Diagnostic only: exercise healing with an injured player in an isolated test.
        if (vitals) {
            pawn.writeIntPacked(67); pawn.writeFloat(vitals->boost);
            pawn.writeIntPacked(72); pawn.writeFloat(vitals->health);
        } else if(std::getenv("LITE_CPP_TEST_LOW_HEALTH")){pawn.writeIntPacked(72);pawn.writeFloat(40.0f);}
        // A respawn creates a different actor/channel. Initialize its view
        // before possession; the initial channel-3 perspective update cannot
        // configure later pawns and otherwise leaves the local helmet visible.
        pawn.writeIntPacked(77);pawn.writeBit(useFpp()?1:0);
        pawn.writeIntPacked(82);pawn.writeIntPacked(pc_); // NetOwnerController
        pawn.writeIntPacked(87);pawn.writeInt32(8); // EPawnState::Stand (1 << 3)
        pawn.writeIntPacked(99);pawn.writeIntWrapped(6,8); // built-in footwear sound set
        pawn.writeIntPacked(101);pawn.writeIntPacked(pc_); // STPlayerController
        pawn.writeIntPacked(0);
        if(!actor(pawnChannel_,pawn_,pawnArch_,false,pawn,arenaSpawn))return false;
        if(!retryPossession(c_,pawn_))return false;return c_.flush();
    }
    // Isolated lifecycle probe: create a fresh pawn rather than clearing a
    // dead character in place. Inventory restoration and observers are tested
    // separately before enabling this in any normal match.
    bool testFfaRespawn(std::optional<std::size_t> arenaSpawn){
        // Remote players start at channel 1000. Reserve 550–999 for owning pawns.
        if(!std::getenv("LITE_CPP_TEST_FFA_RESPAWN")||!worldReady_||pawnChannel_>=999)return false;
        if(arenaSpawn&&*arenaSpawn>=(bodieTeam_ ? bodie::kSpawns.size() : ffa::kPeriverkaSpawns.size()))return false;
        const bool atTables=!arenaSpawn;
        if(atTables)readySpawn_=roundReadySpawn_;
        Connection::Bunch close;close.chIndex=pawnChannel_;close.chType=Connection::kChTypeActor;close.reliable=true;close.close=true;
        if(!c_.queueBunch(close,[](Writer&){} )||!c_.flush())return false;
        const auto first=refs_.size();const int next=++testRespawnCount_;
        pawn_=c_.allocateObject(0,"FfaRespawnPawn_"+std::to_string(next),true);if(!pawn_)return false;
        move_=component(pawn_,"CharMoveComp",1734155007u);
        attributes_=component(pawn_,"AttrModifyComponent",3217898126u);avatar_=component(pawn_,"CharacterAvatarComp_BP",143274534u);
        weaponManager_=component(pawn_,"CharacterWeaponManager",2628650232u);skill_=component(pawn_,"UAESkillManager",146659184u);breathe_=component(pawn_,"TslBreatheComp",2765252928u);
        if(!move_||!attributes_||!avatar_||!weaponManager_||!skill_||!breathe_)return false;
        Connection::Bunch exports;exports.chIndex=2;exports.chType=Connection::kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;
        if(!c_.queueBunch(exports,[&](Writer&w){w.writeBit(0);w.writeUInt32(static_cast<std::uint32_t>(refs_.size()-first));for(auto i=first;i<refs_.size();++i){const auto& ref=refs_[i];w.writeIntPacked(ref.guid);w.writeUInt8(ref.flags);w.writeIntPacked(ref.outer);if(ref.outer)w.writeUInt8(0);w.writeString(ref.path);if(ref.flags&4)w.writeUInt32(ref.checksum);}})||!c_.flush())return false;
        pawnChannel_=549+next;
        const auto* location=arenaSpawn?&bodie::arenaSpawn(*arenaSpawn):nullptr;
        if(!c_.testReplaceFfaPawn(pawn_,move_,avatar_,pawnChannel_,arenaSpawn)||!spawnPawn(location))return false;
        Connection::Bunch controller;controller.chIndex=2;controller.chType=Connection::kChTypeActor;controller.reliable=true;controller.hasMustBeMappedGuids=true;
        if(!c_.queueBunch(controller,[&](Writer&w){inventory::u16(w,1);w.writeIntPacked(pawn_);Writer props(128);props.writeBit(0);props.writeIntPacked(16);props.writeIntPacked(pawn_);
            if(std::getenv("LITE_CPP_TEST_FFA_SPECTATOR_FLAG")){props.writeIntPacked(22);props.writeBit(0);}
            props.writeIntPacked(60);props.writeIntPacked(pawn_);props.writeIntPacked(0);block(w,props,true);
            if(std::getenv("LITE_CPP_TEST_FFA_DEATH_VIEW")){
                Writer mode(192);mode.writeBit(1);inventory::name(mode,"Default");rpc(w,44,mode);
            }
            // Stock FFA uses ClientRestart with the freshly possessed pawn.
            Writer restarted(64);restarted.writeBit(1);restarted.writeIntPacked(pawn_);rpc(w,39,restarted);
            if(std::getenv("LITE_CPP_TEST_FFA_DEATH_VIEW")){
                Writer alive(1);alive.writeBit(0);rpc(w,249,alive);
            }
        }))return false;
        if(!c_.flush()||!c_.testRestoreFfaRespawnEquipment()||(atTables&&!configureReadyView()))return false;
        if(location)ogbg::log::info("ffa-probe","arena respawn location: "+std::to_string(location->x)+","+
            std::to_string(location->y)+","+std::to_string(location->z));
        else ogbg::log::info("ffa-probe","round preparation pawn created at tables");
        return true;
    }
    bool spawnPlayerState(bool observer = false){
        const bool battleRoyale = std::getenv("LITE_CPP_MATCH_ERANGEL_BR") != nullptr;
        Writer state(2048);state.writeBit(0);state.writeIntPacked(12);state.writeIntPacked(pc_);state.writeIntPacked(13);state.writeIntWrapped(1,4);
        if (observer) {
            state.writeIntPacked(19); state.writeBit(1); // bIsSpectator
            state.writeIntPacked(20); state.writeBit(1); // bOnlySpectator
        }
        state.writeIntPacked(22);state.writeInt32(257);
        if (!battleRoyale || observer) { state.writeIntPacked(23); state.writeString(name_); }
        state.writeIntPacked(26);state.writeInt32(16);state.writeString(name_); // UniqueNetIdString, LAN identity
        state.writeIntPacked(31);state.writeInt32(bodieTeam_ ? static_cast<int>(bodieTeam_) : ffaPlayerId_?static_cast<int>(ffaPlayerId_):1);
        state.writeIntPacked(39);state.writeBit(1);
        if (!observer) { state.writeIntPacked(51);inventory::u16(state,1);state.writeIntPacked(1);state.writeIntPacked(state_);state.writeIntPacked(0); }
        if (!battleRoyale || observer) { state.writeIntPacked(54); state.writeString(name_); }
        state.writeIntPacked(61);state.writeBit(0);
        if (observer) { state.writeIntPacked(66); state.writeIntWrapped(1, 16); }
        state.writeIntPacked(74);state.writeFloat(1);
        state.writeIntPacked(76);state.writeFloat(1);
        state.writeIntPacked(78);state.writeString("EDITOR_REPORT_TOKEN");
        state.writeIntPacked(86);state.writeInt32(bodieTeam_ ? static_cast<int>(bodieTeam_) : 1);
        state.writeIntPacked(0);
        if(!actor(4,state_,stateArch_,false,state))return false;
        return c_.flush();
    }
    bool publishBattleRoyaleHudIdentity(const std::string& matchId) {
        Connection::Bunch update;
        update.chType=Connection::kChTypeActor;
        update.reliable=true;
        update.chIndex=4;
        // Send the name after the owning HUD has registered for player-state changes.
        if (!c_.queueBunch(update,[&](Writer& w){
            Writer state(2048);
            state.writeBit(0);
            state.writeIntPacked(23); state.writeString(name_);
            state.writeIntPacked(54); state.writeString(name_);
            state.writeIntPacked(0);
            block(w,state);
        })) return false;
        update.chIndex=5;
        return c_.queueBunch(update,[&](Writer& w){
            Writer state(512);
            state.writeBit(0);
            state.writeIntPacked(55); state.writeString(matchId);
            state.writeIntPacked(0);
            block(w,state);
        }) && c_.flush();
    }
    struct WeatherFixSelection {
        const char* id;
        const char* package;
        const char* world;
        const char* levelScript;
        int clearIndex;
    };
    static const WeatherFixSelection* selectedWeatherFix(){
        static const WeatherFixSelection levels[]={
            {"erangel", "/Game/Maps/PUBG_Forest/PUBG_Forest", "PUBG_Forest", "PUBG_Forest_C_1", 1},
            {"miramar", "/Game/Maps/PUBG_Desert/PUBG_Desert", "PUBG_Desert", "PUBG_Desert_C_0", 0},
            {"sanhok", "/Game/Maps/PUBG_Savage/PUBG_Savage_Main", "PUBG_Savage_Main", "PUBG_Savage_Main_C_1", 0},
            {"vikendi", "/Game/Maps/PUBG_DihorOtok/DihorOtok_Main", "DihorOtok_Main", "DihorOtok_Main_C_0", 0},
        };
        const char* value=std::getenv("LITE_CPP_TEST_MAP");
        std::string id=value&&*value?value:(std::getenv("LITE_CPP_TEST_ERANGEL")?"erangel":"");
        std::transform(id.begin(),id.end(),id.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
        for(const auto& level:levels)if(id==level.id)return &level;
        return nullptr;
    }
    bool restartFfaDashboard(){
        if(!worldReady_||!hudClass_)return false;
        Connection::Bunch hud;hud.chIndex=2;hud.chType=Connection::kChTypeActor;hud.reliable=true;
        return c_.queueBunch(hud,[&](Writer&w){
            Writer args(64);args.writeBit(1);args.writeIntPacked(hudClass_);rpc(w,47,args);
        })&&c_.flush();
    }
    bool publishMatchId(const std::string& matchId) {
        Connection::Bunch update;
        update.chType=Connection::kChTypeActor;
        update.reliable=true;
        update.chIndex=5;
        return c_.queueBunch(update,[&](Writer& w){
            Writer props(512);
            props.writeBit(0);
            props.writeIntPacked(55);
            props.writeString(matchId);
            props.writeIntPacked(0);
            block(w,props);
        }) && c_.flush();
    }

    bool spawnWorldState(const ffa::RoundClock& clock,const std::string& matchId, bool observer = false){
        // GameStateBase::bReplicatedHasBegunPlay starts the client world's actor ticks.
        // A possessed pawn alone is not sufficient: without this state the input
        // component exists, but the character never processes movement input.
        const auto first=refs_.size();
        const bool ffa=bodieTeam_||(std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")&&std::getenv("LITE_CPP_TEST_MAP")&&std::string(std::getenv("LITE_CPP_TEST_MAP"))=="periverka");
        const bool sharedClock=ffa&&std::getenv("LITE_CPP_TEST_FFA_SHARED_CLOCK");
        const bool battleRoyale=std::getenv("LITE_CPP_MATCH_ERANGEL_BR")!=nullptr;
        const bool waiting=ffa&&std::getenv("LITE_CPP_PERIVERKA_CONTINUOUS");
        const auto world=c_.allocateObject(0,battleRoyale?"BattleRoyaleGameState":bodieTeam_?"TeamMatchGameState":ffa?"FreeForAllGameState":"TrainingGameState",true);
        // FFA blueprint checksums and replication handles need verification with
        // the unchanged client; this branch is an isolated startup experiment.
        const auto archetype=battleRoyale?asset("/Game/BluePrints/Core/SurviveGameState","Default__SurviveGameState_C",0):
            bodieTeam_?asset("/Game/BluePrints/Core/TeamMatchMode/BP_TeamMatchGameState","Default__BP_TeamMatchGameState_C",0):
            ffa?asset("/Game/BluePrints/Core/DeathMatchFFAGameMode/BP_FreeForAllGameState","Default__BP_FreeForAllGameState_C",0):
                asset("/Game/Maps/Shooting_Range/SurviveGameState_Shooting","Default__SurviveGameState_Shooting_C",2602233546u);
        const auto mode=battleRoyale?asset("/Game/BluePrints/Core/Forest/BP_BattleRoyaleGameMode_PUBG","BP_BattleRoyaleGameMode_PUBG_C",0):
            bodieTeam_?asset(bodie::kModePackage,"BP_BattleRoyaleTeamMatchGameMode_C",0):
            ffa?asset("/Game/BluePrints/Core/DeathMatchFFAGameMode/BP_FreeForAllGameMode","BP_FreeForAllGameMode_C",0):
                asset("/Game/BluePrints/Core/PcLite/BP_BattleRoyalTrainingGameModePC","BP_BattleRoyalTrainingGameModePC_C",4125789495u);
        const auto spectator = observer
            ? asset("/Script/ShadowTrackerExtra", "STSpectatorPawn", 0)
            : asset("/Game/BluePrints/Core/VRSpectatorPawn","VRSpectatorPawn_C",1563541744u);
        if(!world||!archetype||!mode||!spectator)return false;
        if(ffa)ffaGameState_=world;
        if(ffa&&std::getenv("LITE_CPP_TEST_FFA_ROOF_REWARDS"))ffaItemNotify_=component(world,"ItemNotify",0);
        Connection::Bunch b;b.chIndex=5;b.chType=Connection::kChTypeActor;b.reliable=true;b.open=true;b.partial=true;b.partialInitial=true;b.hasPackageMapExports=true;
        if(!c_.queueBunch(b,[&](Writer&w){w.writeBit(0);w.writeUInt32(static_cast<std::uint32_t>(refs_.size()-first));for(auto i=first;i<refs_.size();++i){const auto&ref=refs_[i];w.writeIntPacked(ref.guid);w.writeUInt8(ref.flags);w.writeIntPacked(ref.outer);if(ref.outer)w.writeUInt8(0);w.writeString(ref.path);if(ref.flags&4)w.writeUInt32(ref.checksum);}}))return false;
        Writer props(1024);props.writeBit(0);
        props.writeIntPacked(16);props.writeBit(1); // world has begun play
        props.writeIntPacked(17);props.writeIntPacked(mode);
        props.writeIntPacked(18);props.writeFloat(sharedClock?clock.worldTime(testFfaPlaySeconds()):1.f);
        props.writeIntPacked(19);props.writeIntPacked(spectator);
        props.writeIntPacked(20);props.writeInt32(sharedClock?static_cast<int>(clock.playElapsed):0);
        props.writeIntPacked(21);inventory::name(props,battleRoyale?"WaitingToStart":"InProgress");
        if (battleRoyale) {
            props.writeIntPacked(32); // STExtraGameStateBase.bForbitAutoPick
            props.writeBit(1);
        }
        if(ffa&&std::getenv("LITE_CPP_TEST_FFA_COUNTING_FIELD")){props.writeIntPacked(42);props.writeBit(!waiting); }
        if(ffa&&std::getenv("LITE_CPP_TEST_FFA_WARMUP")){props.writeIntPacked(52);inventory::name(props,"ReadyState");}
        // SDK EGameModeType::ETeamDeathMatchFreeForAllGameMode = 6.
        // The inherited field has RepIndex 44; validate handle 53 in a client.
        if(ffa&&std::getenv("LITE_CPP_TEST_FFA_MODE_FIELD")){props.writeIntPacked(53);props.writeIntWrapped(bodieTeam_?5:6,8);}
        if(ffa&&!matchId.empty()){props.writeIntPacked(55);props.writeString(matchId);}
        if(sharedClock){
            props.writeIntPacked(56);props.writeFloat(clock.origin);
        }
        if (bodieTeam_) {
            props.writeIntPacked(57); props.writeInt32(2); // NumTeams
        }
        // Probe ReadyStateTime (RepIndex 52) independently before using it
        // as an actual match-start countdown.
        if(ffa&&(std::getenv("LITE_CPP_TEST_FFA_READY_FIELD")||std::getenv("LITE_CPP_TEST_FFA_WARMUP"))){props.writeIntPacked(61);props.writeInt32(waiting?-1:static_cast<int>(testFfaWarmupSeconds()));}
        // The original BP_FreeForAllGameMode defaults are MaxKill=20 and
        // PlayTime=600. Both fields were observed in the unchanged client's
        // stock DM header; match completion remains a separate server rule.
        if(ffa&&std::getenv("LITE_CPP_TEST_FFA_GOAL_FIELD")){props.writeIntPacked(69);props.writeFloat(bodieTeam_?40.f:20.f);}
        if (bodieTeam_) {
            for (const unsigned field : {71u, 72u}) {
                props.writeIntPacked(field); inventory::u16(props,2);
                for (unsigned index = 1; index <= 2; ++index) {
                    props.writeIntPacked(index); props.writeInt32(field == 71 ? index : index-1);
                }
                props.writeIntPacked(0);
            }
            writeBodieScoreArray(props, {});
        }
        if(ffa&&std::getenv("LITE_CPP_TEST_FFA_TIME_FIELD")){
            props.writeIntPacked(74);
            // The stock HUD caches this absolute deadline on initial setup.
            // A new connection can join after the session's clock has advanced.
            props.writeFloat(sharedClock?ffa::displayDeadline(testFfaPlaySeconds(),clock.origin):600.f);
        }
        // Handles are from the unmodified client's runtime FFA RepLayout.
        // Keep this one-player array probe isolated until received values and
        // multi-player updates are verified.
        if(ffa&&!bodieTeam_&&std::getenv("LITE_CPP_TEST_FFA_SCORE_LIST")&&!std::getenv("LITE_CPP_TEST_FFA_SCORE_DEFER")){
            props.writeIntPacked(80);inventory::u16(props,1);props.writeIntPacked(1);props.writeInt32(0);props.writeIntPacked(0);
            props.writeIntPacked(81);inventory::u16(props,1);props.writeIntPacked(1);props.writeIntPacked(state_);props.writeIntPacked(0);
        }
        if(battleRoyale){
            props.writeIntPacked(40);props.writeBit(0);
            props.writeIntPacked(42);props.writeBit(0);
            props.writeIntPacked(52);inventory::name(props,"ReadyState");
            props.writeIntPacked(53);props.writeIntWrapped(1,8); // ETypicalGameMode
            props.writeIntPacked(54);props.writeBit(useFpp()?1:0);
            if (!matchId.empty()) { props.writeIntPacked(55);props.writeString(matchId); }
            props.writeIntPacked(60);props.writeInt32(1); // solo
            props.writeIntPacked(61);props.writeInt32(-1);
        }else if(!ffa){
        props.writeIntPacked(27);props.writeInt32(1); // one live player
        props.writeIntPacked(28);props.writeInt32(1);
        for(auto handle:{29,30,32}){props.writeIntPacked(handle);props.writeBit(1);}
        props.writeIntPacked(39);props.writeBit(0);
        props.writeIntPacked(40);props.writeBit(1);
        props.writeIntPacked(41);props.writeBit(0);
        props.writeIntPacked(54);props.writeBit(useFpp()?1:0); // IsFPPGameMode
        if(!matchId.empty()){props.writeIntPacked(55);props.writeString(matchId);}
        props.writeIntPacked(56);props.writeFloat(1.f);
        for(auto handle:{57,58,65}){props.writeIntPacked(handle);props.writeInt32(1);}
        props.writeIntPacked(67);props.writeInt32(1800);
        }
        props.writeIntPacked(0);
        b.open=false;b.partialInitial=false;b.partialFinal=true;b.hasPackageMapExports=false;b.hasMustBeMappedGuids=true;
        if(!c_.queueBunch(b,[&](Writer&w){inventory::u16(w,3);w.writeIntPacked(archetype);w.writeIntPacked(mode);w.writeIntPacked(spectator);w.writeIntPacked(world);w.writeIntPacked(archetype);for(int i=0;i<4;++i)w.writeBit(0);block(w,props);
            if(ffaItemNotify_){Writer empty(32);empty.writeBit(0);empty.writeIntPacked(0);block(w,empty,true,false,ffaItemNotify_);}
        }))return false;
        worldReady_=true;
        if (bodieTeam_ && !loadBodieArena()) return false;
        const auto* map=selectedWeatherFix();
        if(map){
            // Select the map's original clear-weather level and lighting.
            const auto package=c_.allocateObject(0,map->package,false);
            const auto mapWorld=c_.allocateObject(package,map->world,false);
            const auto level=c_.allocateObject(mapWorld,"PersistentLevel",false);
            const auto script=c_.allocateObject(level,map->levelScript,false);
            if(!package||!mapWorld||!level||!script)return false;
            Connection::Bunch exp;exp.chIndex=6;exp.chType=Connection::kChTypeActor;exp.reliable=true;exp.open=true;exp.partial=true;exp.partialInitial=true;exp.hasPackageMapExports=true;
            if(!c_.queueBunch(exp,[&](Writer&w){w.writeBit(0);w.writeUInt32(4);
                for(auto entry:{Ref{package,0,0,map->package,1},Ref{mapWorld,package,0,map->world,1},Ref{level,mapWorld,0,"PersistentLevel",1},Ref{script,level,0,map->levelScript,1}}){w.writeIntPacked(entry.guid);w.writeUInt8(entry.flags);w.writeIntPacked(entry.outer);if(entry.outer)w.writeUInt8(0);w.writeString(entry.path);}
            }))return false;
            Connection::Bunch actor;actor.chIndex=6;actor.chType=Connection::kChTypeActor;actor.reliable=true;actor.partial=true;actor.partialFinal=true;actor.hasMustBeMappedGuids=true;
            if(!c_.queueBunch(actor,[&](Writer&w){inventory::u16(w,1);w.writeIntPacked(script);w.writeIntPacked(script);
                Writer weather(64);weather.writeBit(0);weather.writeIntPacked(17);weather.writeInt32(map->clearIndex);weather.writeIntPacked(0);block(w,weather);
            }))return false;
        }else{
            const char* mapName=std::getenv("LITE_CPP_TEST_MAP");
            if(!ffa&&(!mapName||!*mapName||std::string(mapName)=="training")&&!spawnTrainingTargets())return false;
        }
        return c_.flush();
    }
    bool spawnTrainingTargets(){
        // Replicate the 23 BP_ShootingPracticeTarget_* level actors in shooting_sublevel01
        // so the original client starts their movement and raises the pop-up targets.
        const auto subPkg=c_.allocateObject(0,"/Game/Maps/Shooting_Range/shooting_sublevel01",false);
        const auto subWorld=c_.allocateObject(subPkg,"shooting_sublevel01",false);
        const auto subLevel=c_.allocateObject(subWorld,"PersistentLevel",false);
        if(!subPkg||!subWorld||!subLevel)return false;
        static const char* const kTargetNames[]={
            "BP_ShootingPracticeTarget_91","BP_ShootingPracticeTarget_93",
            "BP_ShootingPracticeTarget_16","BP_ShootingPracticeTarget_12",
            "BP_ShootingPracticeTarget_2","BP_ShootingPracticeTarget_6",
            "BP_ShootingPracticeTarget_76","BP_ShootingPracticeTarget_75",
            "BP_ShootingPracticeTarget_82","BP_ShootingPracticeTarget_79",
            "BP_ShootingPracticeTarget_96","BP_ShootingPracticeTarget_74",
            "BP_ShootingPracticeTarget_77","BP_ShootingPracticeTarget_73",
            "BP_ShootingPracticeTarget_81","BP_ShootingPracticeTarget_27",
            "BP_ShootingPracticeTarget_31","BP_ShootingPracticeTarget_39",
            "BP_ShootingPracticeTarget_45","BP_ShootingPracticeTarget_83",
            "BP_ShootingPracticeTarget_35","BP_ShootingPracticeTarget_22",
            "BP_ShootingPracticeTarget_92"
        };
        for(std::size_t i=0;i<sizeof(kTargetNames)/sizeof(kTargetNames[0]);++i){
            const int ch=31+static_cast<int>(i);
            const auto targetGuid=c_.allocateObject(subLevel,kTargetNames[i],false);
            if(!targetGuid)return false;
            Connection::Bunch exp;exp.chIndex=ch;exp.chType=Connection::kChTypeActor;exp.reliable=true;exp.open=true;exp.partial=true;exp.partialInitial=true;exp.hasPackageMapExports=true;
            if(i==0){
                const Ref refs[]={
                    {subPkg,0,0,"/Game/Maps/Shooting_Range/shooting_sublevel01",7},
                    {subWorld,subPkg,0,"shooting_sublevel01",7},
                    {subLevel,subWorld,0,"PersistentLevel",7},
                    {targetGuid,subLevel,0x637466f0u,kTargetNames[i],7}
                };
                if(!c_.queueBunch(exp,[&](Writer&w){
                    w.writeBit(0);w.writeUInt32(4);
                    for(const auto&ref:refs){
                        w.writeIntPacked(ref.guid);w.writeUInt8(ref.flags);w.writeIntPacked(ref.outer);
                        if(ref.outer)w.writeUInt8(6);
                        w.writeString(ref.path);
                        if(ref.flags&4)w.writeUInt32(ref.checksum);
                    }
                }))return false;
            }else{
                const Ref ref{targetGuid,subLevel,0x637466f0u,kTargetNames[i],7};
                if(!c_.queueBunch(exp,[&](Writer&w){
                    w.writeBit(0);w.writeUInt32(1);
                    w.writeIntPacked(ref.guid);w.writeUInt8(ref.flags);w.writeIntPacked(ref.outer);
                    w.writeUInt8(6);
                    w.writeString(ref.path);
                    w.writeUInt32(ref.checksum);
                }))return false;
            }
            Connection::Bunch actor;actor.chIndex=ch;actor.chType=Connection::kChTypeActor;actor.reliable=true;actor.partial=true;actor.partialFinal=true;
            if(!c_.queueBunch(actor,[&](Writer&w){
                w.writeIntPacked(targetGuid);
                Writer props(64);
                props.writeBit(0);
                props.writeIntPacked(16);props.writeBit(1); // bHasActivatedMove
                props.writeIntPacked(17);props.writeBit(1); // bIsUp
                props.writeIntPacked(0);
                block(w,props);
            }))return false;
            c_.registerNativeTarget(targetGuid,ch);
        }
        return true;
    }
    // All peers receive the same match timeline, including late joiners.
    // These are the original GameState fields, not a client-side timer.
    bool tickSharedFfaWorld(unsigned seconds,bool finished=false,unsigned readyPulse=0,bool waiting=false,float origin=1.f,unsigned lateReadySeconds=0){
        if(!worldReady_||!std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")||!std::getenv("LITE_CPP_TEST_FFA_SHARED_CLOCK"))return false;
        const auto props=ffa::clockProperties(seconds,testFfaWarmupSeconds(),finished,testFfaPlaySeconds(),readyPulse,waiting,origin);
        if(props.isError())return false;
        Connection::Bunch b;b.chIndex=5;b.chType=Connection::kChTypeActor;b.reliable=true;
        if (finished && bodieTeam_) b.bodieRoundMessage=Connection::BodieRoundMessage::FinishedPhase;
        if(!c_.queueBunch(b,[&](Writer&w){block(w,props);}))return false;
        b.bodieRoundMessage=Connection::BodieRoundMessage::None;
        const bool showLateJoinPrompt=!finished&&!waiting&&lateReadySeconds>0;
        if(showLateJoinPrompt!=lateJoinPromptVisible_){
            // ReadyStateTime triggers the startup cue. Use the controller's
            // generic progress prompt for a private countdown.
            b.chIndex=2;
            if(!c_.queueBunch(b,[&](Writer&w){
                Writer args(320);
                ffa::lateJoinPromptArguments(args,showLateJoinPrompt?lateReadySeconds:0);
                rpc(w,192,args); // STExtraPlayerController.S2C_SetSkillPrompt
            }))return false;
            lateJoinPromptVisible_=showLateJoinPrompt;
        }
        return c_.flush();
    }
    bool testFfaShowResult(int rank,int kills,int deaths){
        if(!worldReady_||!std::getenv("LITE_CPP_TEST_FFA_ROUND_END")||rank<1||kills<0||deaths<0)return false;
        Connection::Bunch b;b.chIndex=2;b.chType=Connection::kChTypeActor;b.reliable=true;
        if(std::getenv("LITE_CPP_TEST_FFA_RESULT_TRACE"))b.ffaResultTraceRank=rank;
        return c_.queueBunch(b,[&](Writer&w){Writer args(256);
            args.writeBit(0); // bool IsAbortGame: normal round completion
            args.writeBit(1);args.writeInt32(rank);
            args.writeBit(1);args.writeInt32(kills);
            args.writeBit(1);args.writeInt32(deaths);
            args.writeBit(1);args.writeFloat(0.f); // no BP economy in the experiment
            // Stock ClientShowMatchResultDeathMatchFFA; live PC NetFields 147.
            rpc(w,147,args);
        })&&c_.flush();
    }
    bool loadBodieArena() {
        constexpr const char* levels[] = {
            "/Game/Maps/PUBG_Bodie/Bodie_Building_Outside",
            "/Game/Maps/PUBG_Bodie/Bodie_FX",
            "/Game/Maps/PUBG_Bodie/Bodie_Landscape",
            "/Game/Maps/PUBG_Bodie/Bodie_LitePC_Clear_2",
            "/Game/Maps/PUBG_Bodie/Bodie_Middle_Building",
            "/Game/Maps/PUBG_Bodie/Bodie_Prop",
            "/Game/Maps/PUBG_Bodie/Bodie_Walls",
            "/Game/Maps/PUBG_Bodie/PUBG_Bodie_Guns/Bodie_Guns"
        };
        Connection::Bunch update;
        update.chIndex=2; update.chType=Connection::kChTypeActor; update.reliable=true;
        return c_.queueBunch(update,[&](Writer& writer){
            for (const auto* level : levels) {
                Writer args(1024);
                args.writeBit(1); inventory::name(args,level);
                args.writeBit(1); // load
                args.writeBit(1); // visible
                args.writeBit(0); // stream asynchronously
                args.writeBit(1); args.writeInt32(-1);
                rpc(writer,58,args); // ClientUpdateLevelStreamingStatus
            }
        }) && c_.flush();
    }
    static void writeBodieScoreArray(Writer& props, const std::array<int,2>& scores) {
        props.writeIntPacked(73); inventory::u16(props,2);
        for (unsigned index = 0; index < scores.size(); ++index) {
            props.writeIntPacked(index+1); props.writeFloat(static_cast<float>(scores[index]));
        }
        props.writeIntPacked(0);
    }
    bool publishBodieScores(const std::array<int,2>& scores) {
        if (!worldReady_ || !bodieTeam_) return false;
        Connection::Bunch update;
        update.chIndex=5; update.chType=Connection::kChTypeActor; update.reliable=true;
        return c_.queueBunch(update,[&](Writer& writer){
            Writer props(192); props.writeBit(0);
            writeBodieScoreArray(props,scores);
            props.writeIntPacked(0);
            block(writer,props);
        }) && c_.flush();
    }
    bool showBodieResult() {
        if (!worldReady_ || !bodieTeam_) return false;
        Connection::Bunch update;
        update.chIndex=2; update.chType=Connection::kChTypeActor; update.reliable=true;
        update.bodieRoundMessage=Connection::BodieRoundMessage::Results;
        return c_.queueBunch(update,[&](Writer& writer){
            Writer args(8);
            args.writeBit(0); // regular match completion
            args.writeBit(0); // optional MVP
            args.writeBit(0); // optional BP reward
            rpc(writer,148,args);
        }) && c_.flush();
    }
    bool tickWorld(unsigned seconds){
        if(!worldReady_)return false;
        Connection::Bunch b;b.chIndex=5;b.chType=Connection::kChTypeActor;
        // Keep phase and terminal countdown updates ordered and retransmittable.
        if(std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")&&((std::getenv("LITE_CPP_TEST_FFA_FAST_TRANSITION")&&seconds>=15&&seconds<=18)||(std::getenv("LITE_CPP_TEST_FFA_SCORE_DEFER")&&seconds==20)))b.reliable=true;
        return c_.queueBunch(b,[&](Writer&w){Writer props(1024);props.writeBit(0);
            props.writeIntPacked(18);props.writeFloat(1.f+seconds);
            props.writeIntPacked(20);props.writeInt32(static_cast<std::int32_t>(seconds));
            if(std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")&&std::getenv("LITE_CPP_TEST_FFA_WARMUP")){
                // The clock update is an unreliable bunch: repeat the terminal
                // state so a dropped update or skipped tick cannot leave 1 on
                // screen indefinitely.
                const bool fastTransition=std::getenv("LITE_CPP_TEST_FFA_FAST_TRANSITION")!=nullptr;
                const unsigned phaseStart=fastTransition?15:17,phaseEnd=fastTransition?15:22;
                if(seconds>=phaseStart&&seconds<=phaseEnd&&std::getenv("LITE_CPP_TEST_FFA_COUNTING_FIELD")){props.writeIntPacked(42);props.writeBit(0);}
                if(seconds>=phaseStart&&seconds<=phaseEnd&&!std::getenv("LITE_CPP_TEST_FFA_HOLD_PHASE")){props.writeIntPacked(52);inventory::name(props,"FightingState");}
                const bool delayedReset=std::getenv("LITE_CPP_TEST_FFA_DELAY_RESET")!=nullptr;
                if(fastTransition&&seconds<=30){props.writeIntPacked(61);props.writeInt32(seconds<15?15-static_cast<int>(seconds):(seconds<=15?0:-1));}
                else if(!fastTransition&&seconds<=22){props.writeIntPacked(61);props.writeInt32(seconds<15?15-static_cast<int>(seconds):(seconds>=20&&!delayedReset&&std::getenv("LITE_CPP_TEST_FFA_READY_RESET")?-1:0));}
                else if(!fastTransition&&delayedReset&&seconds<=35){props.writeIntPacked(61);props.writeInt32(-1);}
            }
            if(!std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")&&!std::getenv("LITE_CPP_MATCH_ERANGEL_BR")){props.writeIntPacked(67);props.writeInt32(seconds<1800?1800-seconds:0);}
            if(std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")&&std::getenv("LITE_CPP_TEST_FFA_SCORE_LIST")&&std::getenv("LITE_CPP_TEST_FFA_SCORE_DEFER")&&seconds==20){
                props.writeIntPacked(80);inventory::u16(props,1);props.writeIntPacked(1);props.writeInt32(0);props.writeIntPacked(0);
                props.writeIntPacked(81);inventory::u16(props,1);props.writeIntPacked(1);props.writeIntPacked(state_);props.writeIntPacked(0);
            }
            props.writeIntPacked(0);block(w,props);});
    }
    bool publishBattleRoyaleWorld(const erangel::WorldState& state) {
        if (!worldReady_) return false;
        using Phase = BattleRoyaleRound::Phase;
        const bool waiting = state.phase == Phase::Waiting;
        const bool finished = state.phase == Phase::Finished;
        auto zone = state.zone;
        if (state.hideZone) {
            // The waiting client's neutral circle covers the whole playable map.
            zone = {};
            zone.current = zone.previous = zone.next = {
                erangel::kMapWidth / 2, erangel::kMapWidth / 2, erangel::kMapWidth};
        }
        const auto writeCircle = [](Writer& writer, BattleRoyaleRound::Circle circle) {
            rawVector(writer, circle.x, circle.y, circle.radius);
        };
        using FlightRoute = std::array<float,8>;
        const auto route = waiting || state.phase == Phase::Flight
            ? std::optional{FlightRoute{state.flightStart.x,state.flightStart.y,state.flightEnd.x,state.flightEnd.y,
                                       state.canJump.x,state.canJump.y,state.forcedJump.x,state.forcedJump.y}}
            : std::nullopt;
        const bool routeChanged = battleRoyaleRoute_ != route;
        Connection::Bunch update;
        update.chIndex = 5;
        update.chType = Connection::kChTypeActor;
        update.reliable = true;
        if(!c_.queueBunch(update, [&](Writer& writer) {
            Writer props(2048);
            props.writeBit(0);
            if (state.observerElapsedSeconds) {
                // The native PC observer clock uses server world time, not only AGameState.ElapsedTime.
                props.writeIntPacked(18);props.writeFloat(static_cast<float>(*state.observerElapsedSeconds));
                props.writeIntPacked(20);
                props.writeInt32(static_cast<int>(*state.observerElapsedSeconds));
            }
            props.writeIntPacked(21);
            inventory::name(props, waiting ? "WaitingToStart" : finished ? "WaitingPostMatch" : "InProgress");
            if (routeChanged) {
                // Retiring the plane actor leaves the GameState's RepNotify path
                // intact. Clear all four points when the flight actually ends.
                for (const auto& field : {std::make_pair(22, state.flightStart), std::make_pair(23, state.flightEnd),
                                          std::make_pair(24, state.canJump), std::make_pair(25, state.forcedJump)}) {
                    props.writeIntPacked(field.first);
                    const auto point = route ? field.second : BattleRoyaleRound::Position{};
                    rawVector(props, point.x, point.y, point.z);
                }
            }
            props.writeIntPacked(27); props.writeInt32(state.alive);
            props.writeIntPacked(28); props.writeInt32(state.alive);
            props.writeIntPacked(37); props.writeBit(!finished && zone.releasing);
            props.writeIntPacked(38); props.writeBit(!finished && zone.warning);
            props.writeIntPacked(42); props.writeBit(waiting && state.countdown >= 0 && !state.silentCountdown);
            props.writeIntPacked(46); props.writeInt32(static_cast<int>(zone.wave));
            props.writeIntPacked(49); props.writeFloat(static_cast<float>(zone.releaseElapsed));
            props.writeIntPacked(50); props.writeFloat(static_cast<float>(zone.warningElapsed));
            props.writeIntPacked(52);
            inventory::name(props, waiting ? "ReadyState" : finished ? "FinishedState" :
                state.phase == Phase::Flight ? "FlyingState" : "FightingState");
            props.writeIntPacked(57); props.writeInt32(state.participants);
            props.writeIntPacked(58); props.writeInt32(state.participants);
            props.writeIntPacked(59); props.writeInt32(state.aboard);
            props.writeIntPacked(61); props.writeInt32(state.countdown);
            props.writeIntPacked(62); writeCircle(props, zone.current);
            props.writeIntPacked(63); writeCircle(props, zone.previous);
            if (zone.wave || state.hideZone) {
                props.writeIntPacked(64); props.writeFloat(static_cast<float>(zone.releaseDuration));
            }
            props.writeIntPacked(65); props.writeInt32(state.participants);
            if (zone.wave || state.hideZone) {
                props.writeIntPacked(66); props.writeFloat(static_cast<float>(zone.warningDuration));
                props.writeIntPacked(68); writeCircle(props, zone.next);
            }
            props.writeIntPacked(0);
            block(writer, props);
        }))return false;
        battleRoyaleRoute_=route;

        if (state.phase != Phase::Playing || !zone.wave || zone.complete ||
            (!zone.warning && !zone.releasing)) {
            battleRoyaleZoneNotice_.reset();
            return true;
        }

        const BattleRoyaleZoneStage stage{zone.wave, zone.releasing};
        const auto remaining = (std::max)(0., zone.releasing
            ? zone.releaseDuration - zone.releaseElapsed
            : zone.warningDuration - zone.warningElapsed);
        if (remaining <= 0.) return true;

        if (battleRoyaleZoneNotice_ != stage) {
            if (!sendBattleRoyaleZoneNotice(zone.releasing, static_cast<float>(remaining))) return false;
            battleRoyaleZoneNotice_ = stage;
        }
        return true;
    }

    bool sendBattleRoyaleZoneNotice(bool closing, float remaining) {
        Connection::Bunch gameState;
        gameState.chIndex = 5;
        gameState.chType = Connection::kChTypeActor;
        gameState.reliable = true;
        return c_.queueBunch(gameState, [&](Writer& writer) {
            Writer args(64);
            args.writeBit(true);
            args.writeIntWrapped(closing ? 2 : 1, 4); // ECircleInfo::BlueCircleRun / BlueCirclePreWarning
            args.writeBit(true);
            args.writeFloat(remaining);
            // The stock SurviveGameState inherits 16 fields and adds no fields
            // above STExtraGameStateBase's 52. BroadcastCircleInfo is local index 20.
            rpc(writer, 36, args, 68);
        });
    }

    bool exportBattleRoyaleObjects(std::size_t first) {
        Connection::Bunch exports;
        exports.chIndex = 2;
        exports.chType = Connection::kChTypeActor;
        exports.reliable = true;
        exports.hasPackageMapExports = true;
        return c_.queueBunch(exports, [&](Writer& writer) {
            writer.writeBit(0);
            writer.writeUInt32(static_cast<std::uint32_t>(refs_.size() - first));
            for (auto i = first; i < refs_.size(); ++i) {
                const auto& ref = refs_[i];
                writer.writeIntPacked(ref.guid); writer.writeUInt8(ref.flags); writer.writeIntPacked(ref.outer);
                if (ref.outer) writer.writeUInt8(0);
                writer.writeString(ref.path); if (ref.flags & 4) writer.writeUInt32(ref.checksum);
            }
        });
    }

    bool sendBattleRoyaleAircraftMessage(const char* message) {
        Connection::Bunch controller;
        controller.chIndex = 2;
        controller.chType = Connection::kChTypeActor;
        controller.reliable = true;
        return c_.queueBunch(controller, [&](Writer& writer) {
            Writer arguments(256);
            arguments.writeBit(1);
            arguments.writeString(message);
            rpc(writer, 135, arguments); // STExtraPlayerController::ClientOnMsg
        });
    }

    bool publishBattleRoyaleAircraft(BattleRoyaleRound::Position position, BattleRoyaleRound::Position speed) {
        constexpr int channel = 7;
        Connection::Bunch update;
        update.chIndex = channel;
        update.chType = Connection::kChTypeActor;
        const float xyz[]{position.x, position.y, position.z};
        const float velocity[]{speed.x, speed.y, speed.z};
        auto yaw = static_cast<float>(std::atan2(speed.y, speed.x) * (360. / erangel::kFullTurn));
        if (yaw < 0.f) yaw += 360.f;
        const float rotation[]{0.f, yaw, 0.f};
        Writer movement(256);
        if (!training::repMovement(movement, xyz, velocity, rotation, 2, 0, 0,
                                   erangel::kMapWidth + erangel::kAircraftExitMargin)) return false;
        if (battleRoyaleAircraftOpen_) {
            if (battleRoyaleAttachedToAircraft_ && !battleRoyaleCanJumpSent_ && battleRoyaleRoute_) {
                const auto& route = *battleRoyaleRoute_;
                const float traveled = (position.x - route[4]) * speed.x + (position.y - route[5]) * speed.y;
                if (traveled >= 0.f) {
                    battleRoyaleCanJumpSent_ = sendBattleRoyaleAircraftMessage("CanJump");
                    if (battleRoyaleCanJumpSent_) ogbg::log::info("battle-royale", "owning aircraft eject ready");
                }
            }
            return c_.queueBunch(update, [&](Writer& writer) {
                Writer props(320);
                props.writeBit(0);
                props.writeIntPacked(14); props.serializeBits(movement.data(), movement.numBits());
                props.writeIntPacked(0);
                block(writer, props);
            });
        }

        const auto first = refs_.size();
        const auto archetype = asset("/Game/BluePrints/Plane/BP_PlaneCharacter", "Default__BP_PlaneCharacter_C", 0);
        battleRoyaleAircraft_ = c_.allocateObject(0, "BattleRoyaleAircraft", true);
        if (!archetype || !battleRoyaleAircraft_ || !exportBattleRoyaleObjects(first)) return false;
        battleRoyaleAircraftYaw_ = yaw;
        const auto spawnYaw = static_cast<std::uint16_t>(std::lround(yaw * 65536.f / 360.f));
        update.open = true;
        update.reliable = true;
        update.hasMustBeMappedGuids = true;
        battleRoyaleAircraftOpen_ = c_.queueBunch(update, [&](Writer& writer) {
            inventory::u16(writer, 1); writer.writeIntPacked(archetype);
            writer.writeIntPacked(battleRoyaleAircraft_); writer.writeIntPacked(archetype);
            writer.writeBit(1); vector(writer, position.x, position.y, position.z);
            writer.writeBit(1); writer.writeBit(0); writer.writeBit(spawnYaw != 0);
            if (spawnYaw) writer.writeIntWrapped(spawnYaw, 65536);
            writer.writeBit(0); writer.writeBit(0); writer.writeBit(0);
            Writer props(320);
            props.writeBit(0);
            props.writeIntPacked(9); props.writeBit(1);
            props.writeIntPacked(13); props.writeIntWrapped(1, 4);
            props.writeIntPacked(14); props.serializeBits(movement.data(), movement.numBits());
            props.writeIntPacked(30); props.writeUInt8(5); // MOVE_Flying
            props.writeIntPacked(0);
            block(writer, props);
        });
        return battleRoyaleAircraftOpen_;
    }

    bool closeBattleRoyaleAircraft(bool sendPassengerMessages = true) {
        if (!battleRoyaleAircraftOpen_) return true;
        // The stock map binds the route line and aircraft icon to different
        // hide events. Deliver both before closing the actor channel.
        if (sendPassengerMessages && (!sendBattleRoyaleAircraftMessage("JumpForce") ||
            !sendBattleRoyaleAircraftMessage("OutFromLevelBoundary"))) return false;
        Connection::Bunch close;
        close.chIndex = 7;
        close.chType = Connection::kChTypeActor;
        close.reliable = true;
        close.close = true;
        if (!c_.queueBunch(close, [](Writer&) {})) return false;
        battleRoyaleAircraftOpen_ = false;
        return true;
    }

    bool publishBattleRoyaleSupplies(const erangel::SupplyDrops& supplies, double seconds) {
        const auto& flight = supplies.flight();
        if (!publishSupplyActor(0, flight ? flight->id : 0, SupplyVisual::Plane,
                               flight ? &flight->motion : nullptr)) return false;

        constexpr auto flights = erangel::kMaximumSupplyFlights;
        for (const auto& crate : supplies.crates()) {
            if (!publishSupplyActor(crate.id, crate.id, SupplyVisual::FallingCrate,
                                    crate.landed ? nullptr : &crate.motion)) return false;
            if (!crate.landed) continue;

            // The stock landing notification enables gravity. Replace the
            // falling actor with a box whose movement component is inactive.
            if (!publishSupplyActor(flights + crate.id, crate.id, SupplyVisual::GroundedCrate,
                                    &crate.motion)) return false;
            const auto* smoke = crate.phase(seconds) == erangel::SupplyCratePhase::Smoking
                ? &crate.motion : nullptr;
            if (!publishSupplyActor(2 * flights + crate.id, crate.id, SupplyVisual::Smoke, smoke)) return false;
        }
        return true;
    }

private:
    bool publishSupplyActor(unsigned slot, unsigned serial, SupplyVisual visual,
                            const erangel::SupplyDrops::Motion* motion) {
        auto& open = supplyActors_[slot];
        Connection::Bunch bunch;
        bunch.chIndex = erangel::kSupplyPlaneChannel + static_cast<int>(slot);
        bunch.chType = Connection::kChTypeActor;
        if (!motion) {
            if (!open) return true;
            bunch.reliable = bunch.close = true;
            if (!c_.queueBunch(bunch, [](Writer&) {})) return false;
            open = false;
            return true;
        }
        const bool fallingCrate = visual == SupplyVisual::FallingCrate;
        const bool plane = visual == SupplyVisual::Plane;
        if (open && !fallingCrate) return true;

        const auto& position = motion->position;
        const auto& speed = motion->velocity;
        const float yaw = plane ? static_cast<float>(std::atan2(speed.y, speed.x) * (360. / erangel::kFullTurn)) : 0.f;
        const float xyz[]{position.x, position.y, position.z};
        const float velocity[]{speed.x, speed.y, speed.z};
        const float rotation[]{0.f, yaw, 0.f};
        Writer movement(256);
        if (!training::repMovement(movement, xyz, velocity, rotation, 0, 0, 0,
                                   erangel::kMapWidth + erangel::kAircraftExitMargin)) return false;

        std::uint32_t archetype = 0, id = 0, movementComponent = 0;
        if (!open) {
            struct VisualAsset {
                const char* package;
                const char* archetype;
                const char* objectPrefix;
            };
            constexpr VisualAsset assets[] = {
                {"/Game/BluePrints/Airborne/BP_AirDropPlane", "Default__BP_AirDropPlane_C", "ErangelSupplyPlane_"},
                {"/Game/BluePrints/Airborne/BP_AirDropBox", "Default__BP_AirDropBox_C", "ErangelFallingCrate_"},
                {"/Game/BluePrints/Airborne/BP_AirDropBox", "Default__BP_AirDropBox_C", "ErangelGroundedCrate_"},
                {"/Game/BluePrints/Airborne/P_Carepackage_Smoke_R", "Default__P_Carepackage_Smoke_R_C", "ErangelSupplySmoke_"}
            };
            const auto& source = assets[static_cast<unsigned>(visual)];
            const auto first = refs_.size();
            archetype = asset(source.package, source.archetype, 0);
            id = c_.allocateObject(0, std::string(source.objectPrefix) + std::to_string(serial), true);
            if (!archetype || !id) return false;
            if (visual == SupplyVisual::GroundedCrate) {
                movementComponent = component(id, "CarepackageMovement", 0);
                if (!movementComponent) return false;
            }
            if (!exportBattleRoyaleObjects(first)) return false;
            bunch.reliable = bunch.open = bunch.hasMustBeMappedGuids = true;
        }

        const auto spawnYaw = compressedAngle(yaw);
        if (!c_.queueBunch(bunch, [&](Writer& writer) {
            if (bunch.open) {
                inventory::u16(writer, 1);
                writer.writeIntPacked(archetype);
                writer.writeIntPacked(id); writer.writeIntPacked(archetype);
                writer.writeBit(1); vector(writer, position.x, position.y, position.z);
                writer.writeBit(1); writer.writeBit(0); writer.writeBit(spawnYaw != 0);
                if (spawnYaw) writer.writeIntWrapped(spawnYaw, 65536);
                writer.writeBit(0); writer.writeBit(0); writer.writeBit(0);
            }
            Writer props(448);
            props.writeBit(0);
            if (bunch.open) {
                props.writeIntPacked(9); props.writeBit(1); // Replicate initial transform
                props.writeIntPacked(13); props.writeIntWrapped(1, 4); // Simulated proxy
            }
            props.writeIntPacked(14); props.serializeBits(movement.data(), movement.numBits());
            if (bunch.open && plane) erangel::writeSupplyFlight(props, speed);
            if (bunch.open && fallingCrate) erangel::writeSupplyDescent(props, std::abs(speed.z));
            if (movementComponent) {
                props.writeIntPacked(24); props.writeBit(0); // Parachute hidden on grounded presentation
            }
            props.writeIntPacked(0);
            block(writer, props);
            if (movementComponent) {
                Writer inactive(32);
                inactive.writeBit(0);
                inactive.writeIntPacked(1); inactive.writeBit(0); // ActorComponent.bIsActive
                inactive.writeIntPacked(0);
                block(writer, inactive, true, false, movementComponent);
            }
        })) return false;
        open = true;
        return true;
    }

public:
    bool replaceBattleRoyaleOwningPawn(BattleRoyaleRound::Position position, bool grounded,
                                     std::optional<PreservedVitals> vitals = std::nullopt) {
        Connection::Bunch update;
        update.chIndex = pawnChannel_;
        update.chType = Connection::kChTypeActor;
        update.reliable = true;
        update.close = true;
        if (!c_.queueBunch(update, [](Writer&) {}) || !c_.flush()) return false;
        update.close = false;

        const auto first = refs_.size();
        pawn_ = c_.allocateObject(0, grounded ? "BattleRoyaleGroundPawn" : "BattleRoyaleExitPawn", true);
        if (!pawn_) return false;
        move_ = component(pawn_, "CharMoveComp", 1734155007u);
        attributes_ = component(pawn_, "AttrModifyComponent", 3217898126u);
        avatar_ = component(pawn_, "CharacterAvatarComp_BP", 143274534u);
        weaponManager_ = component(pawn_, "CharacterWeaponManager", 2628650232u);
        skill_ = component(pawn_, "UAESkillManager", 146659184u);
        breathe_ = component(pawn_, "TslBreatheComp", 2765252928u);
        if (!move_ || !attributes_ || !avatar_ || !weaponManager_ || !skill_ || !breathe_ ||
            !exportBattleRoyaleObjects(first)) return false;

        pawnChannel_ = grounded ? 9 : 8;
        battleRoyaleSkydive_ = 0;
        battleRoyaleDescentControllerPhase_.reset();
        battleRoyaleDescentControllerBarrier_.clear();
        battleRoyaleSkydiveClass_ = 0;
        const ffa::Spawn start{position.x, position.y, position.z};
        if (!c_.adoptBattleRoyalePawn(pawn_, move_, avatar_, pawnChannel_) || !spawnPawn(&start, vitals)) return false;

        update.chIndex = 2;
        update.hasMustBeMappedGuids = true;
        if (!c_.queueBunch(update, [&](Writer& writer) {
            inventory::u16(writer, 1);
            writer.writeIntPacked(pawn_);
            Writer props(256);
            props.writeBit(0);
            props.writeIntPacked(16); props.writeIntPacked(pawn_);
            props.writeIntPacked(55); inventory::name(props, grounded ? "FightingState" : "ActiveState");
            props.writeIntPacked(60); props.writeIntPacked(pawn_);
            props.writeIntPacked(61); props.writeIntPacked(0);
            props.writeIntPacked(0);
            block(writer, props);
            Writer restarted(64);
            restarted.writeBit(1); restarted.writeIntPacked(pawn_);
            rpc(writer, 39, restarted); // ClientRestart
            Writer view(80);
            view.writeBit(1); view.writeIntPacked(pawn_); view.writeBit(0);
            rpc(writer, 49, view);
        })) return false;
        update.hasMustBeMappedGuids = false;
        update.chIndex = 4;
        if (!c_.queueBunch(update, [&](Writer& writer) {
            Writer props(64);
            props.writeBit(0);
            props.writeIntPacked(55); props.writeBit(0);
            props.writeIntPacked(0);
            block(writer, props);
        })) return false;
        return true;
    }

    bool restoreBattleRoyaleGroundAppearance(const Connection::FfaEquipmentSnapshot& equipment) {
        if (equipment.empty()) return true;
        std::vector<training::AvatarSlot> visible;
        for (const auto& [slot,item] : equipment)
            visible.push_back({slot,item.first,item.second,appearance_.female ? 1 : 0,0,5});
        Connection::Bunch pawn;
        pawn.chIndex = pawnChannel_;
        pawn.chType = Connection::kChTypeActor;
        pawn.reliable = true;
        return c_.queueBunch(pawn,[&](Writer& writer) {
            Writer data(1024);
            data.writeBit(0);
            data.writeIntPacked(15);
            training::avatarArray(data,visible);
            data.writeIntPacked(0);
            block(writer,data,true,false,avatar_);
        });
    }

    bool publishBattleRoyaleGroundPawn(const ffa::RemoteMotion& motion, float health) {
        const auto equipment = c_.testFfaEquipmentSnapshot();
        const PreservedVitals vitals{health, c_.battleRoyaleBoostSnapshot()};
        const BattleRoyaleRound::Position position{motion.location[0], motion.location[1], motion.location[2]};
        if (!replaceBattleRoyaleOwningPawn(position, true, vitals)) return false;
        constexpr float degrees = 360.f / 65536.f;
        float pitch = static_cast<float>(motion.view & 0xffff) * degrees;
        if (pitch > 180.f) pitch -= 360.f;
        const auto yaw = static_cast<float>(motion.view >> 16) * degrees;
        return c_.testTrainingLook(pitch,yaw) && restoreBattleRoyaleGroundAppearance(equipment) &&
               c_.restoreBattleRoyalePawnWeapons() && c_.flush();
    }

    void tickBattleRoyaleDescentPresentation() {
        c_.tickBattleRoyaleNativeDescent();
        if (!battleRoyaleDescentTransition_) return;
        const bool finishedMontage = battleRoyaleWaitForLandingMontage_ && c_.battleRoyaleLandingMontageFinished();
        if (!erangel::descentPresentationReady(std::chrono::steady_clock::now(), battleRoyaleDescentTransitionAt_,
                                               battleRoyaleWaitForLandingMontage_, finishedMontage)) return;
        if (battleRoyaleWaitForLandingMontage_) {
            const auto motion = c_.testRemoteMotion();
            const auto health = c_.testFfaHealthSnapshot();
            if (!health || *health <= 0.f) {
                battleRoyaleWaitForLandingMontage_ = false;
                battleRoyaleDescentTransition_.reset();
                return;
            }
            if (!motion || (motion->mode != erangel::kWalkingMovement && motion->mode != erangel::kNavWalkingMovement &&
                            motion->mode != erangel::kSwimmingMovement)) return;
            // Keep the original pawn after a native exit. A new pawn would
            // leave its GameInstance-owned aiming widget on the viewport.
            if (motion->mode != erangel::kSwimmingMovement && !battleRoyalePreservedOwningPawn_) {
                battleRoyaleWaitForLandingMontage_ = false;
                battleRoyaleDescentTransition_.reset();
                if (!publishBattleRoyaleGroundPawn(*motion,*health)) {
                    c_.close("Erangel grounded pawn handoff failed");
                    return;
                }
                ogbg::log::info("battle-royale", "grounded owning pawn rebound after landing montage");
                return;
            }
        }
        Connection::Bunch pawn;
        pawn.chIndex=pawnChannel_;
        pawn.chType=Connection::kChTypeActor;
        pawn.reliable=true;
        const auto state=*battleRoyaleDescentTransition_;
        if(!c_.queueBunch(pawn,[&](Writer& writer){
            writeBattleRoyaleDescentState(writer,state);
            if(state==DescentState::Idle){
                Writer props(112);
                props.writeBit(0);
                props.writeIntPacked(77);props.writeBit(useFpp());
                props.writeIntPacked(98);props.writeUInt8(0);
                props.writeIntPacked(0);
                block(writer,props);
                if (std::getenv("LITE_CPP_NATIVE_AVATAR")) {
                    Writer pack(512);
                    training::equipmentAvatar(pack, training::packedParachute(!appearance_.female, false));
                    block(writer, pack, true, false, avatar_);
                }
            }
        }))return;
        if (battleRoyaleWaitForLandingMontage_) {
            Connection::Bunch controller = pawn;
            controller.chIndex = 2;
            if (!c_.queueBunch(controller, [&](Writer& writer) {
                Writer props(256);
                props.writeBit(0);
                props.writeIntPacked(55); inventory::name(props, "FightingState");
                props.writeIntPacked(0);
                block(writer, props);
            })) return;
            if (std::getenv("LITE_CPP_ERANGEL_SKYDIVE_TRACE"))
                ogbg::log::info("battle-royale", finishedMontage ? "ground locomotion after montage" :
                                "ground locomotion after montage timeout");
        }
        battleRoyaleWaitForLandingMontage_ = false;
        battleRoyaleDescentTransition_.reset();
        c_.flush();
    }

    void writeBattleRoyaleDescentState(Writer& writer, DescentState state,
                                      std::optional<BattleRoyaleRound::Position> start = std::nullopt) {
        Writer props(320);
        props.writeBit(0);
        props.writeIntPacked(1);
        props.writeBit(state != DescentState::Idle);
        if (start) {
            // RemoteSimulationStep.InputData and Position seed the native
            // descent component while local input remains free to steer.
            props.writeIntPacked(5);
            const bool diving = state == DescentState::Skydiving;
            props.writeBit(diving); // bIsFast
            props.writeIntPacked(6);
            props.writeFloat(diving ? 1.f : 0.f); // CurrentForward
            props.writeIntPacked(7);
            props.writeFloat(diving ? -75.f : 0.f); // CurrentPitch
            props.writeIntPacked(10);
            props.writeFloat(battleRoyaleAircraftYaw_); // CurrentYaw
            props.writeIntPacked(11);
            props.writeFloat(diving ? 1.f : 0.f); // InForward
            props.writeIntPacked(13);
            rawVector(props, start->x, start->y, start->z);
        }
        // RemoteSimulationStep occupies the twelve preceding commands.
        props.writeIntPacked(17);props.writeIntWrapped(static_cast<unsigned>(state),8);
        props.writeIntPacked(0);
        block(writer,props,true,false,battleRoyaleSkydive_,battleRoyaleSkydiveClass_);
    }

    bool releaseBattleRoyaleOwningPawn(BattleRoyaleRound::Position position) {
        Connection::Bunch update;
        update.chIndex = pawnChannel_;
        update.chType = Connection::kChTypeActor;
        update.reliable = true;
        if (!c_.queueBunch(update, [&](Writer& writer) {
            Writer attachment(208);
            weapon::attachment(attachment, 0, 0, "None");
            block(writer, attachment);
            Writer props(64);
            props.writeBit(0);
            props.writeIntPacked(8); props.writeBit(0);
            props.writeIntPacked(87); props.writeInt32(1 << 3); // EPawnState::Stand
            props.writeIntPacked(0);
            block(writer, props);
        })) return false;
        update.chIndex = 2;
        if (!c_.queueBunch(update, [&](Writer& writer) {
            Writer props(256);
            props.writeBit(0);
            props.writeIntPacked(55); inventory::name(props, "ActiveState");
            props.writeIntPacked(61); props.writeIntPacked(0); // CurrentAircraft
            props.writeIntPacked(0);
            block(writer, props);
            // The saved CharacterMovement move list can stop while attached to
            // the aircraft. The normal controller teleport does not need an
            // already unacknowledged movement timestamp.
            Writer teleport(160);
            teleport.writeBit(1); rawVector(teleport, position.x, position.y, position.z);
            teleport.writeBit(1); // NewRotation present
            teleport.writeBit(0); // pitch zero
            const auto yaw = static_cast<unsigned>(std::lround(battleRoyaleAircraftYaw_ * 65536.f / 360.f)) & 65535u;
            teleport.writeBit(yaw != 0);
            if (yaw != 0) teleport.writeIntWrapped(yaw, 65536);
            teleport.writeBit(0); // roll zero
            rpc(writer, 10, teleport); // Controller::ClientSetLocation
            Writer restart(64);
            restart.writeBit(1); restart.writeIntPacked(pawn_);
            rpc(writer, 39, restart); // ClientRestart on the existing owning pawn.
            Writer view(80);
            view.writeBit(1); view.writeIntPacked(pawn_); view.writeBit(0);
            rpc(writer, 49, view); // ClientSetViewTarget
        })) return false;
        // The native FlyingState deactivates the original movement
        // component until the character leaves the aircraft. Restore its
        // standard active state so the owning movement stream can resume.
        update.chIndex = pawnChannel_;
        if (!c_.queueBunch(update, [&](Writer& writer) {
            Writer movement(32);
            movement.writeBit(0);
            movement.writeIntPacked(1); movement.writeBit(1); // UActorComponent::bIsActive
            movement.writeIntPacked(0);
            block(writer, movement, true, false, move_);
        })) return false;
        update.chIndex = 4;
        return c_.queueBunch(update, [&](Writer& writer) {
            Writer props(64);
            props.writeBit(0);
            props.writeIntPacked(55); props.writeBit(0); // TslLPCPlayerState.bIsInAircraft
            props.writeIntPacked(0);
            block(writer, props);
        });
    }

    bool publishBattleRoyalePlayer(BattleRoyaleRound::PlayerPhase phase, BattleRoyaleRound::Position position,
                                  bool swimming) {
        using PlayerPhase = BattleRoyaleRound::PlayerPhase;
        if (!worldReady_ || phase == PlayerPhase::Eliminated) return false;
        const bool aboard = phase == PlayerPhase::Aboard;
        const bool falling = phase == PlayerPhase::Falling;
        const bool parachuting = phase == PlayerPhase::Parachuting;
        const bool landingOnGround = phase == PlayerPhase::Landed && !swimming;
        if (aboard && !battleRoyaleAircraftOpen_) return false;
        constexpr std::uint8_t flyMovement = 5;
        constexpr std::uint8_t packedSkydiveMovement = 17; // MOVE_Custom with custom mode 1
        using namespace std::chrono_literals;
        if (aboard && !battleRoyaleAttachedToAircraft_) {
            const auto movement = c_.testRemoteMotion();
            const bool nearAircraft = battleRoyaleBoardCorrectionAt_ && movement && movement->mode == flyMovement &&
                std::abs(movement->location[0]-position.x)<5000.f && std::abs(movement->location[1]-position.y)<5000.f &&
                std::abs(movement->location[2]-position.z)<5000.f;
            if (!nearAircraft) {
                const auto now=std::chrono::steady_clock::now();
                if ((!battleRoyaleBoardCorrectionAt_ || now>=*battleRoyaleBoardCorrectionAt_) &&
                    c_.correctBattleRoyalePosition(position,flyMovement)) battleRoyaleBoardCorrectionAt_=now+100ms;
                return false;
            }
            ogbg::log::info("battle-royale", "owning pawn acknowledged boarding z=" + std::to_string(movement->location[2]));
        }
        if (falling && battleRoyaleAttachedToAircraft_) {
            c_.beginBattleRoyaleAircraftExit(position);
            if (!releaseBattleRoyaleOwningPawn(position)) return false;
            if (!c_.correctBattleRoyalePosition(position, erangel::kFallingMovement) || !c_.flush()) return false;
            battleRoyaleAttachedToAircraft_ = false;
            battleRoyalePreservedOwningPawn_ = false;
            battleRoyaleExitCorrectionAt_ = std::chrono::steady_clock::now() + 500ms;
            ogbg::log::info("battle-royale", "owning pawn released from aircraft by native movement and view");
            return false;
        }
        if (falling && !battleRoyaleAttachedToAircraft_) {
            if (!battleRoyaleExitCorrectionAt_) {
                Connection::Bunch exit;
                exit.chIndex = 2;
                exit.chType = Connection::kChTypeActor;
                exit.reliable = true;
                if (!c_.queueBunch(exit, [&](Writer& writer) {
                    Writer props(192);
                    props.writeBit(0);
                    props.writeIntPacked(55);
                    inventory::name(props, "ActiveState");
                    props.writeIntPacked(0);
                    block(writer, props);
                })) return false;
            }
            // Let the standard owning-client movement acknowledge the exit
            // at aircraft altitude before enabling the native skydive mode.
            const auto now = std::chrono::steady_clock::now();
            using ExitStep = erangel::AircraftExitStep;
            const auto trackedStep = c_.battleRoyaleAircraftExitStep();
            const auto movement = trackedStep ? std::nullopt : c_.testRemoteMotion();
            const bool fallbackConfirmed = battleRoyaleExitCorrectionAt_ && movement &&
                erangel::AircraftExitRecovery::confirmsExit(
                    {movement->location[0], movement->location[1], movement->location[2]}, movement->mode, position);
            const auto step = trackedStep.value_or(fallbackConfirmed ? ExitStep::Confirm : ExitStep::Wait);
            if (step == ExitStep::RetryRelease || step == ExitStep::ReplacePawn) {
                // A movement correction alone needs another incoming move.
                // Retry the normal controller release even when no move arrived.
                if (step == ExitStep::RetryRelease) {
                    if (!releaseBattleRoyaleOwningPawn(position)) return false;
                    ogbg::log::info("battle-royale", "retrying aircraft release with the original owning pawn");
                } else {
                    if (!replaceBattleRoyaleOwningPawn(position, false)) return false;
                    ogbg::log::warn("battle-royale", "aircraft release failed despite continued owning movement after retry");
                }
                if (!c_.correctBattleRoyalePosition(position, erangel::kFallingMovement) || !c_.flush()) return false;
                battleRoyaleExitCorrectionAt_ = std::chrono::steady_clock::now() + 500ms;
                if (step == ExitStep::RetryRelease) c_.markBattleRoyaleAircraftExitRetried();
                return false;
            }
            if (step == ExitStep::Wait) {
                if ((!battleRoyaleExitCorrectionAt_ || now >= *battleRoyaleExitCorrectionAt_) &&
                    c_.correctBattleRoyalePosition(position, erangel::kFallingMovement)) {
                    battleRoyaleExitCorrectionAt_ = now + 500ms;
                }
                return false;
            }
            if (trackedStep) {
                if(!battleRoyalePreservedOwningPawn_)
                    ogbg::log::info("battle-royale", "original owning pawn resumed normal motion after aircraft release");
                battleRoyalePreservedOwningPawn_ = true;
            } else {
                ogbg::log::info("battle-royale", "replacement owning pawn acknowledged aircraft exit at z=" +
                    std::to_string(movement->location[2]));
            }
        }
        // A prior prerequisite/controller stage must finish before anything
        // else is queued. This also avoids filling the reliable channel while
        // a slow or lossy client is still acknowledging the handoff.
        if((falling||parachuting)&&battleRoyaleDescentControllerPhase_==phase&&
           !c_.reliableHandoffDelivered(battleRoyaleDescentControllerBarrier_))return false;
        Connection::Bunch pawn;
        pawn.chIndex = pawnChannel_;
        pawn.chType = Connection::kChTypeActor;
        pawn.reliable = true;
        if (aboard != battleRoyaleAttachedToAircraft_ && !c_.queueBunch(pawn, [&](Writer& writer) {
            Writer attachment(208);
            weapon::attachment(attachment, 0, aboard ? battleRoyaleAircraft_ : 0, "None");
            block(writer, attachment);
        })) return false;
        if ((aboard || falling) && !battleRoyaleSkydive_) {
            const auto first = refs_.size();
            const auto componentClass = asset("/Game/LitePC/Blueprints/Pawns/BP_SkydiveComponent",
                                              "BP_SkydiveComponent_C", 0);
            const auto component = c_.allocateObject(pawn_, "BattleRoyaleSkydive", true);
            if (!componentClass || !component || !exportBattleRoyaleObjects(first)) return false;
            auto open = pawn;
            open.hasMustBeMappedGuids = true;
            if (!c_.queueBunch(open, [&](Writer& writer) {
                inventory::u16(writer, 1);
                writer.writeIntPacked(componentClass);
                Writer props(48);
                props.writeBit(0);
                props.writeIntPacked(2); props.writeBit(1);
                props.writeIntPacked(0);
                block(writer, props, true, false, component, componentClass);
            })) return false;
            battleRoyaleSkydiveClass_ = componentClass;
            battleRoyaleSkydive_ = component;
        }

        // Queue the pawn reference after the component creation on the same
        // reliable channel, before the state starts the descent animation.
        if (falling && !c_.queueBunch(pawn, [&](Writer& writer) {
            Writer reference(64);
            reference.writeBit(0);
            reference.writeIntPacked(100); reference.writeIntPacked(battleRoyaleSkydive_);
            reference.writeIntPacked(0);
            block(writer, reference);
        })) return false;
        // The native controller and pawn are separate reliable channels.
        // First confirm component/class/reference delivery, then controller
        // state delivery, then activate the component. A late-loading client
        // must never enter JumpingState before it knows its SkydiveComponent.
        if(falling||parachuting) {
            if(battleRoyaleDescentControllerPhase_!=phase) {
                if(!c_.captureReliableHandoff(battleRoyaleDescentControllerBarrier_))return false;
                battleRoyaleDescentControllerPhase_=phase;
                battleRoyaleDescentControllerQueued_=false;
                return false;
            }
            if(!battleRoyaleDescentControllerQueued_) {
                Connection::Bunch controller;controller.chIndex=2;
                controller.chType=Connection::kChTypeActor;controller.reliable=true;
                if(!c_.queueBunch(controller,[&](Writer&writer){
                    Writer props(192);props.writeBit(0);props.writeIntPacked(55);
                    inventory::name(props,falling?"JumpingState":"ParachuteState");
                    props.writeIntPacked(0);block(writer,props);
                })||!c_.captureReliableHandoff(battleRoyaleDescentControllerBarrier_))return false;
                battleRoyaleDescentControllerQueued_=true;
                return false;
            }
            if(falling) {
                const auto current=c_.testRemoteMotion();
                if(current&&current->mode==erangel::kFallingMovement&&
                   erangel::withinWorld({current->location[0],current->location[1],current->location[2]}))
                    position={current->location[0],current->location[1],current->location[2]};
            }
        }else {
            battleRoyaleDescentControllerPhase_.reset();
            battleRoyaleDescentControllerBarrier_.clear();
            battleRoyaleDescentControllerQueued_=false;
        }
        // The owning client starts the native touchdown montage when it
        // contacts a surface. Leave its landing fields and camera alone here.
        if (!landingOnGround && !c_.queueBunch(pawn, [&](Writer& writer) {
            Writer props(128);
            props.writeBit(0);
            props.writeIntPacked(8); props.writeBit(aboard);
            if(!aboard){
                props.writeIntPacked(77); props.writeBit(0);
            }
            // Preserve the pose selected by the client when it enters swimming.
            if (!swimming) {
                constexpr unsigned standPose = 0;
                constexpr unsigned skydivePose = 10;
                props.writeIntPacked(85);
                props.writeIntWrapped(falling || parachuting ? skydivePose : standPose, 12);
            }
            props.writeIntPacked(87);
            props.writeInt32(aboard ? (1 << 26) : falling || parachuting ? (1 << 23) : (1 << 3));
            props.writeIntPacked(98); props.writeUInt8(aboard || swimming ? 0 : falling ? 1 : parachuting ? 2 : 3);
            props.writeIntPacked(0);
            block(writer, props);
            if(battleRoyaleSkydive_){
                writeBattleRoyaleDescentState(writer,aboard||swimming?DescentState::Idle:falling?DescentState::Skydiving:
                    // One native owning deployment; Opening and Gliding both restart effects.
                    parachuting?DescentState::Gliding:DescentState::Collapsing,
                    falling || parachuting ? std::optional{position} : std::nullopt);
            }
        })) return false;
        Connection::Bunch state = pawn;
        state.chIndex = 4;
        if (!c_.queueBunch(state, [&](Writer& writer) {
            Writer props(64);
            props.writeBit(0);
            props.writeIntPacked(55); props.writeBit(aboard); // TslLPCPlayerState.bIsInAircraft
            props.writeIntPacked(0);
            block(writer, props);
        })) return false;
        Connection::Bunch controller = pawn;
        controller.chIndex = 2;
        if (!landingOnGround && !c_.queueBunch(controller, [&](Writer& writer) {
            Writer aircraft(64);
            aircraft.writeBit(0);
            aircraft.writeIntPacked(61); aircraft.writeIntPacked(aboard ? battleRoyaleAircraft_ : 0);
            aircraft.writeIntPacked(0);
            block(writer, aircraft);
            // PlayerControllerState uses an inline name with its full string
            // length and instance number, followed by yaw when aboard.
            Writer props(256);
            props.writeBit(0);
            if(!falling&&!parachuting) {
                props.writeIntPacked(55);
                inventory::name(props,aboard?"FlyingState":"FightingState");
            }
            if (aboard) {
                props.writeIntPacked(69); props.writeFloat(battleRoyaleAircraftYaw_);
            }
            props.writeIntPacked(0);
            block(writer, props);
            if (!aboard) {
                Writer view(80);
                view.writeBit(1); view.writeIntPacked(aboard ? battleRoyaleAircraft_ : pawn_);
                view.writeBit(0);
                rpc(writer, 49, view); // ClientSetViewTarget
            }
        })) return false;
        battleRoyaleWaitForLandingMontage_ = landingOnGround;
        if(phase==PlayerPhase::Landed){
            battleRoyaleDescentTransition_=DescentState::Idle;
            const auto wait = landingOnGround ? erangel::kLandingMontageTimeout : 350ms;
            battleRoyaleDescentTransitionAt_=std::chrono::steady_clock::now()+wait;
        }else{
            battleRoyaleDescentTransition_.reset();
        }
        if (falling && !c_.testTrainingLook(-72.f, battleRoyaleAircraftYaw_)) return false;
        if (falling && !c_.correctBattleRoyalePosition(position, packedSkydiveMovement)) return false;
        if (phase == PlayerPhase::Landed) {
            if (swimming) {
                if (!c_.correctBattleRoyalePosition(erangel::swimLandingPosition(position),
                                                   erangel::kSwimmingMovement)) return false;
            } else {
                // ClientAdjustPosition without a movement base would detach a
                // local pawn that already touched down on a roof or moving base.
                c_.completeBattleRoyaleWalking(position);
            }
        }
        c_.setBattleRoyaleCanopy(parachuting);
        battleRoyaleAttachedToAircraft_ = aboard;
        battleRoyaleExitCorrectionAt_.reset();
        if (falling) {
            c_.beginBattleRoyaleNativeDescent();
            c_.finishBattleRoyaleAircraftExit();
        }
        return true;
    }
    bool publishBattleRoyaleScore(int kills, int rank, float survivalSeconds) {
        if (!worldReady_) return false;
        // A complete result uses six 32-bit properties plus their handles.
        Writer props(320);
        props.writeBit(0);
        props.writeIntPacked(29); props.writeInt32(kills);
        if (rank) {
            props.writeIntPacked(67); props.writeInt32(rank);
        }
        props.writeIntPacked(68); props.writeInt32(kills);
        if (rank) {
            props.writeIntPacked(73); props.writeFloat(survivalSeconds); // PlayTime.SurvivalTimeAccumulated
            props.writeIntPacked(74); props.writeFloat(0.f); // frozen survival clock
            props.writeIntPacked(77); props.writeInt32(rank);
        }
        props.writeIntPacked(0);
        if (props.isError()) return false;
        Connection::Bunch update;
        update.chIndex = 4;
        update.chType = Connection::kChTypeActor;
        update.reliable = true;
        if (!c_.queueBunch(update, [&](Writer& writer) { block(writer, props); })) return false;
        if (!rank) return true;
        update.chIndex = 2;
        return c_.queueBunch(update, [&](Writer& writer) {
            Writer result(8);
            rpc(writer, 146, result); // STExtraPlayerController.ClientShowMatchResult
        });
    }
    std::uint32_t pawn() const{return pawn_;}
};
}

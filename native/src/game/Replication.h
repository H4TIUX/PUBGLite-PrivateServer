#pragma once

#include <chrono>
#include <cstdint>
#include <vector>
#include <memory>
#include "game/NativeTrainingStartup.h"

#include "net/UeNetConnection.h"

namespace ogbg::game {

// Getting the client from "connecting" to standing in the level.
//
// The opt-in full native path generates login, controller, possession, pawn,
// inventory, player state and Training GameState without loading a capture.
// HandleClientPlayer opens the client connection, while GameState's begun-play
// replication starts world ticks. Both are required for a controllable character.
// The previous recorded-bootstrap path remains a compatibility baseline.
class Replication {
public:
    // The channel the engine's own host used for the player controller in the capture.
    static constexpr std::int32_t kPlayerControllerChannel = 2;

    struct ReplayBunch {
        std::int32_t channel;
        std::uint16_t flags;
        std::uint32_t bits;
        std::vector<unsigned char> payload;
    };

    struct ReplayGroup {
        std::uint32_t ms;
        std::vector<ReplayBunch> bunches;
    };

    explicit Replication(net::UeNetConnection& connection,bool lateJoinAtTables=false)
        : connection_(connection),lateJoinAtTables_(lateJoinAtTables) {}
    void setMatchId(const std::string& id) { matchId_ = id; }
    void setFfaPlayerId(unsigned playerId) { ffaPlayerId_=playerId; }
    using ObserverStart = std::function<std::array<float,3>()>;
    void setErangelObserver(ObserverStart start) { erangelObserver_ = true; observerStart_ = std::move(start); }
    bool publishObserverInventory(const std::vector<inventory::Item>& items) { return erangelObserver_ && nativeStartup_ && nativeStartup_->publishObserverInventory(items); }
    unsigned requestedObserverTarget() { return nativeStartup_ ? nativeStartup_->requestedObserverTarget() : 0; }
    bool updateObserverView(std::optional<int> kills = {}) {
        return erangelObserver_ && nativeStartup_ && nativeStartup_->updateObserverView(kills);
    }
    bool followErangelObserverTarget(unsigned id) {
        return erangelObserver_ && testFfaWorldReady() && nativeStartup_->followErangelObserverTarget(id);
    }
    void setBodieSeat(std::size_t seat, bool sidesSwapped) { bodieSeat_=seat; bodieSidesSwapped_=sidesSwapped; }

    bool hasReplay() const { return !groups_.empty() && !nativeControl_; }

    // Login dialog hooks; the selected startup mode supplies generated state or
    // the previous recorded baseline.
    void onHello();
    void onLoginMessage();
    void onJoin();
    void setLateJoinAtTables(bool late) { lateJoinAtTables_ = late; }
    void setPlayerName(const std::string& name){playerName_=name;}
    void setMatchAppearance(const std::optional<training::AvatarAppearance>& appearance) {
        matchAppearance_ = appearance;
    }

    // Advances native startup/Training time, or the compatibility actor stream.
    void tick(const ffa::RoundClock& clock);

    // NMT_ActorChannelFailure: the client could not find or spawn what one of our channels stood
    // for. The channel is marked Broken on its side; the connection survives.
    void onChannelFailure(std::int32_t chIndex);

    bool controllerChannelSent() const { return sent_; }
    void prepareFfaRound(bool sidesSwapped){
        ffaFightSpawnScheduled_=false;
        if(bodieSeat_){
            bodieSidesSwapped_=sidesSwapped;
            if(nativeStartup_)nativeStartup_->setBodieSidesSwapped(sidesSwapped);
        }
    }
    bool restartFfaDashboard(){return nativeStartup_&&nativeStartup_->restartFfaDashboard();}
    bool testFfaCombatStarted() const { return ffaFightSpawnScheduled_; }
    bool testFfaSpawnReady() const {return nativePhase_>=5&&nativeStartup_;}
    bool testFfaWorldReady() const { return nativePhase_>=4&&nativeStartup_; }
    bool publishBattleRoyaleWorld(const erangel::WorldState& state) {
        return testFfaWorldReady() && nativeStartup_->publishBattleRoyaleWorld(state);
    }
    void publishErangelObserverMap(const std::vector<erangel::ObserverMapPlayer>& players) {
        if (erangelObserver_ && testFfaSpawnReady()) nativeStartup_->publishErangelObserverMap(players);
    }
    bool publishBattleRoyaleAircraft(BattleRoyaleRound::Position position, BattleRoyaleRound::Position speed) {
        return testFfaWorldReady() && nativeStartup_->publishBattleRoyaleAircraft(position, speed);
    }
    bool closeBattleRoyaleAircraft() {
        return nativeStartup_ && nativeStartup_->closeBattleRoyaleAircraft(!erangelObserver_);
    }
    bool publishBattleRoyaleSupplies(const erangel::SupplyDrops& supplies, double seconds) {
        return testFfaWorldReady() && nativeStartup_->publishBattleRoyaleSupplies(supplies, seconds);
    }
    bool publishBattleRoyalePlayer(BattleRoyaleRound::PlayerPhase phase, BattleRoyaleRound::Position position,
                                  bool swimming) {
        return testFfaSpawnReady() && nativeStartup_->publishBattleRoyalePlayer(phase, position, swimming);
    }
    bool publishBattleRoyaleScore(int kills, int rank, float survivalSeconds) {
        return testFfaWorldReady() && nativeStartup_->publishBattleRoyaleScore(kills, rank, survivalSeconds);
    }
    bool testFfaSharedClock(unsigned seconds,bool finished=false,unsigned readyPulse=0,bool waiting=false,float origin=1.f,bool allowFightSpawn=true,unsigned lateReadySeconds=0){
        if(!testFfaWorldReady()||!nativeStartup_->tickSharedFfaWorld(seconds,finished,readyPulse,waiting,origin,lateReadySeconds))return false;
        if(allowFightSpawn&&!finished&&!waiting&&testFfaSpawnReady()&&seconds>=NativeTrainingStartup::testFfaWarmupSeconds()&&!ffaFightSpawnScheduled_){
            ffaFightSpawnScheduled_=true;connection_.schedulePeriverkaFightStart();
        }
        return true;
    }
    bool testFfaShowResult(int rank,int kills,int deaths){return nativeStartup_&&nativeStartup_->testFfaShowResult(rank,kills,deaths);}
    bool testSpawnRemotePawn(const std::string& name,const float (&position)[3],unsigned remoteId=1,
                             const net::UeNetConnection::FfaEquipmentSnapshot& initialEquipment = {},bool fullModel=false,
                             const training::AvatarAppearance* appearance=nullptr,unsigned remoteTeam=0,bool namedPlayerState=false){
        return nativePhase_>=5&&nativeStartup_&&nativeStartup_->testSpawnRemotePawn(name,position,remoteId,initialEquipment,fullModel,appearance,remoteTeam,namedPlayerState);
    }
    bool testUpdateRemotePawn(const float (&position)[3],bool reliable=false,unsigned remoteId=1,std::optional<std::uint32_t> view=std::nullopt){return nativeStartup_&&nativeStartup_->testUpdateRemotePawn(position,reliable,remoteId,view);}
    bool publishRemoteBattleRoyalePlayer(BattleRoyaleRound::PlayerPhase phase,const ffa::RemoteMotion& motion,unsigned id){return nativeStartup_&&nativeStartup_->publishRemoteBattleRoyalePlayer(phase,motion,id);}
    bool testUpdateRemoteMotion(const ffa::RemoteMotion& current,unsigned remoteId=1,bool reliable=false){return nativeStartup_&&nativeStartup_->testUpdateRemoteMotion(current,remoteId,reliable);}
    bool testRemoteVault(const net::UeNetConnection::FfaVaultNotice& notice,unsigned remoteId=1){return nativeStartup_&&nativeStartup_->testRemoteVault(notice,remoteId);}
    bool testRemoteMelee(const ffa::MeleeAttack& attack,unsigned remoteId=1){return nativeStartup_&&nativeStartup_->testRemoteMelee(attack,remoteId);}
    bool syncRemoteBoost(int skill,unsigned remoteId){return nativeStartup_&&nativeStartup_->syncRemoteBoost(skill,remoteId);}
    bool testUpdateRemoteWeapons(const ffa::RemoteWeapons& current,int bagLevel,unsigned remoteId=1){return nativeStartup_&&nativeStartup_->testUpdateRemoteWeapons(current,bagLevel,remoteId);}
    bool testUpdateRemoteCombat(const ffa::RemoteCombat& current,unsigned remoteId=1){return nativeStartup_&&nativeStartup_->testUpdateRemoteCombat(current,remoteId);}
    bool publishBodieRespawnProtection(float seconds, unsigned remoteId) {
        return nativeStartup_ && nativeStartup_->publishBodieRespawnProtection(seconds, remoteId);
    }
    bool testUpdateRemoteHealth(float health,unsigned remoteId=1){return nativeStartup_&&nativeStartup_->testUpdateRemoteHealth(health,true,remoteId);}
    bool sendFfaFatalNotice(const ffa::FatalNotice& notice){return nativeStartup_&&nativeStartup_->sendFfaFatalNotice(notice);}
    bool testUpdatePlayerHealth(float health){return nativeStartup_&&nativeStartup_->testUpdatePlayerHealth(health);}
    bool testUpdateRemoteEquipment(const net::UeNetConnection::FfaEquipmentSnapshot& current,const net::UeNetConnection::FfaEquipmentSnapshot& previous,unsigned remoteId=1){return nativeStartup_&&nativeStartup_->testUpdateRemoteEquipment(current,previous,remoteId);}
    bool testRemoteFatalDamage(float damage,bool head,int damageType=0,unsigned remoteId=1,unsigned instigatorId=0){return nativeStartup_&&nativeStartup_->testRemoteFatalDamage(damage,head,damageType,remoteId,instigatorId);}
    bool testRemoteRadialDeath(float damage,const net::UeNetConnection::FfaBlast& blast,unsigned instigatorId,unsigned remoteId){return nativeStartup_&&nativeStartup_->testRemoteRadialDeath(damage,blast,instigatorId,remoteId);}
    bool testRemotePointDamage(float damage,int weaponId,const std::string& bone,std::uint32_t attackId,const ffa::ReportedImpact& impact,float healthAfter,unsigned remoteId,unsigned instigatorId){return nativeStartup_&&nativeStartup_->testRemotePointDamage(damage,weaponId,bone,attackId,impact,healthAfter,remoteId,instigatorId);}
    bool showBattleRoyalePreparationImpact(int weaponId,std::uint32_t attackId,const ffa::ReportedImpact& impact,
                                          unsigned victim,unsigned shooter) {
        return nativeStartup_ && nativeStartup_->showBattleRoyalePreparationImpact(weaponId,attackId,impact,victim,shooter);
    }
    bool testCloseRemotePawn(unsigned remoteId=1){return nativeStartup_&&nativeStartup_->testCloseRemotePawn(remoteId);}
    bool testFfaRespawn(std::optional<std::size_t> arenaSpawn){if(!nativeStartup_||!nativeStartup_->testFfaRespawn(arenaSpawn))return false;nativePawn_=nativeStartup_->pawn();return true;}
    bool retryFfaRespawnPossession() {
        return nativePawn_ && NativeTrainingStartup::retryPossession(connection_,nativePawn_) && connection_.flush();
    }
    bool testFfaItemNotices(const ffa::ItemNotices& notices){return nativeStartup_&&nativeStartup_->testFfaItemNotices(notices);}
    bool testFfaKillfeed(const std::string& killer,const std::string& victim,int weapon,bool head,int kills,ffa::FatalDamageRelationship relationship = ffa::FatalDamageRelationship::NotRelated){return nativeStartup_&&nativeStartup_->testFfaKillfeed(killer,victim,weapon,head,kills,relationship);}
    bool testFfaMedals(const std::vector<ffa::PersonalMedal>& medals){return nativeStartup_&&nativeStartup_->testFfaMedals(medals);}
    bool testFfaEnvironmentNotice(const std::string& victim,int type,int item){return nativeStartup_&&nativeStartup_->testFfaEnvironmentNotice(victim,type,item);}
    bool testFfaScoreRoster(const std::vector<FfaScoreProbeRow>& rows,unsigned ownerId){return nativeStartup_&&nativeStartup_->testFfaScoreRoster(rows,ownerId);}
    bool restartDmMap(){return nativeStartup_ && nativeStartup_->restartDmMap();}
    bool showFfaRoundWinner(const FfaScoreProbeRow& winner){return nativeStartup_&&nativeStartup_->showFfaRoundWinner(winner);}
    bool publishBodieScores(const std::array<int,2>& scores) {
        return nativeStartup_ && nativeStartup_->publishBodieScores(scores);
    }
    bool showBodieResult() { return nativeStartup_ && nativeStartup_->showBodieResult(); }

private:
    bool erangelObserver_ = false;
    ObserverStart observerStart_;
    void emitGroup(const ReplayGroup& group);
    void openPlayerControllerChannel();

    net::UeNetConnection& connection_;
    bool lateJoinAtTables_=false;
    std::string matchId_, publishedMatchId_;
    unsigned ffaPlayerId_=0;
    std::optional<std::size_t> bodieSeat_;
    bool bodieSidesSwapped_=false;
    bool sent_ = false;
    bool actorPhase_ = false;
    bool nativeControl_ = false;
    bool nativeActors_ = false;
    std::string playerName_;
    std::optional<training::AvatarAppearance> matchAppearance_;
    std::uint32_t nativePawn_=0;
    unsigned nativePings_=0;
    unsigned nativePhase_=0;
    unsigned nativeWorldSeconds_=0;
    bool ffaFightSpawnScheduled_=false;
    std::chrono::steady_clock::time_point nativeWorldStart_{};
    std::unique_ptr<NativeTrainingStartup> nativeStartup_;
    std::size_t replayAt_ = 0;
    std::uint32_t actorBaseMs_ = 0;
    std::chrono::steady_clock::time_point actorStart_{};
    std::vector<ReplayGroup> groups_;
};

}  // namespace ogbg::game

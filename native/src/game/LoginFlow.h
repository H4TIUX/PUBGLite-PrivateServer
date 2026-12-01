#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "game/Replication.h"
#include "net/UeNetConnection.h"

namespace ogbg::game {

// Server half of the 4.18 login dialog: Hello -> Challenge -> Login -> Welcome -> Netspeed -> Join.
// Ported from UWorld::NotifyControlMessage (research/world_418.cpp:4202-4345),
// UWorld::SendChallengeControlMessage (:4535-4555) and UWorld::WelcomePlayer (:4108-4130), with the
// client side of the same dialog in research/pendingnetgame_418.cpp:165-336 as the mirror.
//
// The engine's own version gate (FNetworkVersion::IsNetworkCompatible, an exact CRC32 of
// "<project> <build>, NetCL: n, EngineNetVer: 2, GameNetVer: 0") is deliberately not enforced here:
// the Lite client's CRC string is not knowable from outside the engine, so a from-scratch server
// would have to reproduce it byte for byte to answer NMT_Hello with anything but "accept".
class LoginFlow {
public:
    enum class Stage {
        AwaitingHello,  // EClientLoginState::LoggingIn, ExpectedClientLoginMsgType = NMT_Hello
        AwaitingLogin,  // challenge sent, ExpectedClientLoginMsgType = NMT_Login
        Welcomed,       // NMT_Welcome sent, EClientLoginState::Welcomed
        Joined,         // NMT_Join received; actor replication is what comes next
        Rejected,
    };

    LoginFlow(net::UeNetConnection& connection, std::string levelName, std::string gameName, bool lateJoinAtTables=false, unsigned port=0);
    void setLoginCheck(std::function<bool(const std::string&)> check) {
        loginCheck_ = std::move(check);
    }
    void setErangelEntryCheck(std::function<std::string(const std::string&, const std::string&)> check) {
        erangelEntryCheck_ = std::move(check);
    }
    void setErangelObserver(Replication::ObserverStart start) { replication_.setErangelObserver(std::move(start)); }
    bool publishObserverInventory(const std::vector<inventory::Item>& items) { return replication_.publishObserverInventory(items); }
    unsigned requestedObserverTarget() { return replication_.requestedObserverTarget(); }
    bool updateObserverView(std::optional<int> kills = {}) { return replication_.updateObserverView(kills); }
    bool followErangelObserverTarget(unsigned id) { return replication_.followErangelObserverTarget(id); }
    void setFfaJoinPhase(std::function<bool()> phase) { ffaJoinPhase_ = std::move(phase); }
    void setMatchId(const std::string& id) { replication_.setMatchId(id); }
    void setFfaPlayerId(unsigned playerId) { replication_.setFfaPlayerId(playerId); }
    void setBodieSeat(std::size_t seat, bool sidesSwapped) { replication_.setBodieSeat(seat,sidesSwapped); }

    // Registered as the connection's control listener.
    void onControlMessage(net::UeNetConnection& connection, net::UeNetConnection::MessageType type,
                          net::BitReader& payload);

    Stage stage() const { return stage_; }
    const char* stageName() const;
    const training::AvatarAppearance* matchAppearance() const {
        return matchAppearance_ ? &*matchAppearance_ : nullptr;
    }
    const std::string& playerName() const { return playerName_; }
    const std::string& playerWatchAccount() const { return playerWatchAccount_; }
    const std::string& loginUrl() const { return requestUrl_; }
    std::uint32_t remoteNetworkVersion() const { return remoteNetworkVersion_; }

    // Called from the match tick so replication can pace its outgoing bunches.
    void tickReplication(const ffa::RoundClock& clock) { replication_.tick(clock); }
    void prepareFfaRound(bool sidesSwapped){replication_.prepareFfaRound(sidesSwapped);}
    bool restartFfaDashboard(){return replication_.restartFfaDashboard();}
    bool testFfaCombatStarted() const {return replication_.testFfaCombatStarted();}
    bool testFfaSpawnReady() const {return replication_.testFfaSpawnReady();}
    bool testFfaWorldReady() const {return replication_.testFfaWorldReady();}
    bool publishBattleRoyaleWorld(const erangel::WorldState& state) { return replication_.publishBattleRoyaleWorld(state); }
    void publishErangelObserverMap(const std::vector<erangel::ObserverMapPlayer>& players) {
        replication_.publishErangelObserverMap(players);
    }
    bool publishBattleRoyaleAircraft(BattleRoyaleRound::Position position, BattleRoyaleRound::Position speed) {
        return replication_.publishBattleRoyaleAircraft(position, speed);
    }
    bool closeBattleRoyaleAircraft() { return replication_.closeBattleRoyaleAircraft(); }
    bool publishBattleRoyaleSupplies(const erangel::SupplyDrops& supplies, double seconds) {
        return replication_.publishBattleRoyaleSupplies(supplies, seconds);
    }
    bool publishBattleRoyalePlayer(BattleRoyaleRound::PlayerPhase phase, BattleRoyaleRound::Position position,
                                  bool swimming) {
        return replication_.publishBattleRoyalePlayer(phase, position, swimming);
    }
    bool publishBattleRoyaleScore(int kills, int rank, float survivalSeconds = 0.f) {
        return replication_.publishBattleRoyaleScore(kills, rank, survivalSeconds);
    }
    bool testFfaSharedClock(unsigned seconds,bool finished=false,unsigned readyPulse=0,bool waiting=false,float origin=1.f,bool allowFightSpawn=true,unsigned lateReadySeconds=0){
        return replication_.testFfaSharedClock(seconds,finished,readyPulse,waiting,origin,allowFightSpawn,lateReadySeconds);
    }
    bool testFfaShowResult(int rank,int kills,int deaths){return replication_.testFfaShowResult(rank,kills,deaths);}
    bool testSpawnRemotePawn(const std::string& name,const float (&position)[3],unsigned remoteId=1,
                             const net::UeNetConnection::FfaEquipmentSnapshot& initialEquipment = {},bool fullModel=false,
                             const training::AvatarAppearance* appearance=nullptr,unsigned remoteTeam=0,bool namedPlayerState=false){
        return replication_.testSpawnRemotePawn(name,position,remoteId,initialEquipment,fullModel,appearance,remoteTeam,namedPlayerState);
    }
    bool testUpdateRemotePawn(const float (&position)[3],bool reliable=false,unsigned remoteId=1,std::optional<std::uint32_t> view=std::nullopt){return replication_.testUpdateRemotePawn(position,reliable,remoteId,view);}
    bool testUpdateRemoteMotion(const ffa::RemoteMotion& current,unsigned remoteId=1,bool reliable=false){return replication_.testUpdateRemoteMotion(current,remoteId,reliable);}
    bool publishRemoteBattleRoyalePlayer(BattleRoyaleRound::PlayerPhase phase,const ffa::RemoteMotion& motion,unsigned id){return replication_.publishRemoteBattleRoyalePlayer(phase,motion,id);}
    bool testRemoteVault(const net::UeNetConnection::FfaVaultNotice& notice,unsigned remoteId=1){return replication_.testRemoteVault(notice,remoteId);}
    bool testRemoteMelee(const ffa::MeleeAttack& attack,unsigned remoteId=1){return replication_.testRemoteMelee(attack,remoteId);}
    bool syncRemoteBoost(int skill,unsigned remoteId){return replication_.syncRemoteBoost(skill,remoteId);}
    bool testUpdateRemoteWeapons(const ffa::RemoteWeapons& current,int bagLevel,unsigned remoteId=1){return replication_.testUpdateRemoteWeapons(current,bagLevel,remoteId);}
    bool testUpdateRemoteCombat(const ffa::RemoteCombat& current,unsigned remoteId=1){return replication_.testUpdateRemoteCombat(current,remoteId);}
    bool publishBodieRespawnProtection(float seconds, unsigned remoteId) {
        return replication_.publishBodieRespawnProtection(seconds, remoteId);
    }
    bool testUpdateRemoteHealth(float health,unsigned remoteId=1){return replication_.testUpdateRemoteHealth(health,remoteId);}
    bool sendFfaFatalNotice(const ffa::FatalNotice& notice){return replication_.sendFfaFatalNotice(notice);}
    bool testUpdatePlayerHealth(float health){return replication_.testUpdatePlayerHealth(health);}
    bool testUpdateRemoteEquipment(const net::UeNetConnection::FfaEquipmentSnapshot& current,const net::UeNetConnection::FfaEquipmentSnapshot& previous,unsigned remoteId=1){return replication_.testUpdateRemoteEquipment(current,previous,remoteId);}
    bool testRemoteFatalDamage(float damage,bool head,int damageType=0,unsigned remoteId=1,unsigned instigatorId=0){return replication_.testRemoteFatalDamage(damage,head,damageType,remoteId,instigatorId);}
    bool testRemoteRadialDeath(float damage,const net::UeNetConnection::FfaBlast& blast,unsigned instigatorId,unsigned remoteId){return replication_.testRemoteRadialDeath(damage,blast,instigatorId,remoteId);}
    bool testRemotePointDamage(float damage,int weaponId,const std::string& bone,std::uint32_t attackId,const ffa::ReportedImpact& impact,float healthAfter,unsigned remoteId,unsigned instigatorId){return replication_.testRemotePointDamage(damage,weaponId,bone,attackId,impact,healthAfter,remoteId,instigatorId);}
    bool showBattleRoyalePreparationImpact(int weaponId,std::uint32_t attackId,const ffa::ReportedImpact& impact,
                                          unsigned victim,unsigned shooter) {
        return replication_.showBattleRoyalePreparationImpact(weaponId,attackId,impact,victim,shooter);
    }
    bool testCloseRemotePawn(unsigned remoteId=1){return replication_.testCloseRemotePawn(remoteId);}
    bool testFfaRespawn(std::optional<std::size_t> arenaSpawn){return replication_.testFfaRespawn(arenaSpawn);}
    bool retryFfaRespawnPossession(){return replication_.retryFfaRespawnPossession();}
    bool testFfaItemNotices(const ffa::ItemNotices& notices){return replication_.testFfaItemNotices(notices);}
    bool testFfaKillfeed(const std::string& killer,const std::string& victim,int weapon,bool head,int kills,ffa::FatalDamageRelationship relationship = ffa::FatalDamageRelationship::NotRelated){return replication_.testFfaKillfeed(killer,victim,weapon,head,kills,relationship);}
    bool testFfaMedals(const std::vector<ffa::PersonalMedal>& medals){return replication_.testFfaMedals(medals);}
    bool testFfaEnvironmentNotice(const std::string& victim,int type,int item){return replication_.testFfaEnvironmentNotice(victim,type,item);}
    bool testFfaScoreRoster(const std::vector<FfaScoreProbeRow>& rows,unsigned ownerId){return replication_.testFfaScoreRoster(rows,ownerId);}
    bool restartDmMap(){return replication_.restartDmMap();}
    bool showFfaRoundWinner(const FfaScoreProbeRow& winner){return replication_.showFfaRoundWinner(winner);}
    bool publishBodieScores(const std::array<int,2>& scores) { return replication_.publishBodieScores(scores); }
    bool showBodieResult() { return replication_.showBodieResult(); }

private:
    void sendChallenge();
    void sendWelcome();
    void sendFailure(const std::string& reason);

    static std::string urlOption(const std::string& url, const std::string& key);

    net::UeNetConnection& connection_;
    Replication replication_;
    std::string levelName_;
    std::string gameName_;
    unsigned port_;
    std::optional<training::AvatarAppearance> matchAppearance_;
    Stage stage_ = Stage::AwaitingHello;
    std::string requestUrl_;
    std::function<bool(const std::string&)> loginCheck_;
    std::function<std::string(const std::string&, const std::string&)> erangelEntryCheck_;
    std::function<bool()> ffaJoinPhase_;
    std::string playerName_;
    std::string playerWatchAccount_;
    std::string clientResponse_;
    std::string platformName_;
    std::uint32_t remoteNetworkVersion_ = 0;
    std::uint32_t challengeCounter_ = 0;
};

}  // namespace ogbg::game

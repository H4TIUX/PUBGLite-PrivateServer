#pragma once
#include <cmath>
#include "game/ErangelRemoteMotion.h"

namespace ogbg::game::erangel {
inline bool airbornePeer(BattleRoyaleRound::PlayerPhase phase) {
    using P=BattleRoyaleRound::PlayerPhase;
    return phase==P::Falling||phase==P::Parachuting;
}
inline bool visiblePeerPhase(BattleRoyaleRound::PlayerPhase phase) {
    return airbornePeer(phase)||phase==BattleRoyaleRound::PlayerPhase::Landed;
}
inline bool airborneObserverPhase(BattleRoyaleRound::PlayerPhase phase) {
    return phase==BattleRoyaleRound::PlayerPhase::Aboard||visiblePeerPhase(phase);
}
inline bool peerRelevant(bool preparation,bool observer,BattleRoyaleRound::PlayerPhase local,
                         BattleRoyaleRound::PlayerPhase other,bool existing,float distance) {
    using P=BattleRoyaleRound::PlayerPhase;
    if(!std::isfinite(distance)||distance<0.f)return false;
    if(observer)return other!=P::Eliminated&&other!=P::WaitingForReinforcement;
    const bool corpse=existing&&other==P::Eliminated;
    if(!preparation&&(!airborneObserverPhase(local)||(!visiblePeerPhase(other)&&!corpse)))return false;
    // A new jump is typically 1500m above grounded players. Keep it relevant
    // while descending; retain the established ground radius and hysteresis.
    const bool air=!preparation&&(local==P::Aboard||airbornePeer(local)||airbornePeer(other));
    const float limit=air?(existing?220000.f:200000.f):(existing?75000.f:65000.f);
    return distance<=limit;
}
inline std::optional<ffa::RemoteMotion> peerWorldMotion(std::optional<ffa::RemoteMotion> source,
        BattleRoyaleRound::PlayerPhase phase,const BattleRoyaleRound::Position& position) {
    if(!source) {
        if(!airbornePeer(phase))return {};
        source=ffa::RemoteMotion{};
        source->valid=true;
    }
    auto result=worldMotion(*source,position);
    if(airbornePeer(phase)) {
        result.mode=phase==BattleRoyaleRound::PlayerPhase::Parachuting?18:17; // MOVE_Custom: freefall1, deployed parachute2
        result.flags=0;result.sprinting=false;result.peek=0;
        result.allowGroundPrediction=false;
        result.baseGuid=0;result.deathBoxBaseId=0;
        result.baseComponent.clear();result.baseOwner.clear();result.baseLevel.clear();result.basePackage.clear();
    }
    return result;
}
}

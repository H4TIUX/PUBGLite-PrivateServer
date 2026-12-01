#pragma once
#include "game/BattleRoyaleRound.h"
#include "game/FfaRemoteMotion.h"

namespace ogbg::game::erangel {
// Publish the same accepted world position used by the round and its map.
// An owner's stale or base-relative sample must not move a remote actor to the map origin.
inline ffa::RemoteMotion worldMotion(ffa::RemoteMotion motion,const BattleRoyaleRound::Position& position) {
    const bool discontinuous=std::hypot(motion.location[0]-position.x,
        motion.location[1]-position.y,motion.location[2]-position.z)>100.f;
    motion.location[0]=position.x;motion.location[1]=position.y;motion.location[2]=position.z;
    if(discontinuous){
        std::fill(motion.velocity,motion.velocity+3,0.f);
        motion.baseGuid=0;motion.deathBoxBaseId=0;
        motion.baseComponent.clear();motion.baseOwner.clear();motion.baseLevel.clear();motion.basePackage.clear();
    }
    return motion;
}
}

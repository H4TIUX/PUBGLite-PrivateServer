#pragma once
#include <cmath>
#include <cstdint>
#include <map>
#include "game/TrainingMovementWire.h"

namespace ogbg::game::ffa {
struct DeathBoxBase {
    std::int32_t channel=0;
    std::uint32_t actor=0,component=0;
    std::uint32_t listActor=0,lootRevision=0;
    std::int32_t listChannel=0;
    bool hasLoot=false;
    float origin[3]{};
};

// A spawned movable box is not a level actor. Its component GUID and origin
// belong to this connection; its shared ID identifies the corresponding box
// on other connections. Accept only a currently registered component.
inline bool resolveDeathBoxMovement(movement::ClientMove& move,const std::map<std::uint64_t,DeathBoxBase>& boxes){
    const DeathBoxBase* base=nullptr;std::uint64_t shared=0;
    for(const auto& entry:boxes){
        const auto& candidate=entry.second;
        const bool assigned=move.baseGuid>1&&move.baseGuid==candidate.component;
        const bool partial=move.baseGuid==1&&move.baseTailGuid==candidate.actor&&
            move.basePrefix.size()==1&&(move.basePrefix[0]=="StaticMeshComponent"||move.basePrefix[0]=="Box");
        if(!entry.first||!candidate.actor||!candidate.component||(!assigned&&!partial))continue;
        if(base)return false;
        base=&candidate;shared=entry.first;
    }
    if(!base)return false;
    float world[3]{};
    for(int i=0;i<3;++i){
        world[i]=move.location[i]+base->origin[i];
        if(!std::isfinite(move.location[i])||!std::isfinite(base->origin[i])||!std::isfinite(world[i])||std::fabs(world[i])>400000.f)return false;
    }
    for(int i=0;i<3;++i)move.location[i]=world[i];
    move.deathBoxBaseId=shared;
    return true;
}
}

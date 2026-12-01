#pragma once

#include "game/TrainingMovementWire.h"
#include "game/PeriverkaMovementBaseData.h"

namespace ogbg::game::ffa {
// Movable bases use an origin-relative ServerMove location. Static bases
// (including landscape) send a world location. This is translation only:
// the client's reported offset is already aligned with the world axes.
// Resolve the complete level/actor/component identity to avoid applying an
// origin from an identically named actor in a different streamed level.
inline bool resolveSchoolMovementBase(movement::ClientMove& move){
    if(!move.baseGuid)return true;
    const MovementBaseData* matched=nullptr;
    for(const auto& base:kPeriverkaMovementBases){
        if(move.baseLevel!=base.level||move.baseOwner!=base.owner||move.baseComponent!=base.component)continue;
        if(matched)return false;
        matched=&base;
    }
    if(!matched)return false;
    float world[3]{move.location[0],move.location[1],move.location[2]};
    if(matched->relative){world[0]+=matched->x;world[1]+=matched->y;world[2]+=matched->z;}
    for(float value:world)if(!std::isfinite(value)||std::abs(value)>20000000.f)return false;
    for(int i=0;i<3;++i)move.location[i]=world[i];
    return true;
}
}

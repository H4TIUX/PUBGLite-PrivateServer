#pragma once
#include <algorithm>
#include <cmath>
#include "game/TrainingMovementWire.h"
#include "game/ErangelMapData.h"

namespace ogbg::game::erangel {
// ServerMove keeps VehicleMesh-relative coordinates while the capsule still stands on a vehicle after exit.
// Resolve only the exact vehicle reference exported to this connection.
inline bool resolveVehicleMovementBase(movement::ClientMove& move,std::uint32_t actor,const MapSpot& vehicle) {
    if(move.baseComponent!="VehicleMesh"||move.basePrefix.size()!=1||move.baseTailGuid!=actor||
       !actor||std::hypot(move.location[0],move.location[1],move.location[2])>2000.f)return false;
    constexpr double radians=3.14159265358979323846/180.;
    const double sp=std::sin(vehicle.pitch*radians),cp=std::cos(vehicle.pitch*radians),
        sy=std::sin(vehicle.yaw*radians),cy=std::cos(vehicle.yaw*radians),
        sr=std::sin(vehicle.roll*radians),cr=std::cos(vehicle.roll*radians);
    const auto x=move.location[0],y=move.location[1],z=move.location[2];
    const float world[3]={float(vehicle.location.x+cp*cy*x+(sr*sp*cy-cr*sy)*y-(cr*sp*cy+sr*sy)*z),
        float(vehicle.location.y+cp*sy*x+(sr*sp*sy+cr*cy)*y+(sr*cy-cr*sp*sy)*z),
        float(vehicle.location.z+sp*x-sr*cp*y+cr*cp*z)};
    if(!std::all_of(world,world+3,[](float v){return std::isfinite(v);}))return false;
    std::copy(world,world+3,move.location);
    // Downstream consumers receive world space, not an unresolved map-object base.
    move.baseGuid=0;move.baseTailGuid=0;move.basePrefix.clear();
    move.baseComponent.clear();move.baseOwner.clear();move.baseLevel.clear();move.basePackage.clear();
    return true;
}
}

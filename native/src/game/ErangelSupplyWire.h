#pragma once

#include "game/ErangelSupplyDrops.h"
#include "net/UeBitStream.h"

namespace ogbg::game::erangel {

// Keep the supply actors clear of the player aircraft and the two replacement pawn channels.
inline constexpr int kSupplyPlaneChannel = 32;

inline void writeSupplyFlight(net::BitWriter& props, const BattleRoyaleRound::Position& velocity) {
    const float speed = std::hypot(velocity.x, velocity.y);
    // The client skips its spawn-time offset at -1. We already open the actor
    // at the current position, including for players who connect mid-flight.
    props.writeIntPacked(16); props.writeFloat(-1.f); // FlyingParam.AirPlaneSpawnServerTime
    props.writeIntPacked(17); // FlyingParam.FlyingDirection
    props.writeFloat(velocity.x / speed); props.writeFloat(velocity.y / speed); props.writeFloat(0.f);
    props.writeIntPacked(18); props.writeFloat(speed); // FlyingParam.FlyingSpeed
}

inline void writeSupplyDescent(net::BitWriter& props, float descentSpeed) {
    props.writeIntPacked(24); props.writeBit(1); // BP_AirDropBox_C.bIsParachuteShouldOpen
    props.writeIntPacked(25); props.writeFloat(descentSpeed); // BP_AirDropBox_C.ServerDroppingSpeed
}

}

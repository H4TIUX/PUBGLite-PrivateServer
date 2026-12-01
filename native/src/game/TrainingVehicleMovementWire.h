#pragma once

#include <array>
#include "game/TrainingMovementWire.h"
#include "game/TrainingRepMovementWire.h"

namespace ogbg::game::training {

inline bool readVehicleRotationAfterLocation(net::BitReader& reader, std::array<float,3>& rotation,
                                              std::array<float,3>* linearVelocity=nullptr) {
    // VehicleSync sends optional linear velocity before ClientRotator.
    float velocity[3]{};
    const bool hasVelocity=reader.readBit();
    if (hasVelocity && !movement::packedVector(reader, 30, 100.f, velocity)) return false;
    if (linearVelocity && hasVelocity) *linearVelocity={velocity[0],velocity[1],velocity[2]};
    if (!reader.readBit()) return false;
    // ClientRotator is an Euler vector (roll, pitch, yaw) in turns.
    // FRepMovement needs the FRotator order (pitch, yaw, roll) in degrees.
    std::array<float,3> euler{};
    for (auto& angle : euler) {
        const auto normal = static_cast<int>(reader.readIntWrapped(65536)) - 32768;
        angle = static_cast<float>(normal) * (360.f / 32768.f);
    }
    if (reader.isError()) return false;
    rotation = {euler[1], euler[2], euler[0]};
    return true;
}

inline void writeVehicleRigidBodyMovement(net::BitWriter& writer, const float (&location)[3],
                                          const float (&rotation)[3], bool sleeping,
                                          const std::array<float,3>& velocity={}) {
    writer.writeBit(sleeping);
    writer.writeBit(1); // Physics state includes linear and angular velocity.
    repMovementVector(writer, location, 2);
    for (const float angle : rotation) {
        const auto packed = static_cast<std::uint8_t>(std::lround(angle * 256.f / 360.f));
        writer.writeBit(packed != 0);
        if (packed) writer.writeUInt8(packed);
    }
    const float atRest[3]{};
    const float linear[3]{velocity[0],velocity[1],velocity[2]};
    repMovementVector(writer, linear, 0);
    repMovementVector(writer, atRest, 0);
}

} // namespace ogbg::game::training

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "game/ErangelBattleRoyale.h"
#include "net/UeBitStream.h"

namespace ogbg::game::erangel {

struct CanopyStep {
    BattleRoyaleRound::Position position;
    std::array<float, 3> rotation{};
    std::array<float, 3> velocity{};
    float currentForward = 0;
    float currentPitch = 0;
    float currentRight = 0;
    float currentRoll = 0;
    float currentYaw = 0;
    float forward = 0;
    float right = 0;
    std::uint16_t number = 0;
    bool fast = false;
};

inline bool readCanopyStep(net::BitReader& reader, CanopyStep& step) {
    if (!reader.readBit()) return false;
    step.fast = reader.readBit() != 0;
    step.currentForward = reader.readFloat();
    step.currentPitch = reader.readFloat();
    step.currentRight = reader.readFloat();
    step.currentRoll = reader.readFloat();
    step.currentYaw = reader.readFloat();
    step.forward = reader.readFloat();
    step.right = reader.readFloat();
    step.position = {reader.readFloat(), reader.readFloat(), reader.readFloat()};
    for (float& angle : step.rotation) {
        angle = reader.readBit() ? reader.readIntWrapped(65536) * (360.f / 65536.f) : 0.f;
    }
    step.number = static_cast<std::uint16_t>(reader.readIntWrapped(65536));
    for (float& speed : step.velocity) speed = reader.readFloat();
    const auto isSpeed = [](float speed) { return std::isfinite(speed) && std::abs(speed) <= 10000.f; };
    const auto isAngle = [](float angle) { return std::isfinite(angle) && std::abs(angle) <= 360.f; };
    return !reader.isError() && reader.bitsLeft() == 0 && withinWorld(step.position) &&
        std::all_of(step.velocity.begin(), step.velocity.end(), isSpeed) &&
        std::isfinite(step.currentForward) && std::isfinite(step.currentRight) &&
        isAngle(step.currentPitch) && isAngle(step.currentRoll) && isAngle(step.currentYaw);
}

inline void writeCanopyStep(net::BitWriter& writer, const CanopyStep& step) {
    writer.writeBit(1);
    writer.writeBit(step.fast);
    writer.writeFloat(step.currentForward);
    writer.writeFloat(step.currentPitch);
    writer.writeFloat(step.currentRight);
    writer.writeFloat(step.currentRoll);
    writer.writeFloat(step.currentYaw);
    writer.writeFloat(step.forward);
    writer.writeFloat(step.right);
    writer.writeFloat(step.position.x);
    writer.writeFloat(step.position.y);
    writer.writeFloat(step.position.z);
    for (const float angle : step.rotation) {
        const auto packed = static_cast<unsigned>(std::lround(angle * (65536.f / 360.f))) & 65535u;
        writer.writeBit(packed != 0);
        if (packed) writer.writeIntWrapped(packed, 65536);
    }
    writer.writeIntWrapped(step.number, 65536);
    for (float speed : step.velocity) writer.writeFloat(speed);
}

inline void setCanopyInput(CanopyStep& step, float forward, float right) {
    // The client animates from CurrentForward, CurrentRight and its current
    // angles. A server acknowledgement changes the targets only, allowing
    // the native simulation to interpolate lean and speed to the new input.
    step.forward = forward;
    step.right = right;
}

} // namespace ogbg::game::erangel

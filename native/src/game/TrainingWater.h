#pragma once

#include <cmath>
#include <cstdint>

namespace ogbg::game::training {
// The Training level's water height and breath boundary were measured from
// its original server. This is specific to Training, not a general water model.
inline constexpr float kWaterSurfaceZ = -658.44922f;
inline constexpr float kBreathDepth = 70.f;

inline bool isUnderwater(std::uint8_t movementMode, float z, float waterSurfaceZ = kWaterSurfaceZ) {
    return movementMode == 4 && std::isfinite(z) && std::isfinite(waterSurfaceZ) && z < waterSurfaceZ - kBreathDepth;
}
}

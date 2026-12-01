#pragma once

#include "game/ErangelBattleRoyale.h"

namespace ogbg::game::movement {

struct TerrainRecovery {
    training::collision::Vec3 position;
    std::uint8_t mode;
};

template<class WalkableSurface>
std::optional<TerrainRecovery> recoverBelowTerrain(training::collision::Vec3 position, float halfHeight,
        std::optional<float> terrain, std::optional<float> waterline, WalkableSurface walkable) {
    const auto foot = position.z - halfHeight;
    // Allow for the stock capsule on steep slopes and quantized terrain samples.
    constexpr float tolerance = 60.f;
    if (!terrain || !std::isfinite(*terrain) || foot >= *terrain - tolerance) return {};
    // Preserve a supported basement or excavated floor beneath the landscape.
    if (walkable(foot - 90.f, (std::min)(foot + 110.f, *terrain - 40.f))) return {};

    const float floor = (std::max)(*terrain, walkable(*terrain - 10.f, *terrain + 120.f).value_or(*terrain));
    if (waterline && floor < *waterline - 90.f) {
        position.z = (std::max)(floor + halfHeight + 2.f, *waterline + erangel::kSurfaceSwimCapsuleZ);
        return TerrainRecovery{position, erangel::kSwimmingMovement};
    }
    position.z = floor + halfHeight + 2.f;
    return TerrainRecovery{position, erangel::kWalkingMovement};
}

}

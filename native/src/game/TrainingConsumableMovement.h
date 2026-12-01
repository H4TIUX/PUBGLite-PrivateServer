#pragma once
#include <cmath>

namespace ogbg::game::training {

inline bool cancelsConsumableWithMovement(bool battleRoyale, unsigned mode, bool sprinting,
        float dx, float dy, float dz, float speed) {
    if (dx*dx + dy*dy + dz*dz <= 2500.f) return false;
    if (!battleRoyale) return true;
    constexpr float maximumHealingWalkSpeed = 240.f;
    return sprinting || (mode != 1 && mode != 2) ||
        !std::isfinite(speed) || speed > maximumHealingWalkSpeed || std::abs(dz) > 125.f;
}

}

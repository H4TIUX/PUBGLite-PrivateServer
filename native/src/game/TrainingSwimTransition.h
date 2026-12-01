#pragma once

#include <cmath>
#include <optional>

namespace ogbg::game::training {
// These decisions apply only to the measured Training landscape and its water
// surface. A missing height sample never forces a movement correction.
struct SwimGroundSample {
    float x=0.f, y=0.f, z=0.f, accelerationX=0.f, accelerationY=0.f;
    std::optional<double> floor, ahead, stepAhead;
    bool stepBlocked = false;
    bool aheadBlocked = false;
};

struct SwimExitTarget {
    float x = 0.f, y = 0.f, z = 0.f;
};

inline bool shouldEnterTrainingWater(const SwimGroundSample& s, double waterZ) {
    if(!s.floor || !std::isfinite(*s.floor) || !std::isfinite(s.z))return false;
    const double aboveFloor=s.z-*s.floor;
    return waterZ-*s.floor>150.0 && s.z<=waterZ-62.0 && aboveFloor>=-10.0 && aboveFloor<=150.0;
}

inline bool shouldExitTrainingWater(const SwimGroundSample& s, double waterZ) {
    if(!s.floor || !s.ahead || !std::isfinite(*s.floor) || !std::isfinite(*s.ahead) || !std::isfinite(s.z) ||
       !std::isfinite(s.accelerationX) || !std::isfinite(s.accelerationY))return false;
    const double magnitude=std::hypot(s.accelerationX,s.accelerationY);
    const double depth=waterZ-*s.floor,aboveFloor=s.z-*s.floor;
    const double heightChange=(*s.floor+90.0)-s.z;
    return magnitude>1.0 && *s.ahead>*s.floor+2.0 && depth>=0.0 && depth<=150.0 &&
        aboveFloor>=0.0 && aboveFloor<=100.0 && std::abs(heightChange)<=100.0;
}

inline std::optional<SwimExitTarget> erangelWaterExitTarget(const SwimGroundSample& s, double waterZ) {
    if (!s.floor || !std::isfinite(*s.floor) || !std::isfinite(s.z) ||
        !std::isfinite(s.accelerationX) || !std::isfinite(s.accelerationY) || !std::isfinite(waterZ)) {
        return std::nullopt;
    }
    const double depth = waterZ - *s.floor;
    const double magnitude = std::hypot(s.accelerationX, s.accelerationY);
    const float standingZ = static_cast<float>(*s.floor + 90.0);

    // Dry shore or ankle-deep water: swimming cannot continue here even if the
    // player stopped pressing movement or slid slightly above sea level.
    if (depth <= 60.0 && *s.floor - s.z <= 185.0) {
        return SwimExitTarget{s.x, s.y, standingZ};
    }

    // Knee-deep shallows: stand up cleanly even if the player released movement
    // keys after bumping into the sandy beach slope (unless diving deep).
    if (depth <= 95.0 && s.z >= waterZ - 120.0 && *s.floor - s.z <= 185.0) {
        return SwimExitTarget{s.x, s.y, standingZ};
    }

    // Waist-deep shallows: allow standing on flat beaches and diagonal
    // shore approaches unless the player is diving deep or heading straight back
    // into deep water.
    if (depth <= 115.0 && magnitude > 1.0 && s.z >= waterZ - 120.0 &&
        (!s.ahead || !std::isfinite(*s.ahead) || *s.ahead >= waterZ - 155.0)) {
        return SwimExitTarget{s.x, s.y, standingZ};
    }

    // Chest-deep sloping shore: maintain a 10 cm hysteresis band below the
    // 150 cm swim-entry depth so standing never immediately re-triggers swimming.
    if (depth <= 140.0 && magnitude > 1.0 && s.z >= waterZ - 115.0 &&
        s.ahead && std::isfinite(*s.ahead) && *s.ahead > *s.floor + 2.0) {
        return SwimExitTarget{s.x, s.y, standingZ};
    }

    // Steeper riverbanks, concrete canal edges, piers, and rocky coasts: the
    // swimming capsule stops ~40-90 cm off the slope while the seabed directly
    // underneath is still deeper than 140 cm. Step forward onto an unobstructed
    // walkable bank within reach.
    if (depth > 140.0 && depth <= 340.0 && magnitude > 1.0 && s.z >= waterZ - 100.0) {
        const double dirX = s.accelerationX / magnitude;
        const double dirY = s.accelerationY / magnitude;
        const auto canStepOnto = [&](const std::optional<double>& candidate, bool blocked) {
            return !blocked && candidate && std::isfinite(*candidate) &&
                   waterZ - *candidate <= 135.0 && *candidate <= waterZ + 65.0 &&
                   *candidate - s.z <= 190.0;
        };
        if (canStepOnto(s.stepAhead, s.stepBlocked)) {
            return SwimExitTarget{
                static_cast<float>(s.x + dirX * 60.0),
                static_cast<float>(s.y + dirY * 60.0),
                static_cast<float>(*s.stepAhead + 90.0),
            };
        }
        if (canStepOnto(s.ahead, s.aheadBlocked)) {
            return SwimExitTarget{
                static_cast<float>(s.x + dirX * 100.0),
                static_cast<float>(s.y + dirY * 100.0),
                static_cast<float>(*s.ahead + 90.0),
            };
        }
    }

    return std::nullopt;
}
}

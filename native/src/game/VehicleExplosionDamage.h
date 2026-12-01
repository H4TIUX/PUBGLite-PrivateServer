#pragma once
#include <algorithm>
#include <cmath>

namespace ogbg::game::erangel {

struct VehicleExplosionProfile {
    float baseDamage, minimumDamage, innerRadius, outerRadius, falloff;
    float localX, localY, localZ;
};

// Read from the original supported client's VehicleDamage components, including
// inherited native defaults (native-defaults-parsed.json, 2026-11-29). All five
// supported BR archetypes have the same radial damage curve. PG117 places its
// blast at the actor origin; the four land vehicles use (-40,0,40) cm.
inline constexpr VehicleExplosionProfile kLandVehicleExplosion{
    300.f, 20.f, 100.f, 450.f, 1.f, -40.f, 0.f, 40.f};
inline constexpr VehicleExplosionProfile kBoatVehicleExplosion{
    300.f, 20.f, 100.f, 450.f, 1.f, 0.f, 0.f, 0.f};

inline float vehicleExplosionDamageAtDistance(const VehicleExplosionProfile& p, float distance) {
    if (!std::isfinite(distance) || distance < 0.f ||
        !std::isfinite(p.baseDamage) || !std::isfinite(p.minimumDamage) ||
        !std::isfinite(p.innerRadius) || !std::isfinite(p.outerRadius) ||
        !std::isfinite(p.falloff) || p.baseDamage < p.minimumDamage ||
        p.minimumDamage < 0.f || p.innerRadius < 0.f ||
        p.outerRadius <= p.innerRadius || p.falloff < 0.f || distance > p.outerRadius) return 0.f;
    if (distance <= p.innerRadius) return p.baseDamage;
    const float remaining = 1.f - (distance - p.innerRadius) / (p.outerRadius - p.innerRadius);
    return p.minimumDamage + (p.baseDamage - p.minimumDamage) * std::pow(remaining, p.falloff);
}

// Exact point-to-upright-capsule distance, where center is the capsule center.
// This is separate from line-of-sight: authoritative callers must also perform
// the original scene obstruction check before applying any radial damage.
inline float pointToVehicleBlastCapsule(float dx, float dy, float dz,
                                       float radius, float halfHeight) {
    if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dz) ||
        !std::isfinite(radius) || !std::isfinite(halfHeight) || radius < 0.f || halfHeight < radius)
        return INFINITY;
    const float outsideSegment = (std::max)(0.f, std::abs(dz) - (halfHeight - radius));
    return (std::max)(0.f, std::hypot(dx, dy, outsideSegment) - radius);
}

}  // namespace ogbg::game::erangel

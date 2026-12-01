#pragma once

#include "game/BulletImpactWire.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace ogbg::game::impact {

// The stock client does not report its non-blocking sea-surface impacts to the
// server. Reconstruct only nearby cosmetic surface cues from an admitted shot
// and its authoritative view, then require known map terrain and clear native
// structure geometry. This path never supplies damage or hit evidence.
template<class Ground, class Blocked>
std::optional<Event> waterSurface(std::uint32_t attack, const float (&position)[3],
                                 std::uint32_t view, float waterline,
                                 const char* package, const char* level,
                                 const char* actor, Ground ground, Blocked blocked) {
    constexpr double radians = 6.28318530717958647692 / 65536.0;
    const double pitch = (view & 65535u) * radians, yaw = (view >> 16) * radians;
    const double direction[3]{std::cos(pitch)*std::cos(yaw),
                              std::cos(pitch)*std::sin(yaw),std::sin(pitch)};
    if (!package || !level || !actor || !std::isfinite(waterline) || direction[2] >= -.01)
        return {};
    for (float v : position) if (!std::isfinite(v)) return {};

    // Native standing weapon muzzle is ahead of the pawn center and below the
    // camera. Keep this cosmetic projection short; it is not a damage trace.
    const float start[3]{position[0] + float(std::cos(yaw)*90.0 - std::sin(yaw)*12.0),
                         position[1] + float(std::sin(yaw)*90.0 + std::cos(yaw)*12.0),
                         position[2] + 30.f};
    if (start[2] <= waterline + 5.f) return {};
    const double travel = (waterline - start[2]) / direction[2];
    if (!std::isfinite(travel) || travel < 10.0 || travel > 18000.0) return {};
    Event event; event.attack = attack;
    auto& hit = event.hit;
    for (unsigned i = 0; i != 3; ++i) {
        hit.traceStart[i] = start[i];
        hit.traceEnd[i] = hit.location[i] = hit.point[i] = float(start[i] + direction[i]*travel);
        event.direction[i] = float(direction[i]);
    }
    hit.point[2] = hit.location[2] = hit.traceEnd[2] = waterline;
    if (hit.point[0] < 0.f || hit.point[0] > 800000.f ||
        hit.point[1] < 0.f || hit.point[1] > 800000.f) return {};
    const auto wetGround = ground(hit.point[0], hit.point[1]);
    if (!wetGround || !std::isfinite(*wetGround) || *wetGround >= waterline - 20.f)
        return {};
    // Sample at the native terrain spacing; reject unknown data and a ridge
    // between muzzle and water. Native structure triangles are tested separately.
    const auto steps = unsigned(std::ceil(travel / 150.0));
    for (unsigned step = 0; step < steps; ++step) {
        const double t = double(step) / steps;
        const float x = float(start[0] + (hit.point[0] - start[0])*t);
        const float y = float(start[1] + (hit.point[1] - start[1])*t);
        const float z = float(start[2] + (waterline - start[2])*t);
        const auto floor = ground(x, y);
        if (!floor || !std::isfinite(*floor) || *floor >= z - 2.f) return {};
    }
    if (blocked(hit.traceStart, hit.point)) return {};
    hit.normal[2] = 1.f;
    hit.material.path = {{"PhysicalMaterial_Water",0},
        {"/Game/Arts/PhysicalMaterial/PhysicalMaterial_Water",0}};
    hit.actor.path = {{actor,0},{"PersistentLevel",0},{level,0},{package,0}};
    hit.component.path = {{"watermesh",0},{actor,0},{"PersistentLevel",0},{level,0},{package,0}};
    event.distance = float(travel);
    return event;
}
}

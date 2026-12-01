#pragma once

#include <chrono>
#include <map>
#include <vector>
#include "game/ErangelBotTerrain.h"
#include "game/TrainingVehicleDamage.h"
#include "game/VehicleCoast.h"
#include "game/VehicleControlState.h"
#include "game/VehicleExplosionDamage.h"

namespace ogbg::game::erangel {

enum class VehicleType { Uaz, Dacia, Buggy, Motorbike, Boat };
inline constexpr bool isWatercraft(VehicleType type) { return type == VehicleType::Boat; }
inline constexpr bool isSingleTrack(VehicleType type) { return type == VehicleType::Motorbike; }
enum class SeatSockets { Indexed, Numbered, FirstWithoutIndex };

struct VehicleSpec {
    const char* package;
    const char* archetype;
    std::uint32_t checksum;
    int seats;
    SeatSockets sockets;
    float fuel;
    float health;
    int wheels;
    training::VehicleWheelLayout wheelLayout;
};

inline constexpr VehicleSpec vehicleSpec(const char* package, const char* archetype, std::uint32_t checksum,
                                         int seats, SeatSockets sockets) {
    const auto condition=training::stockVehicleCondition(archetype);
    return {package,archetype,checksum,seats,sockets,condition.fuelCapacity,condition.maxHealth,
        condition.wheelLayout==training::VehicleWheelLayout::Watercraft ? 0 : 4,condition.wheelLayout};
}

inline constexpr VehicleSpec vehicleSpec(VehicleType type) {
    switch (type) {
    case VehicleType::Uaz:
        return vehicleSpec("/Game/Arts_PlayerBluePrints/Vehicle/UAZ01/VH_UAZ01", "Default__VH_UAZ01_C",
                0x265e0934u, 4, SeatSockets::Indexed);
    case VehicleType::Dacia:
        return vehicleSpec("/Game/Arts_PlayerBluePrints/Vehicle/Dacia/VH_DAcia", "Default__VH_Dacia_C",
                0x265e0934u, 4, SeatSockets::Indexed);
    case VehicleType::Buggy:
        return vehicleSpec("/Game/Arts_PlayerBluePrints/Vehicle/VH_Buggy/BP_VH_Buggy_3", "Default__BP_VH_Buggy_3_C",
                0x265e0934u, 2, SeatSockets::Indexed);
    case VehicleType::Motorbike:
        return vehicleSpec("/Game/LitePC/Vehicle/Motorcycle/BP_Motorbike", "Default__BP_Motorbike_C",
                0x4aeeffcbu, 2, SeatSockets::FirstWithoutIndex);
    case VehicleType::Boat:
        return vehicleSpec("/Game/Arts_PlayerBluePrints/Vehicle/PG117/VH_PG117", "Default__VH_PG117_C",
                0xbd7d92a7u, 4, SeatSockets::Numbered);
    }
    return {};
}

struct WheelRig {
    std::array<BattleRoyaleRound::Position,4> centers;
    float radius;
    float suspensionDrop;
};

inline constexpr WheelRig wheelRig(VehicleType type) {
    // Wheel centers and radii measured from the four supported land vehicles.
    switch (type) {
    case VehicleType::Uaz:
        return {{{{149.935f,-83.595f,45.072f}, {149.935f,83.595f,45.072f},
                   {-128.623f,-83.595f,45.072f}, {-128.623f,83.595f,45.072f}}}, 45.f, 40.f};
    case VehicleType::Dacia:
        return {{{{136.222f,-69.775f,30.590f}, {136.222f,69.775f,30.590f},
                   {-114.531f,-69.775f,30.590f}, {-114.531f,69.775f,30.590f}}}, 30.f, 20.f};
    case VehicleType::Buggy:
        return {{{{129.044f,-97.722f,37.096f}, {129.044f,97.721f,37.096f},
                   {-105.561f,-97.858f,41.567f}, {-105.561f,97.857f,41.567f}}}, 40.f, 15.f};
    case VehicleType::Motorbike:
        return {{{{63.538f,0.f,30.701f}, {63.538f,0.f,30.701f},
                   {-83.527f,0.f,30.003f}, {-83.527f,0.f,30.003f}}}, 32.f, 14.f};
    case VehicleType::Boat: return {};
    }
    return {};
}

inline constexpr float kVehicleRadiansPerDegree = .01745329252f;

inline BattleRoyaleRound::Position parkedWheelCenter(const MapSpot& spot, BattleRoyaleRound::Position wheel) {
    const auto [x, y, z] = wheel;
    const auto pitch = spot.pitch * kVehicleRadiansPerDegree;
    const auto roll = spot.roll * kVehicleRadiansPerDegree;
    const auto yaw = spot.yaw * kVehicleRadiansPerDegree;
    const auto cp = std::cos(pitch), sp = std::sin(pitch);
    const auto cr = std::cos(roll), sr = std::sin(roll);
    const auto cy = std::cos(yaw), sy = std::sin(yaw);
    const auto side = cr*y + sr*z;
    const auto height = -sr*y + cr*z;
    const auto length = cp*x - sp*height;
    return {spot.location.x + cy*length - sy*side, spot.location.y + sy*length + cy*side,
            spot.location.z + sp*x + cp*height};
}

// Original skeleton Enter socket anchors plus the same88cm relative pawn
// offset sent by the native attachment serializer. UAZ and PG117 original
// client snapshots independently confirm this offset (seat-anchor-proof.json).
inline std::optional<BattleRoyaleRound::Position> vehicleSeatLocalPawnAnchor(VehicleType type, int seat) {
    if (seat < 0 || seat >= vehicleSpec(type).seats) return {};
    std::array<BattleRoyaleRound::Position,4> seats{};
    switch (type) {
    case VehicleType::Uaz: seats = {{{-10.754065275f,-45.000066659f,203.000002564f},{13.418979885f,44.999762754f,202.999996801f},{-84.999662636f,-50.000526899f,203.000020266f},{-85.000282524f,49.999473099f,203.000020266f}}}; break;
    case VehicleType::Dacia: seats = {{{10.104034424f,-28.224250793f,140.277450562f},{28.000000000f,36.000000000f,135.000000000f},{-69.999969482f,-37.000000000f,135.000000000f},{-50.322032928f,37.000000000f,135.000000000f}}}; break;
    case VehicleType::Buggy: seats = {{{-12.000000000f,0.000000000f,133.000000000f},{-84.000000000f,0.000000000f,194.000000000f},{},{}}}; break;
    case VehicleType::Motorbike: seats = {{{-40.336059570f,0.000000000f,182.700325012f},{-41.877647400f,0.000000000f,181.239997864f},{},{}}}; break;
    case VehicleType::Boat: seats = {{{-72.666102163f,-40.000030518f,132.485275269f},{-76.113825551f,40.000228882f,126.000000000f},{-199.000002614f,-41.000000000f,136.000000000f},{-199.000002614f,41.000000000f,136.000000000f}}}; break;
    }
    return seats[seat];
}

template<class Surface>
inline std::optional<MapSpot> fitParkedVehicle(VehicleType type, MapSpot marker, Surface surfaceAt) {
    if (type == VehicleType::Boat) return marker;
    const auto rig = wheelRig(type);
    auto spot = marker;
    std::array<float, 4> required{};
    constexpr float maximumAngle = 28.f;
    const auto quantize = [](float degrees) { return std::round(degrees * 256.f / 360.f) * (360.f / 256.f); };
    for (int iteration = 0; iteration < 3; ++iteration) {
        for (unsigned i = 0; i < required.size(); ++i) {
            const auto center = parkedWheelCenter(spot, rig.centers[i]);
            const auto surface = surfaceAt(center.x, center.y);
            if (!surface || !std::isfinite(*surface)) return {};
            required[i] = *surface + rig.radius - (center.z - spot.location.z);
        }
        if (iteration == 2) break;

        const auto rise = (required[0] + required[1] - required[2] - required[3]) * .5f;
        const auto slope = (required[0] + required[2] - required[1] - required[3]) * .5f;
        const auto wheelbase = rig.centers[0].x - rig.centers[2].x;
        const auto track = rig.centers[1].y - rig.centers[0].y;
        spot.pitch = quantize(spot.pitch + std::atan2(rise, wheelbase) / kVehicleRadiansPerDegree);
        if (track > 0.f)
            spot.roll = quantize(spot.roll + std::atan2(slope, track) / kVehicleRadiansPerDegree);
        if (std::abs(spot.pitch) > maximumAngle || std::abs(spot.roll) > maximumAngle) return {};
    }
    const auto [low, high] = std::minmax_element(required.begin(), required.end());
    if (*high - *low > rig.suspensionDrop) return {};
    spot.location.z = *high + .5f;
    return spot;
}

inline std::optional<MapSpot> parkedVehicleSpawn(VehicleType type, MapSpot marker,
                                                const MapData& map, const BotTerrain& surfaces) {
    return fitParkedVehicle(type, marker, [&](float x, float y) {
        return surfaces.placementSurface(map, {x, y, marker.location.z}, 205.f, 25.f);
    });
}

inline BattleRoyaleRound::Position vehicleSeatDoorPosition(const MapSpot& spot, int seat,
                                                            VehicleType type, bool outside = false) {
    constexpr float radiansPerDegree = .01745329252f;
    const float heading = spot.yaw * radiansPerDegree;
    const float side = (seat % 2 == 0 ? -1.f : 1.f) * (outside ? 320.f : 140.f);
    const float forward = seat < 2 ? 80.f : -110.f - 140.f * ((seat - 2) / 2);
    return {spot.location.x + std::cos(heading) * forward - std::sin(heading) * side,
            spot.location.y + std::sin(heading) * forward + std::cos(heading) * side,
            spot.location.z + (isWatercraft(type) ? 50.f : 100.f)};
}

inline int nearestFreeVehicleSeat(const MapSpot& spot, VehicleType type,
        const std::array<std::uint32_t, 4>& riders,
        BattleRoyaleRound::Position approaching) {
    int selected = -1;
    float nearest = (std::numeric_limits<float>::max)();
    for (int seat = 0; seat < vehicleSpec(type).seats; ++seat) {
        if (riders[seat]) continue;
        const auto door = vehicleSeatDoorPosition(spot, seat, type);
        const float distance = std::hypot(approaching.x - door.x, approaching.y - door.y);
        if (distance < nearest) { nearest = distance; selected = seat; }
    }
    return selected;
}

inline BattleRoyaleRound::Position vehicleExitPosition(const MapSpot& spot, int seat, VehicleType type) {
    return vehicleSeatDoorPosition(spot, seat, type, true);
}

struct VehiclePawnContact {
    unsigned id=0;
    BattleRoyaleRound::Position position;
    float radius=40.f,halfHeight=88.f;
    MapSpot vehiclePose;
    BattleRoyaleRound::Position direction;
};

struct VehicleTravel {
    BattleRoyaleRound::Position from;
    BattleRoyaleRound::Position to;
    float speed;
    unsigned driver;
    MapSpot fromPose{},toPose{};
    bool hasPoses=false;
    std::vector<VehiclePawnContact> pawnContacts;
    std::chrono::steady_clock::time_point recordedAt{};
};

struct VehicleMotionResult {
    MapSpot spot;
    BattleRoyaleRound::Position velocity;
    bool corrected=false;
    bool initialOverlap=false;
    std::vector<VehiclePawnContact> pawnContacts;
};

struct VehicleVelocitySample {
    std::chrono::steady_clock::time_point time{};
    BattleRoyaleRound::Position velocity{};
};

struct VehicleCrash {
    float vehicleDamage = 0.f;
    float riderDamage = 0.f;
    float impactSpeed = 0.f;
    unsigned driver = 0;
};

inline std::optional<VehicleCrash> computeVehicleCollisionDamage(VehicleType type, float preImpactSpeed,
                                                                 float excessDeltaV, unsigned driver) {
    if (!std::isfinite(preImpactSpeed) || !std::isfinite(excessDeltaV)) return std::nullopt;
    const bool boat = type == VehicleType::Boat;
    const float minimumPreSpeed = boat ? 1300.f : 950.f;
    const float minimumImpulse = boat ? 1150.f : 850.f;
    if (preImpactSpeed < minimumPreSpeed || excessDeltaV < minimumImpulse) return std::nullopt;

    const float severity = excessDeltaV - (boat ? 1000.f : 700.f);
    if (severity <= 0.f) return std::nullopt;

    float riderMultiplier = 1.f;
    switch (type) {
    case VehicleType::Uaz: riderMultiplier = 0.90f; break;
    case VehicleType::Dacia: riderMultiplier = 1.00f; break;
    case VehicleType::Buggy: riderMultiplier = 1.15f; break;
    case VehicleType::Motorbike: riderMultiplier = 1.35f; break;
    case VehicleType::Boat: riderMultiplier = 0.70f; break;
    }

    const float vehicleDamage = boat
        ? std::clamp(severity * 0.14f, 25.f, 500.f)
        : std::clamp(severity * 0.17f, 25.f, 650.f);
    const float riderDamage = boat
        ? std::clamp(severity * 0.020f * riderMultiplier, 5.f, 75.f)
        : std::clamp(severity * 0.029f * riderMultiplier, 5.f, 100.f);
    return VehicleCrash{vehicleDamage, riderDamage, excessDeltaV, driver};
}

inline float vehicleImpactDamage(VehicleType type, const VehicleTravel& travel,
                                 BattleRoyaleRound::Position target) {
    if (travel.speed < 650.f) return 0.f;
    const float dx = travel.to.x - travel.from.x;
    const float dy = travel.to.y - travel.from.y;
    const float distance = std::hypot(dx, dy);
    if (distance < 1.f) return 0.f;
    const float x = target.x - travel.from.x;
    const float y = target.y - travel.from.y;
    const float along = (x * dx + y * dy) / distance;
    const float across = std::abs((y * dx - x * dy) / distance);
    const bool narrow = type == VehicleType::Motorbike;
    const float halfWidth = narrow ? 79.f : 125.f;
    const float halfLength = narrow ? 146.f : 236.f;
    if (along < -halfLength || along > distance + halfLength || across > halfWidth) return 0.f;
    const float progress = std::clamp(along / distance, 0.f, 1.f);
    const float floor = travel.from.z + (travel.to.z - travel.from.z) * progress;
    if (target.z < floor - 90.f || target.z > floor + 180.f) return 0.f;
    return std::clamp((travel.speed - 600.f) * .093f, 8.f, 100.f);
}

inline int vehicleKillfeedItem(VehicleType type) {
    switch (type) {
    case VehicleType::Uaz: return 9;
    case VehicleType::Dacia: return 5;
    case VehicleType::Buggy: return 12;
    case VehicleType::Motorbike: return 1;
    case VehicleType::Boat: return 15;
    }
    return 0;
}

struct VehicleExplosionEvent {
    enum class Cause { Weapon, Impact };
    BattleRoyaleRound::Position origin;
    std::array<unsigned, 4> riders;
    unsigned instigator = 0;
    Cause cause = Cause::Weapon;
    MapSpot spot{};
};

inline BattleRoyaleRound::Position vehicleBlastVictimPosition(const VehicleExplosionEvent& event,
        VehicleType type, unsigned id, BattleRoyaleRound::Position fallback) {
    if (!id) return fallback;
    const auto rider = std::find(event.riders.begin(),event.riders.end(),id);
    if (rider == event.riders.end()) return fallback;
    const auto local = vehicleSeatLocalPawnAnchor(type,static_cast<int>(rider-event.riders.begin()));
    return local ? parkedWheelCenter(event.spot,*local) : fallback;
}

struct VehicleState {
    VehicleType type;
    MapSpot spot;
    float fuel;
    training::VehicleDamage damage;
    std::array<unsigned, 4> riders{};
    std::uint64_t revision = 0;
    std::chrono::steady_clock::time_point lastMove{};
    BattleRoyaleRound::Position velocity{};
    std::vector<VehicleTravel> travel;
    std::vector<VehicleVelocitySample> velocityHistory;
    std::vector<VehicleCrash> crashes;
    bool explosionQueued = false;
    std::optional<VehicleExplosionEvent> pendingExplosion;
    std::chrono::steady_clock::time_point lastCrash{};
    BattleRoyaleRound::Position lastCrashStartVelocity{};
    float lastCrashPreSpeed = 0.f;
    float lastCrashVehicleDamage = 0.f;
    float lastCrashRiderDamage = 0.f;
    std::map<BattleRoyaleRound::PlayerId, std::chrono::steady_clock::time_point> lastImpact;
    training::VehicleCoast coast;
    VehicleControlState controls{};
};

inline bool queueVehicleExplosion(VehicleState& vehicle, unsigned instigator,
        VehicleExplosionEvent::Cause cause = VehicleExplosionEvent::Cause::Weapon) {
    if (!std::isfinite(vehicle.damage.body) || vehicle.damage.body > 0.f || vehicle.explosionQueued) return false;
    const auto profile = vehicle.type == VehicleType::Boat ? kBoatVehicleExplosion : kLandVehicleExplosion;
    const auto origin = parkedWheelCenter(vehicle.spot, {profile.localX, profile.localY, profile.localZ});
    vehicle.pendingExplosion = VehicleExplosionEvent{origin, vehicle.riders, instigator, cause, vehicle.spot};
    vehicle.explosionQueued = true;
    vehicle.velocity = {};
    vehicle.coast = {};
    vehicle.velocityHistory.clear();
    return true;
}

inline bool vehicleEngineRunning(const VehicleState& vehicle, bool suspended = false) {
    return !suspended && vehicle.riders[0] != 0 && std::isfinite(vehicle.fuel) &&
        vehicle.fuel > 0.f && std::isfinite(vehicle.damage.body) && vehicle.damage.body > 0.f;
}

// The replicated velocity is not a physics contact. A turn, slope or suspension
// rebound can rotate it substantially while the vehicle keeps moving forward.
struct VehicleImpactMotion {
    float speed;
    float impulse;
    bool landing;
};

inline bool possibleHardVehicleLanding(BattleRoyaleRound::Position falling,
                                        BattleRoyaleRound::Position current) {
    return falling.z <= -1800.f && current.z > falling.z * .45f;
}

inline VehicleImpactMotion vehicleImpactMotion(BattleRoyaleRound::Position previous,
                                                BattleRoyaleRound::Position current,
                                                bool groundContact) {
    const float approach = std::hypot(previous.x, previous.y);
    const float departure = std::hypot(current.x, current.y);
    const float braking = (std::max)(0.f, approach - departure);
    if (!groundContact || !possibleHardVehicleLanding(previous, current))
        return {approach, braking, false};

    // Do not count the upward bounce as additional impact speed.
    const float lostDownwardSpeed = -previous.z + (std::min)(0.f, current.z);
    if (lostDownwardSpeed <= braking) return {approach, braking, false};
    return {std::hypot(approach, previous.z), lostDownwardSpeed, true};
}

inline std::optional<VehicleCrash> observeVehicleCollision(VehicleState& vehicle,
                                                           BattleRoyaleRound::Position currentVelocity,
                                                           std::chrono::steady_clock::time_point now,
                                                           unsigned driver, bool groundContact = false) {
    constexpr float kMaxWindowSeconds = 0.22f;
    constexpr float kMinSampleDt = 0.012f;
    constexpr float kMaxNormalAccel = 1850.f; // Exceeds max legitimate handbrake/drift deceleration.
    constexpr auto kCrashUpgradeWindow = std::chrono::milliseconds(180);
    constexpr auto kCrashCooldown = std::chrono::milliseconds(700);

    // Prune stale velocity samples beyond the collision impulse window.
    auto& history = vehicle.velocityHistory;
    while (!history.empty() &&
           std::chrono::duration<float>(now - history.front().time).count() > kMaxWindowSeconds) {
        history.erase(history.begin());
    }

    const bool hasPriorCrash = vehicle.lastCrash != std::chrono::steady_clock::time_point{};
    const auto sinceLastCrash = hasPriorCrash ? (now - vehicle.lastCrash) : kCrashCooldown;

    // Multi-packet impact continuation: if a fast vehicle decelerates across two consecutive
    // network updates (e.g. 110 -> 55 -> 5 km/h within 180 ms), apply only the additional
    // impact delta relative to the pre-crash velocity so total damage matches a 1-tick stop
    // without double-counting.
    if (hasPriorCrash && sinceLastCrash > std::chrono::milliseconds(0) &&
        sinceLastCrash <= kCrashUpgradeWindow && vehicle.lastCrashPreSpeed > 0.f &&
        vehicle.damage.body > 0.f) {
        const float dt = std::chrono::duration<float>(sinceLastCrash).count();
        const float currentSpeed = std::hypot(currentVelocity.x, currentVelocity.y);
        const auto motion = vehicleImpactMotion(vehicle.lastCrashStartVelocity, currentVelocity, groundContact);
        if (currentSpeed < vehicle.lastCrashPreSpeed * 0.85f || motion.landing) {
            const float totalExcess = motion.impulse - kMaxNormalAccel * dt;
            if (const auto upgraded = computeVehicleCollisionDamage(vehicle.type, vehicle.lastCrashPreSpeed, totalExcess, driver)) {
                const float extraVehicle = upgraded->vehicleDamage - vehicle.lastCrashVehicleDamage;
                const float extraRider = upgraded->riderDamage - vehicle.lastCrashRiderDamage;
                if (extraVehicle > 5.f || extraRider > 2.f) {
                    vehicle.lastCrashVehicleDamage = (std::max)(vehicle.lastCrashVehicleDamage, upgraded->vehicleDamage);
                    vehicle.lastCrashRiderDamage = (std::max)(vehicle.lastCrashRiderDamage, upgraded->riderDamage);
                    const VehicleCrash delta{(std::max)(0.f, extraVehicle), (std::max)(0.f, extraRider),
                                             upgraded->impactSpeed, driver};
                    if (vehicle.crashes.size() < 4) vehicle.crashes.push_back(delta);
                    return delta;
                }
            }
        }
        return std::nullopt;
    }

    std::optional<VehicleCrash> detected;
    const bool ready = !hasPriorCrash || sinceLastCrash >= kCrashCooldown;
    if (ready && history.size() >= 2 && vehicle.damage.body > 0.f) {
        // Require sustained pre-impact motion (at least 2 recent samples at speed) so
        // a single noisy/jittered packet never triggers false crash damage.
        float bestExcess = 0.f;
        float bestPreSpeed = 0.f;
        BattleRoyaleRound::Position bestStartVelocity{};
        for (std::size_t i = 0; i < history.size(); ++i) {
            const float dt = std::chrono::duration<float>(now - history[i].time).count();
            if (dt < kMinSampleDt || dt > kMaxWindowSeconds) continue;
            const auto& past = history[i].velocity;
            const auto motion = vehicleImpactMotion(past, currentVelocity, groundContact);
            if (motion.speed < 950.f || motion.impulse < 850.f) continue;
            // Confirm that the approach was sustained along the relevant axis.
            bool sustained = false;
            for (std::size_t j = 0; j < history.size(); ++j) {
                if (j == i) continue;
                const auto& other = history[j].velocity;
                const bool moving = motion.landing ? other.z <= past.z * .65f
                    : std::hypot(other.x, other.y) >= motion.speed * .65f;
                if (moving) { sustained = true; break; }
            }
            if (!sustained) continue;
            const float excess = motion.impulse - kMaxNormalAccel * dt;
            if (excess > bestExcess) {
                bestExcess = excess;
                bestPreSpeed = motion.speed;
                bestStartVelocity = past;
            }
        }
        if (const auto crash = computeVehicleCollisionDamage(vehicle.type, bestPreSpeed, bestExcess, driver)) {
            vehicle.lastCrash = now;
            vehicle.lastCrashStartVelocity = bestStartVelocity;
            vehicle.lastCrashPreSpeed = bestPreSpeed;
            vehicle.lastCrashVehicleDamage = crash->vehicleDamage;
            vehicle.lastCrashRiderDamage = crash->riderDamage;
            if (vehicle.crashes.size() < 4) vehicle.crashes.push_back(*crash);
            history.clear();
            detected = crash;
        }
    }

    if (!detected) {
        history.push_back({now, currentVelocity});
        if (history.size() > 8) history.erase(history.begin());
    }
    return detected;
}

template<class GroundHeight,class ObstacleCheck>
inline bool vehicleCoastPathSupported(VehicleType type,const training::VehicleCoast& coast,
                                      GroundHeight height,ObstacleCheck clearsObstacles) {
    if (!coast) return false;
    const bool boat=type==VehicleType::Boat;
    const auto start=coast.origin;
    const auto finish=coast.position(coast.duration);
    const float horizontal=std::hypot(finish[0]-start[0],finish[1]-start[1]);
    if (horizontal<1.f) return false;
    const float dx=(finish[0]-start[0])/horizontal;
    const float dy=(finish[1]-start[1])/horizontal;
    const float halfWidth=type==VehicleType::Motorbike ? 79.f : 125.f;
    const float halfLength=type==VehicleType::Motorbike ? 146.f : 236.f;
    const auto shifted=[&](const auto& p,float along,float side) {
        return BattleRoyaleRound::Position{p[0]+dx*along-dy*side,p[1]+dy*along+dx*side,p[2]};
    };

    for (const float side : {-halfWidth,0.f,halfWidth}) {
        const auto back=shifted(start,-halfLength,side);
        const auto front=shifted(finish,halfLength,side);
        if (!withinWorld(back)||!withinWorld(front)||!clearsObstacles(back,front)) return false;
        for (const float axle : {-halfLength,halfLength}) {
            const auto initial=shifted(start,axle,side);
            const auto initialHeight=height(initial.x,initial.y);
            if (!initialHeight || (boat ? *initialHeight>kClientWaterlineZ-75.f : std::abs(initial.z-*initialHeight)>125.f))
                return false;
            const float clearance=initial.z-*initialHeight;
            for (const float fraction : {.5f,1.f}) {
                const auto position=shifted(coast.position(coast.duration*fraction),axle,side);
                const auto terrain=height(position.x,position.y);
                if (!terrain || (boat ? *terrain>kClientWaterlineZ-75.f :
                    std::abs(position.z-*terrain-clearance)>55.f)) return false;
            }
        }
    }
    return true;
}

inline bool stopStaleVehicleMovement(VehicleState& vehicle,
                                     training::VehicleCoast::Clock::time_point now) {
    if (!vehicle.riders.front() || now - vehicle.lastMove < std::chrono::milliseconds(750) ||
        (vehicle.velocity.x == 0.f && vehicle.velocity.y == 0.f && vehicle.velocity.z == 0.f)) return false;
    vehicle.velocity = {};
    vehicle.velocityHistory.clear();
    vehicle.lastCrashPreSpeed = 0.f;
    ++vehicle.revision;
    return true;
}

inline bool advanceVehicleCoast(VehicleState& vehicle,training::VehicleCoast::Clock::time_point now) {
    if (!vehicle.coast) return false;
    if (vehicle.riders.front() || vehicle.damage.body<=0.f) {
        vehicle.coast={};
        if (!vehicle.riders.front()) vehicle.velocity={};
    } else {
        const float elapsed=vehicle.coast.elapsed(now);
        const auto position=vehicle.coast.position(elapsed);
        const auto velocity=vehicle.coast.speed(elapsed);
        vehicle.spot.location={position[0],position[1],position[2]};
        vehicle.velocity={velocity[0],velocity[1],velocity[2]};
        if (elapsed>=vehicle.coast.duration) vehicle.coast={};
    }
    ++vehicle.revision;
    return true;
}

}

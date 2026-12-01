#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>

#include "game/BattleRoyaleRound.h"

namespace ogbg::game::erangel {

inline constexpr float kAircraftHeight = 150000.f;
inline constexpr float kAircraftSpeed = 10500.f;
inline constexpr float kAutomaticParachuteHeight = 30000.f;
inline constexpr float kManualParachuteHeight = 120000.f;
inline constexpr int kPreparationSeconds = 60;
inline constexpr std::size_t kErangelPlayerLimit = 99;
inline constexpr float kMapWidth = 800000.f;
inline constexpr float kAircraftExitMargin = 20000.f;
inline constexpr double kFullTurn = 6.283185307179586;
inline constexpr std::uint8_t kWalkingMovement = 1;
inline constexpr std::uint8_t kNavWalkingMovement = 2;
inline constexpr std::uint8_t kFallingMovement = 3;
inline constexpr std::uint8_t kSwimmingMovement = 4;
inline constexpr float kWaterSurfaceZ = 0.f;
inline constexpr float kSurfaceSwimCapsuleZ = -55.f;
inline constexpr float kClientWaterlineZ = -230.f;
inline constexpr float kBotFightRadius = 30000.f;
inline constexpr int kLandingKitSeconds = 180;
inline constexpr unsigned kSkydiveEndLandingMontage = 12;
inline constexpr auto kLandingMontageTimeout = std::chrono::milliseconds(2200);

inline bool isUnderwater(std::uint8_t movement, float capsuleZ) {
    // The stock Erangel client's waterline is Z=-230 and its surfaced
    // swimming capsule sits at about Z=-285. Movement mode 4 covers both.
    constexpr float breathDepth = 70.f;
    return movement == kSwimmingMovement && std::isfinite(capsuleZ) &&
        capsuleZ < kClientWaterlineZ - breathDepth;
}

// A native simulation step or an actual outgoing custom move confirms descent.
// A queued correction is not confirmation. Never rewind to the aircraft position.
struct DescentActivationRecovery {
    using Time = std::chrono::steady_clock::time_point;
    Time started, nextRepair;
    std::optional<float> lastRepairedMove;
    bool confirmed=false;
    explicit DescentActivationRecovery(Time now):started(now),nextRepair(now+std::chrono::milliseconds(1000)){}
    void acknowledge(Time received){if(received>=started)confirmed=true;}
    bool shouldRepair(Time now,Time received,std::uint8_t mode,float timestamp){
        if(confirmed||now<nextRepair||received<started||now-received>std::chrono::milliseconds(500)||
           mode!=kFallingMovement||!std::isfinite(timestamp)||(lastRepairedMove&&*lastRepairedMove==timestamp))return false;
        lastRepairedMove=timestamp;nextRepair=now+std::chrono::milliseconds(750);return true;
    }
};
enum class AircraftExitStep { Confirm, Wait, RetryRelease, ReplacePawn };

struct AircraftExitRecovery {
    using Time = std::chrono::steady_clock::time_point;
    static constexpr auto kAcknowledgementWindow = std::chrono::milliseconds(2500);
    static constexpr auto kMaximumBlockedSampleGap = std::chrono::milliseconds(500);

    AircraftExitRecovery(BattleRoyaleRound::Position departure, Time releasedAt)
        : departure_(departure), releasedAt_(releasedAt) {}

    void markRetrySent(Time sentAt) { retriedAt_ = sentAt; }

    void observe(BattleRoyaleRound::Position position, std::uint8_t mode, float clientTimestamp, Time receivedAt) {
        if (receivedAt <= releasedAt_ || acknowledged_) return;
        if (mode == kFallingMovement) {
            acknowledged_ = confirmsExit(position, mode, departure_);
            // The client is falling, even if this particular sample has left
            // the correction window. It does not show that the pawn is stuck.
            blockedSince_.reset();
            lastBlockedAt_.reset();
            return;
        }
        if (!retriedAt_ || receivedAt <= *retriedAt_ ||
            (lastBlockedAt_ && (receivedAt <= *lastBlockedAt_ || clientTimestamp == lastBlockedTimestamp_))) return;
        if (!lastBlockedAt_ || receivedAt - *lastBlockedAt_ > kMaximumBlockedSampleGap)
            blockedSince_ = receivedAt;
        lastBlockedAt_ = receivedAt;
        lastBlockedTimestamp_ = clientTimestamp;
    }

    AircraftExitStep next(Time now) const {
        if (acknowledged_) return AircraftExitStep::Confirm;
        if (!retriedAt_ && now >= releasedAt_ + kAcknowledgementWindow) return AircraftExitStep::RetryRelease;
        if (blockedSince_ && lastBlockedAt_ && now - *lastBlockedAt_ <= kMaximumBlockedSampleGap &&
            *lastBlockedAt_ - *blockedSince_ >= kAcknowledgementWindow) return AircraftExitStep::ReplacePawn;
        return AircraftExitStep::Wait;
    }

    static bool confirmsExit(BattleRoyaleRound::Position position, std::uint8_t mode,
                             BattleRoyaleRound::Position departure) {
        return mode == kFallingMovement && std::abs(position.x - departure.x) <= 5000.f &&
            std::abs(position.y - departure.y) <= 5000.f && std::abs(position.z - departure.z) <= 5000.f;
    }

private:
    BattleRoyaleRound::Position departure_;
    Time releasedAt_;
    std::optional<Time> retriedAt_;
    std::optional<Time> blockedSince_;
    std::optional<Time> lastBlockedAt_;
    float lastBlockedTimestamp_ = 0.f;
    bool acknowledged_ = false;
};

inline bool isLandingMontageEnd(unsigned field, unsigned argumentBits) {
    return field == kSkydiveEndLandingMontage && argumentBits == 0;
}

inline bool descentPresentationReady(std::chrono::steady_clock::time_point now,
                                     std::chrono::steady_clock::time_point deadline,
                                     bool waitingForGroundMontage, bool groundMontageFinished) {
    return now >= deadline || (waitingForGroundMontage && groundMontageFinished);
}

inline bool confirmedLanding(BattleRoyaleRound::Position position, std::uint8_t movement,
                             std::optional<float> terrainHeight, float roofHeight) {
    const bool onFoot = movement == kWalkingMovement || movement == kNavWalkingMovement;
    if (!onFoot && movement != kSwimmingMovement) return false;
    const bool nearTerrain = terrainHeight && std::abs(position.z - (std::max)(*terrainHeight, kClientWaterlineZ)) < 3500.f;
    // A roof may stand well above the landscape gate. Require native grounded
    // movement and a nearby exported roof, while preserving the reported capsule Z.
    const bool nearRoof = onFoot && roofHeight > 0.f && std::abs(position.z - roofHeight) < 650.f;
    return nearTerrain || nearRoof;
}

class SchoolRoofLanding {
    using Position = BattleRoyaleRound::Position;
    using Time = std::chrono::steady_clock::time_point;
public:
    template<class Support>
    void begin(Position feet, Time now, const Support& support) {
        contact_.reset();
        if (const auto roof = support(feet, feet); roof && std::abs(feet.z - *roof) <= 12.f) {
            contact_ = Position{feet.x, feet.y, *roof};
            expiresAt_ = now + std::chrono::seconds(3);
        }
    }

    template<class Support>
    std::optional<float> correct(Position feet, Time now, const Support& support) {
        if (!contact_) return {};
        if (now >= expiresAt_) {
            contact_.reset();
            return {};
        }
        const auto roof = support(*contact_, feet);
        if (!roof || feet.z > *roof + 32.f) {
            contact_.reset();
            return {};
        }
        contact_ = Position{feet.x, feet.y, *roof};
        if (feet.z < *roof - 4.f) return roof;
        return {};
    }

    void reset() { contact_.reset(); }

private:
    std::optional<Position> contact_;
    Time expiresAt_{};
};

inline float botCombatDistance(BattleRoyaleRound::Position first, BattleRoyaleRound::Position second) {
    return std::hypot(first.x - second.x, first.y - second.y, first.z - second.z);
}

inline bool inBotFightRadius(BattleRoyaleRound::Position human, BattleRoyaleRound::Position bot) {
    return botCombatDistance(human, bot) <= kBotFightRadius;
}

inline bool inBotFightHemisphere(BattleRoyaleRound::Position human, BattleRoyaleRound::Position bot) {
    return bot.z <= human.z && inBotFightRadius(human, bot);
}

inline BattleRoyaleRound::Position swimLandingPosition(BattleRoyaleRound::Position position) {
    // Erangel's stock client waterline is Z=-230 and surfaced swimmers sit around Z=-285.
    position.z = (std::max)(position.z, kClientWaterlineZ + kSurfaceSwimCapsuleZ);
    return position;
}

inline BattleRoyaleRound::Position preparationSpawn(unsigned player) {
    const unsigned slot = player ? (player - 1) % 16 : 0;
    return {796360.19f + 155.f * static_cast<float>(slot % 4),
            19990.86f + 155.f * static_cast<float>(slot / 4), 528.53f};
}

inline bool chooseCircleCenters(BattleRoyaleRound::Rules& rules,
                                const BattleRoyaleRound::GroundHeight& groundHeight,
                                std::mt19937& random) {
    const auto dryGround = [&](float x, float y) {
        return x >= 0.f && y >= 0.f && x < kMapWidth && y < kMapWidth &&
            groundHeight(x, y).value_or(0.f) > 20.f;
    };
    constexpr float landMargin = 500.f;
    std::uniform_real_distribution<double> unit(0., 1.);
    auto previous = rules.initialCircle;
    for (auto& stage : rules.circleStages) {
        // Leave a small margin for conversion to the replicated float coordinates.
        const double maximumShift = previous.radius - stage.target.radius - 1.;
        bool found = false;
        for (int attempt = 0; attempt < 512; ++attempt) {
            // Try a smaller neighbourhood if most of the wider search lies offshore.
            const double range = attempt < 256 ? maximumShift : (std::min)(maximumShift, 200.);
            const double angle = unit(random) * kFullTurn;
            const double distance = std::sqrt(unit(random)) * range;
            const float x = static_cast<float>(previous.x + std::cos(angle) * distance);
            const float y = static_cast<float>(previous.y + std::sin(angle) * distance);
            if ((x == previous.x && y == previous.y) || !dryGround(x, y) ||
                !dryGround(x - landMargin, y) || !dryGround(x + landMargin, y) ||
                !dryGround(x, y - landMargin) || !dryGround(x, y + landMargin)) continue;
            stage.target.x = x;
            stage.target.y = y;
            previous = stage.target;
            found = true;
            break;
        }
        if (!found) return false;
    }
    return true;
}

inline std::optional<BattleRoyaleRound::Rules> soloRules(std::size_t minimumPlayers, double heading, double offset,
                                                        const BattleRoyaleRound::GroundHeight& groundHeight,
                                                        std::mt19937& zoneRandom) {
    BattleRoyaleRound::Rules rules;
    rules.minimumPlayers = minimumPlayers;
    rules.maximumPlayers = kErangelPlayerLimit;
    const double dx = std::cos(heading), dy = std::sin(heading);
    const double x = kMapWidth / 2 - dy * offset, y = kMapWidth / 2 + dx * offset;
    const auto distanceToEdge = [](double position, double direction) {
        if (direction == 0) return std::numeric_limits<double>::infinity();
        return ((direction > 0 ? kMapWidth : 0) - position) / direction;
    };
    const double entry = -(std::min)(distanceToEdge(x, -dx), distanceToEdge(y, -dy));
    const double exit = (std::min)(distanceToEdge(x, dx), distanceToEdge(y, dy));
    if (!groundHeight || !std::isfinite(entry) || !std::isfinite(exit) || exit <= entry)
        return std::nullopt;
    const auto at = [&](double distance) {
        return BattleRoyaleRound::Position{static_cast<float>(x + distance * dx),
                                         static_cast<float>(y + distance * dy), kAircraftHeight};
    };
    rules.flightStart = at(entry);
    rules.flightStart.x = std::clamp(rules.flightStart.x, 0.f, kMapWidth);
    rules.flightStart.y = std::clamp(rules.flightStart.y, 0.f, kMapWidth);
    rules.flightEnd = at(exit + kAircraftExitMargin);
    const double flightDistance = exit + kAircraftExitMargin - entry;
    rules.flightSeconds = flightDistance / kAircraftSpeed;
    const auto onLand = [&](double distance) {
        const auto point = at(distance);
        return groundHeight(point.x, point.y).value_or(0.f) > 20.f;
    };
    // Search inward from each edge, so the line can cross channels or bays.
    // Confirm 50 m of dry ground to ignore isolated sea rocks, then refine the coast.
    constexpr double coastlineStep = 2500.;
    const auto findCoast = [&](double edge, double otherEdge, double direction) -> std::optional<double> {
        double previous = edge;
        for (double sample = edge; (otherEdge - sample) * direction >= 2 * coastlineStep;
             sample += direction * coastlineStep) {
            if (onLand(sample) && onLand(sample + direction * coastlineStep) &&
                onLand(sample + direction * 2 * coastlineStep)) {
                double wet = previous, dry = sample;
                for (int i = 0; i < 12; ++i) {
                    const double mid = (wet + dry) / 2;
                    if (onLand(mid)) dry = mid;
                    else wet = mid;
                }
                const double inside = dry + direction * 200.;
                return onLand(inside) ? inside : sample;
            }
            previous = sample;
        }
        return std::nullopt;
    };
    const auto firstLand = findCoast(entry, exit, 1);
    const auto lastLand = findCoast(exit, entry, -1);
    if (!firstLand || !lastLand || *firstLand >= *lastLand) return std::nullopt;
    rules.manualJumpFraction = (*firstLand - entry) / flightDistance;
    rules.forcedJumpFraction = (*lastLand - entry) / flightDistance;
    rules.freeFallSpeed = 6800.f;
    rules.parachuteSpeed = 1850.f;
    rules.steeringSpeed = 3700.f;
    rules.automaticParachuteHeight = kAutomaticParachuteHeight;
    rules.initialCircle = {400000.f, 400000.f, 570000.f};
    rules.circleStages = {
        {{0.f, 0.f, 250000.f}, 300, 190, .4f},
        {{0.f, 0.f, 150000.f}, 170, 125, .6f},
        {{0.f, 0.f, 85000.f}, 100, 85, 1.f},
        {{0.f, 0.f, 45500.f}, 90, 65, 3.f},
        {{0.f, 0.f, 22000.f}, 65, 45, 5.f},
        {{0.f, 0.f, 10500.f}, 40, 35, 8.f},
        {{0.f, 0.f, 4500.f}, 30, 30, 12.f},
        {{0.f, 0.f, 1800.f}, 25, 22, 16.f},
        {{0.f, 0.f, 0.f}, 15, 15, 20.f},
    };
    if (!chooseCircleCenters(rules, groundHeight, zoneRandom)) return std::nullopt;
    return rules;
}

inline BattleRoyaleRound::Position flightVelocity(const BattleRoyaleRound::Rules& rules) {
    const auto seconds = static_cast<float>(rules.flightSeconds);
    return {(rules.flightEnd.x - rules.flightStart.x) / seconds,
            (rules.flightEnd.y - rules.flightStart.y) / seconds, 0.f};
}

struct WorldState {
    BattleRoyaleRound::Phase phase = BattleRoyaleRound::Phase::Waiting;
    BattleRoyaleRound::ZoneState zone;
    BattleRoyaleRound::Position flightStart{};
    BattleRoyaleRound::Position flightEnd{};
    BattleRoyaleRound::Position canJump{};
    BattleRoyaleRound::Position forcedJump{};
    int countdown = -1;
    int participants = 0;
    int alive = 0;
    int aboard = 0;
    bool hideZone = false;
    bool silentCountdown = false;
    std::optional<unsigned> observerElapsedSeconds;
};

inline bool withinWorld(BattleRoyaleRound::Position position) {
    return std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z) &&
        position.x >= 0.f && position.y >= 0.f && position.x <= kMapWidth && position.y <= kMapWidth &&
        position.z >= -3000.f && position.z <= kAircraftHeight + 10000.f;
}

}

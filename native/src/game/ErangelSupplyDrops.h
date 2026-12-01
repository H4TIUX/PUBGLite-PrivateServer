#pragma once

#include "game/ErangelBotTerrain.h"
#include "game/FfaDeathBoxLoot.h"
#include "game/TrainingAttachmentCompatibility.h"
#include "game/TrainingRifles.h"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <random>
#include <vector>

namespace ogbg::game::erangel {

inline constexpr unsigned kMaximumSupplyFlights = 4;
inline constexpr double kSupplySmokeSeconds = 120.;
// The centered stock care package collider is 152.66 cm high.
inline constexpr float kSupplyCratePivotHeight = 76.33f;

inline float supplyDropSpacing(float circleRadius) {
    return (std::min)(100000.f, circleRadius * .45f);
}

enum class SupplyCratePhase { Descending, Smoking, Settled };

class SupplyDrops {
public:
    using Position = BattleRoyaleRound::Position;

    struct Motion {
        Position position;
        Position velocity;
    };

    struct Crate {
        unsigned id;
        Motion motion;
        Position landing;
        double releaseTime;
        bool landed = false;
        double smokeEndsAt = 0.;

        SupplyCratePhase phase(double seconds) const {
            if (!landed) return SupplyCratePhase::Descending;
            return seconds < smokeEndsAt ? SupplyCratePhase::Smoking : SupplyCratePhase::Settled;
        }
    };

    struct Flight {
        unsigned id;
        Motion motion;
        Position start;
        Position landing;
        double startTime;
        double releaseTime;
        double exitTime;
    };

    template<class Deposit>
    void advance(double seconds, const BattleRoyaleRound::ZoneState& zone,
                 const MapData& map, const BotTerrain& terrain, std::mt19937& random, Deposit deposit) {
        if (!flight_ && launched_ < kMaximumSupplyFlights && zone.wave && zone.wave <= 4 && seconds >= nextFlight_) {
            if (const auto landing = chooseLanding(zone.next, map, terrain, random)) {
                flight_ = startFlight(++launched_, *landing, seconds, random);
                nextFlight_ = seconds + kFlightInterval;
            } else {
                nextFlight_ = seconds + 30.;
            }
        }
        if (flight_) {
            auto& flight = *flight_;
            const auto passed = static_cast<float>((std::min)(seconds, flight.exitTime) - flight.startTime);
            flight.motion.position = {
                flight.start.x + passed * flight.motion.velocity.x,
                flight.start.y + passed * flight.motion.velocity.y,
                flight.start.z
            };
            if (seconds >= flight.releaseTime && crates_.size() < launched_) {
                const Motion drop{{flight.landing.x, flight.landing.y, flight.start.z}, {0.f, 0.f, -kDescentSpeed}};
                crates_.push_back({launched_, drop, flight.landing, flight.releaseTime});
            }
            if (seconds >= flight.exitTime) flight_.reset();
        }
        for (auto& crate : crates_) {
            if (crate.landed) continue;
            const auto elapsed = static_cast<float>(seconds - crate.releaseTime);
            const auto restingHeight = crate.landing.z + kSupplyCratePivotHeight;
            crate.motion.position.z = (std::max)(restingHeight,
                restingHeight + kDropHeight - elapsed * kDescentSpeed);
            if (crate.motion.position.z != restingHeight) continue;
            crate.motion.velocity = {};
            crate.landed = true;
            crate.smokeEndsAt = crate.releaseTime + kDropHeight / kDescentSpeed + kSupplySmokeSeconds;
            deposit(crate, makeLoot(random));
        }
    }

    const std::optional<Flight>& flight() const { return flight_; }
    const std::vector<Crate>& crates() const { return crates_; }

private:
    static constexpr double kFirstFlight = 75.;
    static constexpr double kFlightInterval = 210.;
    static constexpr float kDropHeight = 48000.f;
    static constexpr float kDescentSpeed = 1800.f;

    std::optional<Position> chooseLanding(BattleRoyaleRound::Circle circle, const MapData& map,
                                          const BotTerrain& terrain, std::mt19937& random) const {
        std::uniform_real_distribution<float> unit(0.f, 1.f);
        const auto spacing = supplyDropSpacing(circle.radius);
        for (int i = 0; i < 96; ++i) {
            const auto angle = unit(random) * static_cast<float>(kFullTurn);
            const auto radius = std::sqrt(unit(random)) * circle.radius * .82f;
            Position location{circle.x + radius * std::cos(angle), circle.y + radius * std::sin(angle), 0.f};
            constexpr float margin = 180.f;
            if (location.x < margin || location.y < margin ||
                location.x > kMapWidth - margin || location.y > kMapWidth - margin) continue;
            if (std::any_of(crates_.begin(), crates_.end(), [&](const Crate& crate) {
                const auto dx = location.x - crate.landing.x;
                const auto dy = location.y - crate.landing.y;
                return dx * dx + dy * dy < spacing * spacing;
            })) continue;
            const auto height = map.botGroundHeight(location.x, location.y);
            if (!height || *height < 90.f) continue;
            location.z = *height + 2.f;
            if (!terrain.clearsBuildings(location, location)) continue;

            bool flat = true;
            for (const Position offset : {Position{margin, 0.f, 0.f}, {-margin, 0.f, 0.f},
                                          {0.f, margin, 0.f}, {0.f, -margin, 0.f}}) {
                const auto sample = map.botGroundHeight(location.x + offset.x, location.y + offset.y);
                if (!sample || *sample < 90.f || std::abs(*sample - *height) > 65.f) {
                    flat = false;
                    break;
                }
            }
            if (!flat) continue;
            const auto clearance = terrain.sweepThrowable(map, {location.x, location.y, *height + kDropHeight},
                {location.x, location.y, *height + 110.f}, 100.f);
            if (!clearance.hit) return location;
        }
        return std::nullopt;
    }

    static Flight startFlight(unsigned id, Position landing, double seconds, std::mt19937& random) {
        const auto angle = std::uniform_real_distribution<float>(0.f, static_cast<float>(kFullTurn))(random);
        const Position direction{std::cos(angle), std::sin(angle), 0.f};
        const auto edge = [](float location, float direction) {
            if (std::abs(direction) < .0001f) return std::numeric_limits<float>::infinity();
            return ((direction > 0.f ? kMapWidth : 0.f) - location) / direction;
        };
        const auto before = (std::min)(edge(landing.x, -direction.x), edge(landing.y, -direction.y)) + 15000.f;
        const auto after = (std::min)(edge(landing.x, direction.x), edge(landing.y, direction.y)) + 15000.f;
        const Position start{landing.x - direction.x * before, landing.y - direction.y * before,
                             landing.z + kSupplyCratePivotHeight + kDropHeight};
        const Motion motion{start, {direction.x * kAircraftSpeed, direction.y * kAircraftSpeed, 0.f}};
        return {id, motion, start, landing, seconds, seconds + before / kAircraftSpeed,
                seconds + (before + after) / kAircraftSpeed};
    }

    static ffa::DeathBoxLoot makeLoot(std::mt19937& random) {
        struct Weapon { int item, rounds; };
        constexpr std::array<Weapon, 5> weapons{{
            {101005, 60}, {101006, 60}, {103003, 20}, {103007, 40}, {105001, 100}
        }};
        const auto index = std::uniform_int_distribution<std::size_t>(0, weapons.size() - 1)(random);
        const auto [weapon, rounds] = weapons[index];
        const auto* spec = training::rifle(weapon);
        int magazine = -1, fireMode = -1;
        training::resolveGroundWeaponState(spec, magazine, fireMode);
        std::array<ffa::DeathBoxItem, 3> gear{{
            {501003, 1}, {502003, 1, 230.f}, {503003, 1, 250.f}
        }};
        std::shuffle(gear.begin(), gear.end(), random);
        constexpr int scope8x = 203005;
        const int bonus = training::attachmentCompatible(scope8x, weapon) ? scope8x : 601005;
        ffa::DeathBoxLoot result;
        result.ownerName = "Care Package";
        result.supplyDrop = true;
        result.items = {
            {weapon, 1, -1.f, magazine, fireMode},
            {spec->ammoId, rounds},
            gear[0],
            gear[1],
            {bonus, 1},
        };
        return result;
    }

    double nextFlight_ = kFirstFlight;
    unsigned launched_ = 0;
    std::optional<Flight> flight_;
    std::vector<Crate> crates_;
};

}

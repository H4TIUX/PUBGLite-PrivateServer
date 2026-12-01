#pragma once

#include "game/FfaRoundRules.h"
#include "game/PeriverkaSpawns.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <optional>

namespace ogbg::game::bodie {

enum class Team : unsigned { Blue = 1, Red = 2 };

inline constexpr std::size_t kPlayersPerTeam = 4;
inline constexpr std::size_t kMaxPlayers = 2 * kPlayersPerTeam;
inline constexpr int kStartingHelmet = 502001;
inline constexpr int kStartingVest = 503001;
inline constexpr int kStartingBackpack = 501001;
inline constexpr std::array kStartingEquipment{kStartingHelmet, kStartingVest, kStartingBackpack};
inline constexpr unsigned kRespawnDelay = 5;
inline constexpr unsigned kRespawnProtection = 7;
inline constexpr std::size_t kLocalBlueBots = kPlayersPerTeam - 1;
inline constexpr std::size_t kLocalRedBots = kPlayersPerTeam;
inline constexpr std::size_t kLocalTargetBots = kLocalBlueBots + kLocalRedBots;
inline constexpr ffa::RoundRules kRoundRules{30, 600, 40};
constexpr int revivalAmmo(int ammunitionId) {
    switch (ammunitionId) {
    case 301001: case 302001: case 303001: case 305001: return 250;
    case 304001: case 306001: case 307001: return 90;
    default: return 0;
    }
}
inline constexpr char kMap[] = "/Game/Maps/PUBG_Bodie/PUBG_Bodie_Main";
inline constexpr char kModePackage[] = "/Game/BluePrints/Core/TeamMatchMode/BP_BattleRoyaleTeamMatchGameMode";
inline constexpr char kMode[] = "/Game/BluePrints/Core/TeamMatchMode/BP_BattleRoyaleTeamMatchGameMode."
                               "BP_BattleRoyaleTeamMatchGameMode_C";
inline constexpr std::array<ffa::Spawn, kMaxPlayers> kSpawns{{
    {30350.f, 48567.f, 190.f}, {30630.f, 48567.f, 190.f},
    {30350.f, 48847.f, 190.f}, {30630.f, 48847.f, 190.f},
    {43410.f, 47455.f, 190.f}, {43690.f, 47455.f, 190.f},
    {43410.f, 47735.f, 190.f}, {43690.f, 47735.f, 190.f}
}};

inline bool enabled() { return std::getenv("LITE_CPP_MATCH_BODIE_TDM") != nullptr; }
inline std::size_t localTargetCount() {
    return enabled() && std::getenv("LITE_CPP_BODIE_TEST_BOTS") ? kLocalTargetBots : 0;
}

constexpr Team teamForSeat(std::size_t seat) {
    return seat < kPlayersPerTeam ? Team::Blue : Team::Red;
}

constexpr std::size_t teamIndex(Team team) {
    return static_cast<unsigned>(team) - 1;
}

constexpr std::size_t physicalSeat(std::size_t teamSeat, bool sidesSwapped) {
    return sidesSwapped ? (teamSeat + kPlayersPerTeam) % kMaxPlayers : teamSeat;
}

// PUBG_Bodie_Main's two TeamMatchGateLock BlockingVolumes are 200 cm
// thick along X, with walkable spawn areas on the outer side of each.
constexpr float preparationGateX(std::size_t physicalSeatIndex, float reportedX, float capsuleRadius) {
    constexpr float westFace = 31790.f - 100.f;
    constexpr float eastFace = 42320.f + 100.f;
    if (physicalSeatIndex < kPlayersPerTeam) {
        const float limit = westFace - capsuleRadius;
        return reportedX > limit ? limit : reportedX;
    }
    const float limit = eastFace + capsuleRadius;
    return reportedX < limit ? limit : reportedX;
}

using RoundTime = std::chrono::steady_clock::time_point;
inline constexpr auto kResultDisplayTime = std::chrono::seconds(10);
inline constexpr auto kResultDeliveryTimeout = std::chrono::seconds(20);
inline constexpr auto kResultSettleTime = std::chrono::milliseconds(1200);

constexpr bool resultHoldComplete(RoundTime now, RoundTime finishedAt, RoundTime deliveredAt) {
    return deliveredAt == RoundTime{} ? now - finishedAt >= kResultDeliveryTimeout
                                     : now - deliveredAt >= kResultDisplayTime;
}

inline const ffa::Spawn& arenaSpawn(std::size_t index) {
    return enabled() ? kSpawns[index] : ffa::kPeriverkaSpawns[index];
}

using SeatOccupancy = std::array<bool, kMaxPlayers>;

constexpr std::optional<std::size_t> openSeat(const SeatOccupancy& occupied,
                                              std::optional<std::size_t> previous = {}) {
    std::array<std::size_t, 2> size{};
    for (std::size_t seat = 0; seat < kMaxPlayers; ++seat)
        if (occupied[seat]) ++size[teamIndex(teamForSeat(seat))];
    auto team = size[0] <= size[1] ? Team::Blue : Team::Red;
    if (previous && *previous < kMaxPlayers) {
        if (!occupied[*previous]) return previous;
        const auto previousTeam = teamForSeat(*previous);
        if (size[teamIndex(previousTeam)] < kPlayersPerTeam) team = previousTeam;
    }
    const auto first = teamIndex(team) * kPlayersPerTeam;
    for (std::size_t seat = first; seat < first + kPlayersPerTeam; ++seat)
        if (!occupied[seat]) return seat;
    return {};
}

class TeamScores {
public:
    bool recordKill(Team attacker, Team victim) {
        if (attacker == victim) return false;
        ++points_[teamIndex(attacker)];
        return true;
    }

    bool shouldFinish(unsigned elapsedSeconds, unsigned playSeconds) const {
        const ffa::RoundRules rules{kRoundRules.warmupSeconds, playSeconds, kRoundRules.killLimit};
        return rules.shouldFinish(elapsedSeconds, points_[0]) || rules.shouldFinish(elapsedSeconds, points_[1]);
    }

    std::optional<Team> leader() const {
        if (points_[0] == points_[1]) return std::nullopt;
        return points_[0] > points_[1] ? Team::Blue : Team::Red;
    }

    const std::array<int, 2>& points() const { return points_; }

private:
    std::array<int, 2> points_{};
};

}

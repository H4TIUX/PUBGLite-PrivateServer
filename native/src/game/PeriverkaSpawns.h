#pragma once

#include <array>
#include <cmath>
#include <random>

namespace ogbg::game::ffa {
struct Spawn {float x,y,z;};

// RandomPositionPlayerStart actor root locations from the installed,
// unmodified School_Guns level. These are not the waiting-area spawn.
inline constexpr std::array<Spawn,31> kPeriverkaSpawns{{
    {37243,45979,619}, {36134,46183,619}, {37188,44492,619},
    {35172,42732,619}, {36787,42541,619}, {38114,42636,619},
    {37843,43875,624}, {39439,42565,619}, {39065,43674,619},
    {41460,45468,619}, {39604,44622,619}, {40781,46200,619},
    {39228,46337,619}, {40618,45927,266}, {40720,45509,266},
    {39653,45460,266}, {39653,44254,266}, {40136,42618,266},
    {39136,42524,266}, {39136,43547,266}, {37698,43622,268},
    {37827,42600,268}, {36906,42574,268}, {37111,44458,268},
    {37185,45321,268}, {36244,46106,268}, {36134,46183,955},
    {36901,43806,955}, {35172,42664,1077}, {39961,43545,955},
    {39901,46076,955}
}};

inline constexpr std::size_t kLegacyPeriverkaBotCount = 4;
inline constexpr std::size_t kPeriverkaBotCount = 7;
inline constexpr std::size_t kMaxPeriverkaBotCount = 10;
inline constexpr float kPeriverkaBotSpacing = 1800.f;
inline constexpr std::size_t kNoPeriverkaSpawn = kPeriverkaSpawns.size();

using OccupiedPeriverkaSpawns = std::array<bool,kPeriverkaSpawns.size()>;

enum class PeriverkaFloor { Ground, Upper, Roof, Any };

constexpr PeriverkaFloor periverkaFloor(float height) {
    if (height < 440.f) return PeriverkaFloor::Ground;
    if (height < 790.f) return PeriverkaFloor::Upper;
    return PeriverkaFloor::Roof;
}

inline constexpr std::array<PeriverkaFloor,kMaxPeriverkaBotCount> kPeriverkaBotFloors{{
    PeriverkaFloor::Ground, PeriverkaFloor::Ground, PeriverkaFloor::Upper,
    PeriverkaFloor::Upper, PeriverkaFloor::Roof, PeriverkaFloor::Roof, PeriverkaFloor::Any,
    PeriverkaFloor::Ground, PeriverkaFloor::Upper, PeriverkaFloor::Roof
}};

inline void markPeriverkaSpawnOccupancy(OccupiedPeriverkaSpawns& occupied, const Spawn& position) {
    constexpr float radius = 200.f;
    constexpr float height = 160.f;
    for (std::size_t index = 0; index < kPeriverkaSpawns.size(); ++index) {
        const auto& point = kPeriverkaSpawns[index];
        const float dx = point.x - position.x;
        const float dy = point.y - position.y;
        if (dx * dx + dy * dy <= radius * radius && std::abs(point.z - position.z) <= height)
            occupied[index] = true;
    }
}

template<class Generator>
std::size_t randomFreePeriverkaSpawn(Generator& generator, const OccupiedPeriverkaSpawns& occupied,
                                    std::size_t previous) {
    std::array<std::size_t,kPeriverkaSpawns.size()> candidates{};
    std::size_t count = 0;
    for (std::size_t index = 0; index < occupied.size(); ++index) {
        if (!occupied[index] && index != previous) candidates[count++] = index;
    }
    if (count > 0) return candidates[std::uniform_int_distribution<std::size_t>(0, count - 1)(generator)];
    return previous < occupied.size() && !occupied[previous] ? previous : kNoPeriverkaSpawn;
}

constexpr bool periverkaBotSpawnsSeparated(std::size_t first, std::size_t second) {
    const auto& a = kPeriverkaSpawns[first];
    const auto& b = kPeriverkaSpawns[second];
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return dx * dx + dy * dy >= kPeriverkaBotSpacing * kPeriverkaBotSpacing;
}

template<class Generator, std::size_t Count>
std::size_t randomPeriverkaBotSpawn(Generator& generator,
                                  const std::array<std::size_t, Count>& spawns,
                                  std::size_t bot,
                                  const OccupiedPeriverkaSpawns& occupied = {}) {
    std::array<std::size_t, kPeriverkaSpawns.size()> candidates{};
    std::size_t count = 0;
    for (std::size_t candidate = 0; candidate < kPeriverkaSpawns.size(); ++candidate) {
        if (occupied[candidate] || candidate == spawns[bot]) continue;
        bool separated = true;
        for (std::size_t other = 0; other < spawns.size(); ++other) {
            if (other != bot && spawns[other] != kNoPeriverkaSpawn &&
                !periverkaBotSpawnsSeparated(candidate, spawns[other])) {
                separated = false;
                break;
            }
        }
        if (separated) candidates[count++] = candidate;
    }
    if (count == 0) return kNoPeriverkaSpawn;
    return candidates[std::uniform_int_distribution<std::size_t>(0, count - 1)(generator)];
}

template<class Generator, std::size_t Count>
std::size_t randomPeriverkaBotFloorSpawn(Generator& generator,
                                       const std::array<std::size_t,Count>& spawns,
                                       std::size_t bot, const OccupiedPeriverkaSpawns& occupied) {
    // Prefer separation on the same floor. When the roof is crowded,
    // allow closer open spots so a bot can still return to its assigned floor.
    OccupiedPeriverkaSpawns openOnFloor{};
    OccupiedPeriverkaSpawns spreadOut{};
    const auto preferredFloor = kPeriverkaBotFloors[bot];
    for (std::size_t candidate = 0; candidate < kPeriverkaSpawns.size(); ++candidate) {
        const auto floor = periverkaFloor(kPeriverkaSpawns[candidate].z);
        openOnFloor[candidate] = occupied[candidate] || (preferredFloor != PeriverkaFloor::Any && floor != preferredFloor);
        spreadOut[candidate] = openOnFloor[candidate];
        for (std::size_t other = 0; other < spawns.size(); ++other) {
            if (other == bot || spawns[other] == kNoPeriverkaSpawn) continue;
            if (floor == periverkaFloor(kPeriverkaSpawns[spawns[other]].z) &&
                !periverkaBotSpawnsSeparated(candidate, spawns[other])) {
                spreadOut[candidate] = true;
                break;
            }
        }
    }
    if (spawns[bot] != kNoPeriverkaSpawn) spreadOut[spawns[bot]] = true;
    const auto spaced = randomFreePeriverkaSpawn(generator, spreadOut, spawns[bot]);
    return spaced != kNoPeriverkaSpawn ? spaced : randomFreePeriverkaSpawn(generator, openOnFloor, spawns[bot]);
}

template<class Generator> std::size_t randomSpawnIndex(Generator& generator){
    return std::uniform_int_distribution<std::size_t>(0,kPeriverkaSpawns.size()-1)(generator);
}
template<class Generator> std::size_t randomSpawnIndexAvoiding(Generator& generator,std::size_t previous){
    if(previous>=kPeriverkaSpawns.size())return randomSpawnIndex(generator);
    const auto candidate=std::uniform_int_distribution<std::size_t>(0,kPeriverkaSpawns.size()-2)(generator);
    return candidate>=previous?candidate+1:candidate;
}
}

#pragma once

#include "game/ErangelBotTerrain.h"
#include "game/InventoryWire.h"
#include "game/TrainingRifles.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

namespace ogbg::game::erangel {

inline constexpr std::array<int, 6> kAssaultRifles{101001, 101002, 101003, 101004, 101008, 101009};
inline constexpr std::array<int, 4> kSubmachineGuns{102001, 102002, 102003, 102004};
inline constexpr std::array<int, 6> kLongGuns{103001, 103002, 103004, 103005, 103006, 103009};

template<std::size_t Size>
inline int drawLootItem(const std::array<int, Size>& pool, std::mt19937& random) {
    return pool[std::uniform_int_distribution<std::size_t>(0, Size - 1)(random)];
}

// Authored UE4 BP_ItemSpotComponent markers sit 5 cm above their surface, while
// cooked pickup wrapper meshes rest with their visual bottom at local Z = 0 cm.
inline constexpr float kAuthoredLootMarkerHeight = 5.f;
inline constexpr float kLootGroundClearance = 1.f;
inline constexpr float kLootTerrainClearance = 2.f;

inline bool insideSchool(BattleRoyaleRound::Position p) {
    // Main School building footprint and the height of its roof.
    return inSchoolBuilding(p.x, p.y) && p.z >= 600.f && p.z <= 1695.f;
}

enum class LootTier {
    Rural,
    Town,
    Military
};

struct LootZoneBox {
    float x0, y0, x1, y1;
    LootTier tier;
};

inline LootTier erangelLootTier(BattleRoyaleRound::Position p) {
    // Authentic PUBG Erangel POI tiers: high-tier military/hotdrop zones first,
    // followed by major towns, with all remaining compounds defaulting to Rural.
    static constexpr std::array<LootZoneBox, 26> kZones{{
        // Military / High-Tier Hotdrops
        {380000.f, 560000.f, 485000.f, 645000.f, LootTier::Military}, // Sosnovka Military Base
        {575000.f, 565000.f, 645000.f, 630000.f, LootTier::Military}, // Novorepnoye Crates & Docks
        {155000.f, 245000.f, 240000.f, 305000.f, LootTier::Military}, // Georgopol Crates
        {650000.f, 410000.f, 730000.f, 485000.f, LootTier::Military}, // Mylta Power & Mini Power
        {416000.f, 305000.f, 458000.f, 338000.f, LootTier::Military}, // School & Apartments
        {588000.f, 368000.f, 640000.f, 415000.f, LootTier::Military}, // Prison
        {545000.f, 348000.f, 585000.f, 390000.f, LootTier::Military}, // Shelter
        {145000.f, 310000.f, 160000.f, 325000.f, LootTier::Military}, // Hospital
        {618000.f, 295000.f, 635000.f, 315000.f, LootTier::Military}, // Mansion
        {315000.f, 185000.f, 365000.f, 215000.f, LootTier::Military}, // Shooting Range
        // Major Towns & Named POIs
        {300000.f, 370000.f, 368000.f, 435000.f, LootTier::Town},     // Pochinki
        {490000.f, 210000.f, 580000.f, 285000.f, LootTier::Town},     // Yasnaya Polyana
        {150000.f, 205000.f, 260000.f, 315000.f, LootTier::Town},     // Georgopol City
        {388000.f, 268000.f, 445000.f, 310000.f, LootTier::Town},     // Rozhok
        {550000.f, 430000.f, 612000.f, 490000.f, LootTier::Town},     // Mylta
        {140000.f, 580000.f, 205000.f, 645000.f, LootTier::Town},     // Primorsk
        {650000.f, 290000.f, 715000.f, 360000.f, LootTier::Town},     // Lipovka
        {330000.f, 110000.f, 420000.f, 175000.f, LootTier::Town},     // Severny
        { 90000.f, 110000.f, 155000.f, 185000.f, LootTier::Town},     // Zharki
        {200000.f, 380000.f, 250000.f, 430000.f, LootTier::Town},     // Gatka
        {270000.f, 550000.f, 335000.f, 600000.f, LootTier::Town},     // Ferry Pier
        {540000.f, 115000.f, 605000.f, 175000.f, LootTier::Town},     // Stalber
        {650000.f, 115000.f, 710000.f, 175000.f, LootTier::Town},     // Kameshki
        {155000.f, 515000.f, 195000.f, 555000.f, LootTier::Town},     // Quarry
        {335000.f, 305000.f, 365000.f, 325000.f, LootTier::Town},     // Ruins / Watertown
        {345000.f, 440000.f, 405000.f, 480000.f, LootTier::Town},     // Farm
    }};
    for (const auto& zone : kZones) {
        if (p.x >= zone.x0 && p.x <= zone.x1 && p.y >= zone.y0 && p.y <= zone.y1)
            return zone.tier;
    }
    return LootTier::Rural;
}

inline std::uint16_t compressedLootYaw(float degrees) {
    const double wrapped = std::fmod(static_cast<double>(degrees), 360.0);
    const double positive = wrapped < 0.0 ? wrapped + 360.0 : wrapped;
    return static_cast<std::uint16_t>(std::lround(positive * (65536.0 / 360.0)) & 65535);
}

// Resolve a ground loot marker's exact vertical resting height without slamming
// markers that sit on unmodeled client structures (shipping containers, shacks,
// docks, tables, crates, Shelter bunkers) down onto the terrain underneath.
inline float resolveGroundLootZ(const MapData& map, const BotTerrain& surfaces,
                                BattleRoyaleRound::Position marker) {
    // Prop surfaces are valid only near the authored marker. Keep the wider
    // search for building floors on maps whose markers sit high above them.
    auto walk = surfaces.lootSurface(marker.x, marker.y, marker.z - 45.f, marker.z + 15.f);
    if (!walk) walk = surfaces.walkableSurface(marker.x, marker.y, marker.z - 220.f, marker.z + 15.f);
    const auto ground = map.botGroundHeight(marker.x, marker.y);
    if (walk) {
        float floor = *walk;
        if (ground && *ground > floor && *ground <= marker.z + 15.f)
            floor = *ground;
        return floor + kLootGroundClearance;
    }
    if (ground && marker.z >= *ground - 35.f && marker.z <= *ground + 18.f)
        return *ground + kLootTerrainClearance;
    // Preserve unmodeled structure / elevated platform / underground bunker height,
    // converting from the authored +5 cm ItemSpot offset to flush ground clearance.
    float z = marker.z - (kAuthoredLootMarkerHeight - kLootGroundClearance);
    if (ground && marker.z >= *ground - 35.f)
        z = (std::max)(z, *ground + kLootTerrainClearance);
    return z;
}

inline std::vector<MapSpot> prepareGroundLoot(const MapData& map, const BotTerrain& surfaces) {
    std::vector<MapSpot> spots = map.loot;
    for (auto& spot : spots) {
        spot.location.z = resolveGroundLootZ(map, surfaces, spot.location);
    }

    const auto count = spots.size();
    for (std::size_t i = 0; i < count; ++i) {
        const auto spot = spots[i];
        if (!insideSchool(spot.location)) continue;
        for (int direction = 0; direction < 8; ++direction) {
            const float yaw = (spot.yaw + direction * 45.f) * .01745329252f;
            auto extra = spot;
            extra.location.x += std::cos(yaw) * 140.f;
            extra.location.y += std::sin(yaw) * 140.f;
            if (!insideSchool(extra.location)) continue;
            const auto floor = surfaces.walkableSurface(extra.location.x, extra.location.y,
                spot.location.z - 12.f, spot.location.z + 12.f);
            if (!floor || std::abs(*floor + kLootGroundClearance - spot.location.z) > 8.f) continue;
            extra.location.z = *floor + kLootGroundClearance;
            auto from = spot.location, to = extra.location;
            from.z += 35.f;
            to.z += 35.f;
            if (surfaces.sweepThrowable(map, from, to, 22.f).hit) continue;
            if (std::any_of(spots.begin(), spots.end(), [&](const MapSpot& other) {
                    const auto& p = other.location;
                    return std::abs(p.z - extra.location.z) < 30.f &&
                           std::hypot(p.x - extra.location.x, p.y - extra.location.y) < 95.f;
                })) continue;
            spots.push_back(extra);
            break;
        }
    }
    return spots;
}

namespace detail {

struct WeightedEntry {
    int id;
    int count;
    int weight;
};

template<std::size_t N>
inline const WeightedEntry& pickWeighted(const std::array<WeightedEntry, N>& table, std::mt19937& random) {
    int total = 0;
    for (const auto& entry : table) total += entry.weight;
    int roll = std::uniform_int_distribution<int>(0, total - 1)(random);
    for (const auto& entry : table) {
        if (roll < entry.weight) return entry;
        roll -= entry.weight;
    }
    return table.back();
}

inline int pickWeightedIndex(const std::initializer_list<int>& weights, std::mt19937& random) {
    int total = 0;
    for (int w : weights) total += w;
    int roll = std::uniform_int_distribution<int>(0, total - 1)(random);
    int index = 0;
    for (int w : weights) {
        if (roll < w) return index;
        roll -= w;
        ++index;
    }
    return index - 1;
}

inline std::pair<int, int> rollWeapon(LootTier tier, std::mt19937& random) {
    // Authentic PUBG Erangel ground weapon pool (no care-package weapons, no map exclusives).
    static constexpr std::array<WeightedEntry, 6> kArTable{{
        {101004, 1, 24}, // M416
        {101001, 1, 22}, // AKM
        {101003, 1, 18}, // SCAR-L
        {101008, 1, 16}, // Beryl M762
        {101002, 1, 13}, // M16A4
        {101009, 1,  7}, // Mk47 Mutant
    }};
    static constexpr std::array<WeightedEntry, 4> kSmgTable{{
        {102002, 1, 35}, // UMP45
        {102001, 1, 28}, // Micro UZI
        {102003, 1, 24}, // Vector
        {102004, 1, 13}, // Tommy Gun
    }};
    static constexpr std::array<WeightedEntry, 6> kDmrSrRural{{
        {103001, 1, 26}, // Kar98k
        {103006, 1, 25}, // Mini14
        {103004, 1, 23}, // SKS
        {103009, 1, 10}, // SLR
        {103002, 1,  8}, // M24
        {103005, 1,  8}, // VSS
    }};
    static constexpr std::array<WeightedEntry, 6> kDmrSrHigh{{
        {103001, 1, 24}, // Kar98k
        {103006, 1, 21}, // Mini14
        {103004, 1, 20}, // SKS
        {103009, 1, 16}, // SLR
        {103002, 1, 14}, // M24
        {103005, 1,  5}, // VSS
    }};
    static constexpr std::array<WeightedEntry, 3> kShotgunTable{{
        {104003, 1, 34}, // S12K
        {104002, 1, 34}, // S1897
        {104001, 1, 32}, // S686
    }};
    static constexpr std::array<WeightedEntry, 5> kPistolTable{{
        {106004, 1, 25}, // P18C
        {106002, 1, 24}, // P1911
        {106001, 1, 24}, // P92
        {106009, 1, 17}, // vz. 61 Skorpion
        {106003, 1, 10}, // R1895
    }};
    static constexpr std::array<WeightedEntry, 5> kMeleeAndBowTable{{
        {108004, 1, 65}, // Pan
        {108001, 1, 10}, // Machete
        {108002, 1, 10}, // Crowbar
        {108003, 1,  8}, // Sickle
        {107001, 1,  7}, // Crossbow
    }};

    // Class distribution: AR, SMG, DMR/SR, Shotgun, DP-28, Pistol, Melee/Crossbow
    int cls = 0;
    if (tier == LootTier::Military)
        cls = pickWeightedIndex({48, 14, 24,  5, 4, 3, 2}, random);
    else if (tier == LootTier::Town)
        cls = pickWeightedIndex({43, 20, 17,  9, 3, 5, 3}, random);
    else
        cls = pickWeightedIndex({36, 24, 12, 14, 2, 9, 3}, random);

    switch (cls) {
        case 0: { const auto& e = pickWeighted(kArTable, random); return {e.id, e.count}; }
        case 1: { const auto& e = pickWeighted(kSmgTable, random); return {e.id, e.count}; }
        case 2: {
            const auto& e = pickWeighted(tier == LootTier::Rural ? kDmrSrRural : kDmrSrHigh, random);
            return {e.id, e.count};
        }
        case 3: { const auto& e = pickWeighted(kShotgunTable, random); return {e.id, e.count}; }
        case 4: return {105002, 1}; // DP-28
        case 5: { const auto& e = pickWeighted(kPistolTable, random); return {e.id, e.count}; }
        default: { const auto& e = pickWeighted(kMeleeAndBowTable, random); return {e.id, e.count}; }
    }
}

inline int weaponAmmoStacks(int weaponId, std::mt19937& random) {
    const int subtype = weaponId / 1000;
    switch (subtype) {
        case 101: // AR: 1-2 stacks (30-60 rounds, mostly 60)
            return std::bernoulli_distribution(0.70)(random) ? 2 : 1;
        case 102: // SMG: 2 stacks (60 rounds) most of the time
            return std::bernoulli_distribution(0.80)(random) ? 2 : 1;
        case 103: // DMR / SR: 1-2 stacks (30-60 rounds)
            return std::bernoulli_distribution(0.45)(random) ? 2 : 1;
        case 104: // Shotgun: 1-2 stacks of 10 shells
            return std::bernoulli_distribution(0.75)(random) ? 2 : 1;
        case 105: // DP-28: 2 stacks (60 rounds of 7.62)
            return 2;
        case 106: // Pistols: 1 stack
            return 1;
        case 107: // Crossbow: 2 stacks of 5 bolts (10 bolts)
            return 2;
        default:
            return 0;
    }
}

inline std::pair<int, int> rollEquipment(LootTier tier, std::mt19937& random) {
    // Ground equipment has two levels in every loot tier.
    // 0 = Backpack (34%), 1 = Vest (34%), 2 = Helmet (32%)
    const int slot = pickWeightedIndex({34, 34, 32}, random);
    if (slot == 0) {
        const int lvl = tier == LootTier::Military ? pickWeightedIndex({26, 50}, random)
                      : tier == LootTier::Town     ? pickWeightedIndex({42, 45}, random)
                                                   : pickWeightedIndex({54, 38}, random);
        return {501001 + lvl, 1};
    }
    if (slot == 1) {
        const int lvl = tier == LootTier::Military ? pickWeightedIndex({25, 51}, random)
                      : tier == LootTier::Town     ? pickWeightedIndex({42, 46}, random)
                                                   : pickWeightedIndex({54, 39}, random);
        return {503001 + lvl, 1};
    }
    const int lvl = tier == LootTier::Military ? pickWeightedIndex({30, 60}, random)
                  : tier == LootTier::Town     ? pickWeightedIndex({46, 50}, random)
                                               : pickWeightedIndex({58, 40}, random);
    return {502001 + lvl, 1};
}

inline std::pair<int, int> rollMedical(LootTier tier, std::mt19937& random) {
    static constexpr std::array<WeightedEntry, 6> kMedRural{{
        {601004, 5, 26}, // Bandage x5
        {601005, 1, 24}, // First Aid Kit
        {601001, 1, 26}, // Energy Drink
        {601003, 1, 17}, // Painkiller
        {601006, 1,  4}, // Med Kit
        {601002, 1,  3}, // Adrenaline Syringe
    }};
    static constexpr std::array<WeightedEntry, 6> kMedTown{{
        {601004, 5, 22}, // Bandage x5
        {601005, 1, 27}, // First Aid Kit
        {601001, 1, 24}, // Energy Drink
        {601003, 1, 19}, // Painkiller
        {601006, 1,  5}, // Med Kit
        {601002, 1,  3}, // Adrenaline Syringe
    }};
    static constexpr std::array<WeightedEntry, 6> kMedMilitary{{
        {601004, 5, 16}, // Bandage x5
        {601005, 1, 30}, // First Aid Kit
        {601001, 1, 22}, // Energy Drink
        {601003, 1, 20}, // Painkiller
        {601006, 1,  7}, // Med Kit
        {601002, 1,  5}, // Adrenaline Syringe
    }};
    const auto& e = pickWeighted(
        tier == LootTier::Military ? kMedMilitary : (tier == LootTier::Town ? kMedTown : kMedRural),
        random);
    return {e.id, e.count};
}

inline std::pair<int, int> rollAttachment(LootTier tier, std::mt19937& random) {
    // Optics (34%), Magazines (24%), Muzzles (20%), Grips (13%), Stocks (9%)
    const int group = pickWeightedIndex({34, 24, 20, 13, 9}, random);
    if (group == 0) {
        static constexpr std::array<WeightedEntry, 6> kOpticsRural{{
            {203001, 1, 28}, // Red Dot
            {203002, 1, 22}, // Holo
            {203003, 1, 16}, // 2x
            {203014, 1, 14}, // 3x
            {203004, 1, 13}, // 4x
            {203015, 1,  7}, // 6x
        }};
        static constexpr std::array<WeightedEntry, 6> kOpticsTown{{
            {203001, 1, 24}, // Red Dot
            {203002, 1, 19}, // Holo
            {203003, 1, 14}, // 2x
            {203014, 1, 16}, // 3x
            {203004, 1, 17}, // 4x
            {203015, 1, 10}, // 6x
        }};
        static constexpr std::array<WeightedEntry, 6> kOpticsMilitary{{
            {203001, 1, 19}, // Red Dot
            {203002, 1, 14}, // Holo
            {203003, 1, 11}, // 2x
            {203014, 1, 16}, // 3x
            {203004, 1, 22}, // 4x
            {203015, 1, 18}, // 6x
        }};
        const auto& e = pickWeighted(
            tier == LootTier::Military ? kOpticsMilitary : (tier == LootTier::Town ? kOpticsTown : kOpticsRural),
            random);
        return {e.id, 1};
    }
    if (group == 1) {
        static constexpr std::array<WeightedEntry, 12> kMagsStandard{{
            {204011, 1, 22}, // AR/DMR Extended
            {204012, 1, 16}, // AR/DMR QuickDraw
            {204013, 1, 13}, // AR/DMR Ext.QuickDraw
            {204004, 1, 12}, // SMG Extended
            {204005, 1,  8}, // SMG QuickDraw
            {204006, 1,  6}, // SMG Ext.QuickDraw
            {204007, 1,  7}, // SR/DMR Extended
            {204008, 1,  5}, // SR/DMR QuickDraw
            {204009, 1,  5}, // SR/DMR Ext.QuickDraw
            {204014, 1,  3}, // Bullet Loops (Kar98k / SG)
            {204001, 1,  2}, // Handgun Extended
            {204003, 1,  1}, // Handgun Ext.QuickDraw
        }};
        static constexpr std::array<WeightedEntry, 10> kMagsMilitary{{
            {204011, 1, 23}, // AR/DMR Extended
            {204012, 1, 11}, // AR/DMR QuickDraw
            {204013, 1, 20}, // AR/DMR Ext.QuickDraw
            {204004, 1, 10}, // SMG Extended
            {204005, 1,  5}, // SMG QuickDraw
            {204006, 1,  7}, // SMG Ext.QuickDraw
            {204007, 1,  9}, // SR/DMR Extended
            {204008, 1,  4}, // SR/DMR QuickDraw
            {204009, 1,  8}, // SR/DMR Ext.QuickDraw
            {204014, 1,  3}, // Bullet Loops
        }};
        if (tier == LootTier::Military) {
            const auto& e = pickWeighted(kMagsMilitary, random);
            return {e.id, 1};
        }
        const auto& e = pickWeighted(kMagsStandard, random);
        return {e.id, 1};
    }
    if (group == 2) {
        static constexpr std::array<WeightedEntry, 12> kMuzzlesStandard{{
            {201009, 1, 18}, // AR/DMR Compensator
            {201010, 1, 18}, // AR/DMR Flash Hider
            {201011, 1, 10}, // AR/DMR Suppressor
            {201002, 1, 10}, // SMG Compensator
            {201004, 1, 10}, // SMG Flash Hider
            {201006, 1,  7}, // SMG Suppressor
            {201003, 1,  7}, // SR/DMR Compensator
            {201005, 1,  7}, // SR/DMR Flash Hider
            {201007, 1,  5}, // SR/DMR Suppressor
            {201001, 1,  4}, // SG Choke
            {201012, 1,  2}, // SG Duckbill
            {201008, 1,  2}, // Handgun Suppressor
        }};
        static constexpr std::array<WeightedEntry, 9> kMuzzlesMilitary{{
            {201009, 1, 21}, // AR/DMR Compensator
            {201010, 1, 14}, // AR/DMR Flash Hider
            {201011, 1, 16}, // AR/DMR Suppressor
            {201002, 1,  8}, // SMG Compensator
            {201004, 1,  6}, // SMG Flash Hider
            {201006, 1,  7}, // SMG Suppressor
            {201003, 1, 10}, // SR/DMR Compensator
            {201005, 1,  8}, // SR/DMR Flash Hider
            {201007, 1, 10}, // SR/DMR Suppressor
        }};
        if (tier == LootTier::Military) {
            const auto& e = pickWeighted(kMuzzlesMilitary, random);
            return {e.id, 1};
        }
        const auto& e = pickWeighted(kMuzzlesStandard, random);
        return {e.id, 1};
    }
    if (group == 3) {
        static constexpr std::array<WeightedEntry, 5> kGrips{{
            {202002, 1, 30}, // Vertical Foregrip
            {202001, 1, 22}, // Angled Foregrip
            {202005, 1, 20}, // Halfgrip
            {202006, 1, 15}, // Thumbgrip
            {202004, 1, 13}, // Lightweight Grip
        }};
        const auto& e = pickWeighted(kGrips, random);
        return {e.id, 1};
    }
    static constexpr std::array<WeightedEntry, 3> kStocks{{
        {205002, 1, 48}, // Tactical Stock (M416 / Vector / M16A4 / Mk47)
        {205003, 1, 36}, // Cheek Pad (SR / DMR)
        {205001, 1, 16}, // Folding Stock (UZI / Skorpion)
    }};
    const auto& e = pickWeighted(kStocks, random);
    return {e.id, 1};
}

inline std::pair<int, int> rollThrowable(std::mt19937& random) {
    // Ratios from the original Lite ItemSpawnData.csv (WThrowWeapon): Frag 5, Molotov 3, Smoke 2, Stun 2.
    static constexpr std::array<WeightedEntry, 4> kThrowables{{
        {602004, 1, 42}, // Frag Grenade
        {602003, 1, 25}, // Molotov Cocktail
        {602002, 1, 17}, // Smoke Grenade
        {602001, 1, 16}, // Stun Grenade
    }};
    const auto& e = pickWeighted(kThrowables, random);
    return {e.id, 1};
}

inline std::pair<int, int> rollLooseAmmo(std::mt19937& random) {
    static constexpr std::array<WeightedEntry, 5> kAmmo{{
        {303001, 30, 34}, // 5.56mm
        {302001, 30, 34}, // 7.62mm
        {301001, 30, 14}, // 9mm
        {305001, 30, 10}, // .45 ACP
        {304001, 10,  8}, // 12 Gauge
    }};
    const auto& e = pickWeighted(kAmmo, random);
    return {e.id, e.count};
}

inline std::pair<int, int> rollGroundSpotItem(LootTier tier, std::mt19937& random) {
    // Top-level category split (per 1000):
    // Weapons, Equipment, Medical/Boost, Attachments/Optics, Throwables, Loose Ammo, Gas Can
    // Throwables are ~2.5-3% of original Erangel world loot (Lite ItemSpawnData.csv:
    // WThrowWeapon 12 + ThrowWeapon 13 of ~1000 total category weight). Attachments dominate.
    int category = 0;
    if (tier == LootTier::Military)
        category = pickWeightedIndex({255, 155, 150, 345, 35, 55,  5}, random);
    else if (tier == LootTier::Town)
        category = pickWeightedIndex({235, 150, 160, 340, 30, 75, 10}, random);
    else
        category = pickWeightedIndex({215, 150, 165, 335, 25, 100, 10}, random);

    switch (category) {
        case 0: return rollWeapon(tier, random);
        case 1: return rollEquipment(tier, random);
        case 2: return rollMedical(tier, random);
        case 3: return rollAttachment(tier, random);
        case 4: return rollThrowable(random);
        case 5: return rollLooseAmmo(random);
        default: return {603001, 1}; // Gas Can
    }
}

// Place companion items (e.g. 1-2 ammo boxes beside a weapon) on the exact same
// surface without clipping through walls, dropping off containers/tables, or overlapping.
inline BattleRoyaleRound::Position placeAdjacentLoot(
    const MapData& map,
    const BotTerrain& surfaces,
    const MapSpot& base,
    bool baseOnTerrain,
    const std::vector<BattleRoyaleRound::Position>& occupied,
    float angleOffsetDeg) {
    static constexpr std::array<float, 8> kAnglesDeg{0.f, 90.f, -90.f, 45.f, -45.f, 135.f, -135.f, 180.f};
    static constexpr std::array<float, 2> kRadii{36.f, 26.f};

    for (const float radius : kRadii) {
        for (const float deltaDeg : kAnglesDeg) {
            const float rad = (base.yaw + angleOffsetDeg + deltaDeg) * 0.01745329252f;
            auto pos = base.location;
            pos.x += std::cos(rad) * radius;
            pos.y += std::sin(rad) * radius;
            if (!withinWorld(pos)) continue;

            bool tooClose = false;
            for (const auto& taken : occupied) {
                if (std::hypot(taken.x - pos.x, taken.y - pos.y) < 22.f) {
                    tooClose = true;
                    break;
                }
            }
            if (tooClose) continue;

            auto from = base.location, to = pos;
            from.z += 24.f;
            to.z += 24.f;
            if (surfaces.sweepThrowable(map, from, to, 11.f).hit) continue;

            const auto walk = surfaces.lootSurface(pos.x, pos.y, base.location.z - 14.f, base.location.z + 14.f);
            if (walk) {
                const float wz = *walk + kLootGroundClearance;
                if (std::abs(wz - base.location.z) <= 10.f) {
                    pos.z = wz;
                    return pos;
                }
                continue;
            }
            if (baseOnTerrain) {
                const auto ground = map.botGroundHeight(pos.x, pos.y);
                if (ground) {
                    const float gz = *ground + kLootTerrainClearance;
                    if (std::abs(gz - base.location.z) <= 14.f) {
                        pos.z = gz;
                        return pos;
                    }
                }
            }
        }
    }
    // Without a verified nearby surface, keep the ammo at the authored point.
    return base.location;
}

} // namespace detail

inline std::uint32_t populateGroundLoot(BattleRoyaleRound& round, const MapData& map,
                                       const BotTerrain& surfaces, const std::vector<MapSpot>& spots,
                                       std::mt19937& random) {
    std::uniform_real_distribution<float> jitterYaw(-25.f, 25.f);
    std::uint32_t id = 0;
    std::vector<BattleRoyaleRound::Position> clusterOccupied;
    clusterOccupied.reserve(4);

    for (const auto& spot : spots) {
        const LootTier tier = erangelLootTier(spot.location);
        const auto [item, count] = detail::rollGroundSpotItem(tier, random);
        const auto primaryYaw = compressedLootYaw(spot.yaw + jitterYaw(random));
        round.addLoot({++id, item, count, spot.location, -1.f, -1, -1, primaryYaw});

        const auto* weapon = training::rifle(item);
        const auto* ammo = weapon ? inventory::ammoDefinition(weapon->ammoId) : nullptr;
        if (!ammo) continue;

        const int stacks = detail::weaponAmmoStacks(item, random);
        if (stacks <= 0) continue;

        const bool baseHasWalk = surfaces.lootSurface(
            spot.location.x, spot.location.y, spot.location.z - 12.f, spot.location.z + 12.f).has_value();
        const auto baseGround = map.botGroundHeight(spot.location.x, spot.location.y);
        const bool baseOnTerrain = !baseHasWalk && baseGround &&
            std::abs((*baseGround + kLootTerrainClearance) - spot.location.z) <= 10.f;

        clusterOccupied.clear();
        clusterOccupied.push_back(spot.location);
        for (int s = 0; s < stacks; ++s) {
            const auto pos = detail::placeAdjacentLoot(
                map, surfaces, spot, baseOnTerrain, clusterOccupied, s == 0 ? 0.f : 90.f);
            clusterOccupied.push_back(pos);
            const auto ammoYaw = compressedLootYaw(spot.yaw + (s == 0 ? 15.f : -35.f) + jitterYaw(random));
            round.addLoot({++id, weapon->ammoId, ammo->stack, pos, -1.f, -1, -1, ammoYaw});
        }
    }
    return id;
}

} // namespace ogbg::game::erangel

#pragma once

namespace ogbg::game::ffa {

struct MeleeAttack {
    int skill;
    int item;
    int phase;
    int impactMs;
    int durationMs;
    float damage;
    float reach;
    float originHeight;
};

// Original starting and falling strike phases. The manager uses one-based
// phase indices on the wire. Skill IDs come from the original client input.
inline constexpr MeleeAttack kGroundMelee[]{
    {4, 0,      3, 85,  500, 18.f, 160.f, 48.f},
    {5, 108001, 2, 370, 800, 60.f, 170.f, 45.f},
    {6, 108002, 2, 370, 800, 60.f, 170.f, 45.f},
    {7, 108004, 2, 370, 800, 80.f, 170.f, 45.f},
    {8, 108003, 2, 370, 800, 60.f, 170.f, 45.f},
};

inline constexpr MeleeAttack kAirMelee[]{
    {4, 0,      2, 410, 850, 38.f, 165.f, 48.f},
    {5, 108001, 5, 300, 800, 60.f, 175.f, 45.f},
    {6, 108002, 5, 300, 800, 60.f, 175.f, 45.f},
    {7, 108004, 5, 300, 800, 80.f, 175.f, 45.f},
    {8, 108003, 5, 300, 800, 60.f, 175.f, 45.f},
};

inline const MeleeAttack* meleeAttack(int skill, int activeItem, bool airborne) {
    const auto& attacks = airborne ? kAirMelee : kGroundMelee;
    for (const auto& attack : attacks) {
        if (attack.skill == skill && attack.item == activeItem) return &attack;
    }
    return nullptr;
}

}  // namespace ogbg::game::ffa

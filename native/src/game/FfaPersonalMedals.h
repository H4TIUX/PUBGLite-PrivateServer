#pragma once

namespace ogbg::game::ffa {
// The stock client's EPersonalMedalType values.
enum class PersonalMedal {
    None = 0,
    FirstKill = 1,
    LastKill = 2,
    KillVeteran = 3,
    KillAce = 4,
    KillSlaughterer = 5,
    Kill = 6,
    DoubleKill = 7,
    TripleKill = 8,
    QuadraKill = 9,
    PentaKill = 10,
    Murderer = 11,
    Veteran = 12,
    Ace = 13,
    Slaughterer = 14,
    HeadShot = 15,
    BombDeath = 16,
    DestroyArmor = 17,
    DestroyHelmet = 18,
    KillWithMeleeWeapon = 19,
    Assist = 20,
};

// Periverka FFA awards promotions in a single life within its 20-kill round.
constexpr unsigned kVeteranStreak = 5;
constexpr unsigned kAceStreak = 10;
constexpr unsigned kSlaughtererStreak = 15;

constexpr PersonalMedal promotionMedal(unsigned streak) {
    switch (streak) {
    case kVeteranStreak: return PersonalMedal::Veteran;
    case kAceStreak: return PersonalMedal::Ace;
    case kSlaughtererStreak: return PersonalMedal::Slaughterer;
    default: return PersonalMedal::None;
    }
}

constexpr PersonalMedal shutdownMedal(unsigned streak) {
    if (streak >= kSlaughtererStreak) return PersonalMedal::KillSlaughterer;
    if (streak >= kAceStreak) return PersonalMedal::KillAce;
    if (streak >= kVeteranStreak) return PersonalMedal::KillVeteran;
    return PersonalMedal::None;
}
}

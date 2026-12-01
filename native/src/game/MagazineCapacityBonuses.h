#pragma once

// Generated from original local Lite weapon blueprint values.
// Conflicting base capacities and missing values remain unresolved.
namespace ogbg::game::training {
inline int weaponExtendedMagazineBonus(int itemId){
    switch(itemId){
        case 101001: return 10; // bp_rifle_akm
        case 101002: return 10; // bp_rifle_m16a4
        case 101003: return 10; // bp_rifle_scar
        case 101004: return 10; // bp_rifle_m416
        case 101005: return 10; // bp_rifle_groza
        case 101006: return 10; // bp_rifle_aug
        case 101007: return 10; // bp_rifle_qbz
        case 101008: return 10; // bp_rifle_m762
        case 101009: return 10; // bp_rifle_mk47
        case 101010: return 10; // bp_rifle_g36c
        case 102001: return 10; // bp_machinegun_uzi
        case 102002: return 10; // bp_machinegun_ump9
        case 102003: return 14; // bp_machinegun_vector
        case 102004: return 20; // bp_machinegun_tommygun
        case 103001: return 0; // bp_sniper_kar98k
        case 103002: return 2; // bp_sniper_m24
        case 103003: return 2; // bp_sniper_awm
        case 103004: return 10; // bp_sniper_sks
        case 103005: return 10; // bp_sniper_vss
        case 103006: return 10; // bp_sniper_mini14
        case 103007: return 10; // bp_sniper_mk14
        case 103008: return 0; // bp_sniper_win94
        case 103009: return 10; // bp_sniper_slr
        case 103010: return 10; // bp_sniper_qbu
        case 104001: return 0; // bp_shotgun_s686
        case 104002: return 0; // bp_shotgun_s1897
        case 104003: return 3; // bp_shotgun_s12k
        case 105001: return 0; // bp_other_m249
        case 105002: return 0; // bp_other_dp28
        case 106001: return 5; // bp_pistol_p92
        case 106002: return 5; // bp_pistol_p1911
        case 106003: return 0; // bp_pistol_r1895
        case 106004: return 8; // bp_pistol_p18c
        case 106006: return 0; // bp_shotgun_sawedoff
        case 106009: return 20; // bp_pistol_skorpion
        case 107001: return 0; // bp_other_crossbow
        default: return -1;
    }
}
}

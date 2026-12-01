#pragma once

// Generated from local Lite weapon entity blueprints and overrides.
// Zero means the original value was not available in these assets.
namespace ogbg::game::training {
inline float weaponReloadDuration(int itemId,bool tactical){
    switch(itemId){
        case 101001: return tactical ? 2.33299994f : 3.0f; // bp_rifle_akm
        case 101002: return tactical ? 1.89999998f : 2.26699996f; // bp_rifle_m16a4
        case 101003: return tactical ? 1.89999998f : 2.26600003f; // bp_rifle_scar
        case 101004: return tactical ? 1.89999998f : 2.26600003f; // bp_rifle_m416
        case 101005: return tactical ? 2.16659999f : 2.83330011f; // bp_rifle_groza
        case 101006: return tactical ? 3.0f : 3.66599989f; // bp_rifle_aug
        case 101007: return tactical ? 3.0f : 3.66000009f; // bp_rifle_qbz
        case 101008: return tactical ? 2.25f : 2.9000001f; // bp_rifle_m762
        case 101009: return tactical ? 2.25f : 2.9000001f; // bp_rifle_mk47
        case 101010: return tactical ? 1.89999998f : 2.26600003f; // bp_rifle_g36c
        case 102001: return tactical ? 2.5f : 3.0999999f; // bp_machinegun_uzi
        case 102002: return tactical ? 2.599999905f : 3.160000086f; // bp_machinegun_ump9
        case 102003: return tactical ? 2.099999905f : 2.200000048f; // bp_machinegun_vector
        case 102004: return tactical ? 2.8499999f : 3.45000005f; // bp_machinegun_tommygun
        case 103001: return tactical ? 1.0f : 4.0f; // bp_sniper_kar98k (empty = stripper clip)
        case 103002: return tactical ? 1.79999995f : 4.19999981f; // bp_sniper_m24
        case 103003: return tactical ? 2.67000008f : 4.5999999f; // bp_sniper_awm
        case 103004: return tactical ? 2.9000001f : 2.9000001f; // bp_sniper_sks
        case 103005: return tactical ? 2.28999996f : 3.0f; // bp_sniper_vss
        case 103006: return tactical ? 2.70000005f : 3.5999999f; // bp_sniper_mini14
        case 103007: return tactical ? 2.78299999f : 3.70000005f; // bp_sniper_mk14
        case 103008: return tactical ? 1.0f : 4.0f; // bp_sniper_win94
        case 103009: return tactical ? 2.78299999f : 3.68300009f; // bp_sniper_slr
        case 103010: return tactical ? 2.25f : 3.0f; // bp_sniper_qbu
        case 104001: return tactical ? 3.0f : 3.0f; // bp_shotgun_s686 (break-action 2 barrels)
        case 104002: return tactical ? 2.5f : 4.210000038f; // bp_shotgun_s1897
        case 104003: return tactical ? 2.4000001f : 3.0f; // bp_shotgun_s12k
        case 105001: return tactical ? 7.0999999f : 8.19999981f; // bp_other_m249
        case 105002: return tactical ? 4.5f : 5.5f; // bp_other_dp28
        case 106001: return tactical ? 1.73300004f : 2.0f; // bp_pistol_p92
        case 106002: return tactical ? 1.73329997f : 2.0f; // bp_pistol_p1911
        case 106003: return tactical ? 3.0f : 6.25f; // bp_pistol_r1895
        case 106004: return tactical ? 1.73300004f : 2.0f; // bp_pistol_p18c
        case 106005: return tactical ? 3.29999995f : 3.29999995f; // bp_pistol_r45
        case 106006: return tactical ? 4.0f : 4.0f; // bp_shotgun_sawedoff (break-action 2 barrels)
        case 106009: return tactical ? 1.733000040f : 2.0f; // bp_pistol_skorpion
        case 107001: return tactical ? 5.4000001f : 4.5f; // bp_other_crossbow
        default: return 0.0f;
    }
}
}

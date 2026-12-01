#pragma once

// Generated from installed Lite weapon blueprints.
namespace ogbg::game::training {
struct ShellReloadDurations { float start; float loop; };
inline ShellReloadDurations shellReloadDurations(int itemId, int currentClip = 1){
    switch(itemId){
        case 104002: return {1.468000054f, 0.714999974f}; // bp_shotgun_s1897
        case 103008: return {1.286999941f, 0.736000001f}; // bp_sniper_win94
        case 106003: return {1.0f, 0.75f};                // bp_pistol_r1895
        case 103001: return currentClip > 0 ? ShellReloadDurations{2.440000057f, 0.75f} : ShellReloadDurations{0.0f, 0.0f}; // Kar98k: shell-by-shell when tactical, stripper clip when empty
        default: return {0.0f, 0.0f};
    }
}
}

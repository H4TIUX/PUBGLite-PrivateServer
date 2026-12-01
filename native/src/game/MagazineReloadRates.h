#pragma once

// Generated from local PUBG Lite 1.4.2 magazine attachment assets.
// Zero means no explicit reload play rate was found.
namespace ogbg::game::training {
inline float magazineReloadPlayRate(int itemId){
    switch(itemId){
        case 204002: return 1.29999995f; // Item_Attach_Weapon_Magazine_QuickDraw_Small_LPC
        case 204003: return 1.29999995f; // Item_Attach_Weapon_Magazine_ExtendedQuickDraw_Small_LPC
        case 204005: return 1.29999995f; // Item_Attach_Weapon_Magazine_QuickDraw_Medium_LPC
        case 204006: return 1.29999995f; // Item_Attach_Weapon_Magazine_ExtendedQuickDraw_Medium_LPC
        case 204008: return 1.29999995f; // Item_Attach_Weapon_Magazine_QuickDraw_SniperRifle_LPC
        case 204009: return 1.29999995f; // Item_Attach_Weapon_Magazine_ExtendedQuickDraw_SniperRifle_LPC
        case 204012: return 1.29999995f; // Item_Attach_Weapon_Magazine_QuickDraw_Large_LPC
        case 204013: return 1.29999995f; // Item_Attach_Weapon_Magazine_ExtendedQuickDraw_Large_LPC
        default: return 0.0f;
    }
}
}

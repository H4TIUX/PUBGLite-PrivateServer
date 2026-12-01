#pragma once

// Generated from the installed Lite LuaCSV/Item.csv.
// Zero means the item has no known armor durability.
namespace ogbg::game::training {
inline int equipmentMaxDurability(int itemId){
    switch(itemId){
        case 502001: return 80;
        case 502002: return 150;
        case 502003: return 230;
        case 503001: return 200;
        case 503002: return 220;
        case 503003: return 250;
        default: return 0;
    }
}
}

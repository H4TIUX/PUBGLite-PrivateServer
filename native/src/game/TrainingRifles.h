#pragma once

#include <cstdint>
#include <cstdlib>
#include <string>
#include "game/WeaponReloadDurations.h"
#include "game/WeaponShotIntervals.h"

namespace ogbg::game::training {
inline int weaponShotBudget(int itemId,float elapsedSeconds){
    const float configured=weaponShotInterval(itemId);
    const float interval=configured>0.0f?configured:0.075f;
    return static_cast<int>((elapsedSeconds>0.0f?elapsedSeconds:0.0f)/interval)+2;
}
struct Rifle {
    int itemId;
    int ammoId;
    const char* package;
    const char* archetype;
    const char* actor;
    const char* label;
    std::uint32_t checksum;
    int capacity;
    int fireModes=-1;
    int stateModulus=32;
};

inline const Rifle* rifle(int id) {
    static const Rifle entries[] = {
        {101001,302001,"/Game/LitePC/Weapon/MainWeapon/Rifle/AKM/BP_Rifle_AKM_LPC","Default__BP_Rifle_AKM_LPC_C","Training_AKM","AKM",0,30},
        {101002,303001,"/Game/LitePC/Weapon/MainWeapon/Rifle/M16A4/BP_Rifle_M16A4_LPC","Default__BP_Rifle_M16A4_LPC_C","Training_M16A4","M16A4",0,30},
        {101003,303001,"/Game/LitePC/Weapon/MainWeapon/Rifle/SCAR-L/BP_Rifle_SCAR_LPC","Default__BP_Rifle_SCAR_LPC_C","Training_SCAR","SCAR-L",0,30},
        {101004,303001,"/Game/LitePC/Weapon/MainWeapon/Rifle/M416/BP_Rifle_M416_LPC","Default__BP_Rifle_M416_LPC_C","Training_M416","M416",1217112699u,30,5},
        {101005,302001,"/Game/LitePC/Weapon/MainWeapon/Rifle/Groza/BP_Rifle_Groza_LPC","Default__BP_Rifle_Groza_LPC_C","Training_Groza","Groza",0,30},
        {101006,303001,"/Game/LitePC/Weapon/MainWeapon/Rifle/AUG/BP_Rifle_AUG_LPC","Default__BP_Rifle_AUG_LPC_C","Training_AUG","AUG",0,30},
        {101007,303001,"/Game/LitePC/Weapon/MainWeapon/Rifle/QBZ/BP_Rifle_QBZ_LPC","Default__BP_Rifle_QBZ_LPC_C","Training_QBZ","QBZ",0,30},
        {101008,302001,"/Game/LitePC/Weapon/MainWeapon/Rifle/M762/BP_Rifle_M762_LPC","Default__BP_Rifle_M762_LPC_C","Training_M762","Beryl M762",0,30},
        {101009,302001,"/Game/LitePC/Weapon/MainWeapon/Rifle/MK47/BP_Rifle_Mk47_LPC","Default__BP_Rifle_Mk47_LPC_C","Training_Mk47","Mk47 Mutant",0,20},
        {101010,303001,"/Game/LitePC/Weapon/MainWeapon/Rifle/G36C/BP_Rifle_G36C_LPC","Default__BP_Rifle_G36C_LPC_C","Training_G36C","G36C",0,30},
        {102001,301001,"/Game/LitePC/Weapon/MainWeapon/MachineGun/Uzi/BP_MachineGun_Uzi_LPC","Default__BP_MachineGun_Uzi_LPC_C","Training_Uzi","Micro UZI",0,25},
        {102002,305001,"/Game/LitePC/Weapon/MainWeapon/MachineGun/UMP/BP_MachineGun_UMP_LPC","Default__BP_MachineGun_UMP_LPC_C","Training_UMP","UMP45",0,25},
        {102003,301001,"/Game/LitePC/Weapon/MainWeapon/MachineGun/Vector/BP_MachineGun_Vector_LPC","Default__BP_MachineGun_Vector_LPC_C","Training_Vector","Vector",0,19},
        {102004,305001,"/Game/LitePC/Weapon/MainWeapon/MachineGun/TommyGun/BP_MachineGun_TommyGun_LPC","Default__BP_MachineGun_TommyGun_LPC_C","Training_TommyGun","Tommy Gun",0,30},
        {103001,302001,"/Game/LitePC/Weapon/MainWeapon/Sniper/Kar98K/BP_Sniper_Kar98k_LPC","Default__BP_Sniper_Kar98k_LPC_C","Training_Kar98k","Kar98K",0,5},
        {103002,302001,"/Game/LitePC/Weapon/MainWeapon/Sniper/M24/BP_Sniper_M24_LPC","Default__BP_Sniper_M24_LPC_C","Training_M24","M24",0,5},
        {103003,306001,"/Game/LitePC/Weapon/MainWeapon/Sniper/AWM/BP_Sniper_AWM_LPC","Default__BP_Sniper_AWM_LPC_C","Training_AWM","AWM",0,5},
        {103004,302001,"/Game/LitePC/Weapon/MainWeapon/Sniper/SKS/BP_Sniper_SKS_LPC","Default__BP_Sniper_SKS_LPC_C","Training_SKS","SKS",0,10},
        {103005,301001,"/Game/LitePC/Weapon/MainWeapon/Sniper/VSS/BP_Sniper_VSS_LPC","Default__BP_Sniper_VSS_LPC_C","Training_VSS","VSS",0,10},
        {103006,303001,"/Game/LitePC/Weapon/MainWeapon/Sniper/Mini14/BP_Sniper_Mini14_LPC","Default__BP_Sniper_Mini14_LPC_C","Training_Mini14","Mini14",0,20},
        {103007,302001,"/Game/LitePC/Weapon/MainWeapon/Sniper/Mk14EBR/BP_Sniper_Mk14_LPC","Default__BP_Sniper_Mk14_LPC_C","Training_Mk14","Mk14",0,10},
        {103008,305001,"/Game/LitePC/Weapon/MainWeapon/Sniper/Win94/BP_Sniper_Win94_LPC","Default__BP_Sniper_Win94_LPC_C","Training_Win94","Win94",0,8},
        {103009,302001,"/Game/LitePC/Weapon/MainWeapon/Sniper/SLR/BP_Sniper_SLR_LPC","Default__BP_Sniper_SLR_LPC_C","Training_SLR","SLR",0,10},
        {103010,303001,"/Game/LitePC/Weapon/MainWeapon/Sniper/QBU/BP_Sniper_QBU_LPC","Default__BP_Sniper_QBU_LPC_C","Training_QBU","QBU",0,10},
        {104001,304001,"/Game/LitePC/Weapon/MainWeapon/ShotGun/S686/BP_ShotGun_S686_LPC","Default__BP_ShotGun_S686_LPC_C","Training_S686","S686",0,2},
        {104002,304001,"/Game/LitePC/Weapon/MainWeapon/ShotGun/S1897/BP_ShotGun_S1897_LPC","Default__BP_ShotGun_S1897_LPC_C","Training_S1897","S1897",0,5},
        {104003,304001,"/Game/LitePC/Weapon/MainWeapon/ShotGun/S12K/BP_ShotGun_S12K_LPC","Default__BP_ShotGun_S12K_LPC_C","Training_S12K","S12K",0,5},
        {105001,303001,"/Game/LitePC/Weapon/MainWeapon/Other/M249/BP_Other_M249_LPC","Default__BP_Other_M249_LPC_C","Training_M249","M249",0,100},
        {105002,302001,"/Game/LitePC/Weapon/MainWeapon/Other/DP28/BP_Other_DP28_LPC","Default__BP_Other_DP28_LPC_C","Training_DP28","DP-28",0,47},
        {106001,301001,"/Game/LitePC/Weapon/MainWeapon/Pistol/P92/BP_Pistol_P92_LPC","Default__BP_Pistol_P92_LPC_C","Training_P92","P92",0,15},
        {106002,305001,"/Game/LitePC/Weapon/MainWeapon/Pistol/P1911/BP_Pistol_P1911_LPC","Default__BP_Pistol_P1911_LPC_C","Training_P1911","P1911",0,7},
        {106003,302001,"/Game/LitePC/Weapon/MainWeapon/Pistol/R1895/BP_Pistol_R1895_LPC","Default__BP_Pistol_R1895_LPC_C","Training_R1895","R1895",0,7},
        {106004,301001,"/Game/LitePC/Weapon/MainWeapon/Pistol/P18C/BP_Pistol_P18C_LPC","Default__BP_Pistol_P18C_LPC_C","Training_P18C","P18C",0,17},
        {106005,305001,"/Game/LitePC/Weapon/MainWeapon/Pistol/R45/BP_Pistol_R45_LPC","Default__BP_Pistol_R45_LPC_C","Training_R45","R45",0,6},
        {106006,304001,"/Game/LitePC/Weapon/MainWeapon/Pistol/SawedOff/BP_ShotGun_SawedOff_LPC","Default__BP_ShotGun_SawedOff_LPC_C","Training_SawedOff","Sawed-Off",0,2},
        {106009,301001,"/Game/LitePC/Weapon/MainWeapon/Pistol/Skorpion/BP_Pistol_Skorpion_LPC","Default__BP_Pistol_Skorpion_LPC_C","Training_Skorpion","Skorpion",0,20},
        {107001,307001,"/Game/LitePC/Weapon/MainWeapon/Other/CrossBow/BP_Other_CrossBow_LPC","Default__BP_Other_CrossBow_LPC_C","Training_CrossBow","Crossbow",0,1},
        {108001,0,"/Game/Arts_PlayerBluePrints/Weapon/MeleeWeapon/Machete/BP_WEP_Machete","Default__BP_WEP_Machete_C","Training_Machete","Machete",0,0,-1,0},
        {108002,0,"/Game/Arts_PlayerBluePrints/Weapon/MeleeWeapon/Cowbar/BP_WEP_Cowbar","Default__BP_WEP_Cowbar_C","Training_Cowbar","Crowbar",0,0,-1,0},
        {108003,0,"/Game/Arts_PlayerBluePrints/Weapon/MeleeWeapon/Sickle/BP_WEP_Sickle","Default__BP_WEP_Sickle_C","Training_Sickle","Sickle",0,0,-1,0},
        {108004,0,"/Game/Arts_PlayerBluePrints/Weapon/MeleeWeapon/Pan/BP_WEP_Pan","Default__BP_WEP_Pan_C","Training_Pan","Pan",0,0,-1,0},
    };
    for (const auto& entry : entries) if (entry.itemId == id) return &entry;
    return nullptr;
}

inline bool boltActionSniper(int itemId) {
    return itemId == 103001 || itemId == 103002 || itemId == 103003 || itemId == 103008;
}

// EGunFireMode bitmask: OneBulletBursting=1, MultiBulletsBursting=2, Auto=4.
inline int defaultFireModes(int id){
    switch(id){
        case 101002: case 101009: return 3; // M16A4, Mk47: single+burst
        case 101008: case 102002: case 102003: return 7; // Beryl M762, UMP45, Vector: single+burst+auto
        case 105001: case 105002: return 4; // M249, DP-28: auto
        case 103001: case 103002: case 103003: case 103004:
        case 103006: case 103008: case 103009: case 103010:
        case 104001: case 104002: case 104003: case 107001:
        case 106001: case 106002: case 106003: case 106005: case 106006: return 1;
        case 108001: case 108002: case 108003: case 108004: return -1;
        default: return 5; // single+auto (ARs except M16A4/Mk47/M762, Uzi, TommyGun, VSS, Mk14, P18C, Skorpion)
    }
}
// Highest available mode (Auto > Burst > Single), as a freshly picked-up gun starts in PUBG.
inline int initialFireMode(int modes){return modes&4?4:modes&2?2:1;}
inline bool validFireMode(const Rifle* weapon,int mode){
    if(!weapon||!weapon->ammoId||(mode!=1&&mode!=2&&mode!=4))return false;
    const int allowed=weapon->fireModes>=0?weapon->fireModes:defaultFireModes(weapon->itemId);
    return (allowed&mode)!=0;
}
// Unspecified state denotes a newly spawned world weapon. Player drops keep
// their saved magazine and mode; invalid saved values are never normalized.
inline bool resolveGroundWeaponState(const Rifle* weapon,int& magazine,int& fireMode){
    if(!weapon)return false;
    int clip=magazine,mode=fireMode;
    if(clip==-1&&mode==-1){clip=0;mode=weapon->ammoId?initialFireMode(weapon->fireModes>=0?weapon->fireModes:defaultFireModes(weapon->itemId)):-1;}
    if(clip<0||clip>weapon->capacity||(weapon->ammoId&&!validFireMode(weapon,mode)))return false;
    magazine=clip;fireMode=mode;return true;
}
inline std::string weaponPickupPackage(const Rifle& weapon){
    std::string path=weapon.package;
    if(weapon.itemId==103007)return "/Game/LitePC/Weapon/MainWeapon/Sniper/Mk14EBR/BP_WEP_Mk14_Pickup_LPC";
    if(weapon.ammoId==0)return path+"_Pickup";
    path.replace(path.size()-4,4,weapon.itemId==101009?"_Wrapper_Lpc":"_Wrapper_LPC");
    return path;
}
inline bool pickupEnabled(const Rifle* weapon) {
    return weapon && std::getenv("LITE_CPP_TEST_PICKUP_M416");
}
inline bool ammunitionEnabled(const Rifle* weapon) {
    return pickupEnabled(weapon) && weapon->ammoId != 0 && std::getenv("LITE_CPP_TEST_AMMO");
}
}

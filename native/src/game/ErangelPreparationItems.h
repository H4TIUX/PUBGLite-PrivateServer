#pragma once

#include "game/TrainingItemCatalog.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace ogbg::game::erangel {

struct PreparationItem {
    training::MapItem item;
    std::array<float, 3> position;
};

struct PreparationWeapon {
    int itemId;
    const char* shotSound;
};

inline constexpr PreparationWeapon kPreparationWeapons[]{
    {102004, "Weapon_Thompson_Fire_LongTail"},
    {104003, "Weapon_Saiga12_Fire_LongTail"},
    {103006, "Weapon_Mini14_Fire_LongTail"},
    {101005, "Weapon_Groza_Fire_LongTail"},
    {101006, "Weapon_AUG_Fire_LongTail"},
};

inline const char* preparationShotSound(int itemId) {
    const auto found = std::find_if(std::begin(kPreparationWeapons), std::end(kPreparationWeapons),
        [=](const PreparationWeapon& weapon) { return weapon.itemId == itemId; });
    return found == std::end(kPreparationWeapons) ? nullptr : found->shotSound;
}

// Static pickup actors placed in PUBG_Forest_shooting_range in the Lite map.
inline constexpr PreparationItem kPreparationItems[] = {
    {{"BP_Ammo_300Magnum_Pickup_92", 306001, 10, 3}, {798192.44f, 15688.25f, 512.18f}},
    {{"BP_Ammo_556mm_Pickup10", 303001, 30, 3}, {798636.25f, 16327.51f, 512.19f}},
    {{"BP_Ammo_556mm_Pickup11", 303001, 30, 3}, {798685.50f, 16482.13f, 512.19f}},
    {{"BP_Ammo_556mm_Pickup12", 303001, 30, 3}, {798721.50f, 16459.90f, 512.19f}},
    {{"BP_Ammo_556mm_Pickup13", 303001, 30, 3}, {797083.94f, 13924.55f, 512.18f}},
    {{"BP_Ammo_556mm_Pickup14", 303001, 30, 3}, {797054.38f, 13942.48f, 512.18f}},
    {{"BP_Ammo_556mm_Pickup2", 303001, 30, 3}, {797835.69f, 15100.54f, 512.18f}},
    {{"BP_Ammo_556mm_Pickup4", 303001, 30, 3}, {797806.12f, 15118.48f, 512.18f}},
    {{"BP_Ammo_556mm_Pickup6", 303001, 30, 3}, {798727.19f, 16551.96f, 512.19f}},
    {{"BP_Ammo_556mm_Pickup7", 303001, 30, 3}, {798639.06f, 16415.13f, 512.19f}},
    {{"BP_Ammo_556mm_Pickup8", 303001, 30, 3}, {798675.06f, 16392.90f, 512.19f}},
    {{"BP_Ammo_556mm_Pickup9", 303001, 30, 3}, {798600.25f, 16349.75f, 512.19f}},
    {{"BP_Ammo_556mm_Pickup_63", 303001, 30, 3}, {798763.19f, 16529.73f, 512.19f}},
    {{"BP_Ammo_762mm_Pickup10", 302001, 30, 3}, {797762.62f, 14992.01f, 512.19f}},
    {{"BP_Ammo_762mm_Pickup11", 302001, 30, 3}, {797735.31f, 15010.17f, 512.19f}},
    {{"BP_Ammo_762mm_Pickup12", 302001, 30, 3}, {797732.44f, 14946.63f, 512.19f}},
    {{"BP_Ammo_762mm_Pickup13", 302001, 30, 3}, {797705.12f, 14964.79f, 512.19f}},
    {{"BP_Ammo_762mm_Pickup14", 302001, 30, 3}, {797698.69f, 14893.63f, 512.19f}},
    {{"BP_Ammo_762mm_Pickup15", 302001, 30, 3}, {797671.38f, 14911.79f, 512.19f}},
    {{"BP_Ammo_762mm_Pickup16", 302001, 30, 3}, {798454.50f, 16056.15f, 512.18f}},
    {{"BP_Ammo_762mm_Pickup17", 302001, 30, 3}, {798426.81f, 16073.90f, 512.18f}},
    {{"BP_Ammo_762mm_Pickup18", 302001, 30, 3}, {798590.38f, 16257.63f, 512.18f}},
    {{"BP_Ammo_762mm_Pickup19", 302001, 30, 3}, {798562.69f, 16275.38f, 512.18f}},
    {{"BP_Ammo_762mm_Pickup2", 302001, 30, 3}, {798264.00f, 15774.24f, 512.18f}},
    {{"BP_Ammo_762mm_Pickup20", 302001, 30, 3}, {797122.44f, 13987.98f, 512.18f}},
    {{"BP_Ammo_762mm_Pickup21", 302001, 30, 3}, {797095.12f, 14006.14f, 512.18f}},
    {{"BP_Ammo_762mm_Pickup22", 302001, 30, 3}, {798492.25f, 16115.17f, 512.18f}},
    {{"BP_Ammo_762mm_Pickup23", 302001, 30, 3}, {798464.56f, 16132.92f, 512.18f}},
    {{"BP_Ammo_762mm_Pickup24", 302001, 30, 3}, {798547.88f, 16207.91f, 512.18f}},
    {{"BP_Ammo_762mm_Pickup25", 302001, 30, 3}, {798520.19f, 16225.66f, 512.18f}},
    {{"BP_Ammo_762mm_Pickup4", 302001, 30, 3}, {798236.31f, 15791.99f, 512.18f}},
    {{"BP_Ammo_762mm_Pickup6", 302001, 30, 3}, {798321.12f, 15861.33f, 512.19f}},
    {{"BP_Ammo_762mm_Pickup7", 302001, 30, 3}, {798293.44f, 15879.08f, 512.19f}},
    {{"BP_Ammo_762mm_Pickup8", 302001, 30, 3}, {798084.31f, 15497.04f, 512.19f}},
    {{"BP_Ammo_762mm_Pickup9", 302001, 30, 3}, {798057.00f, 15515.20f, 512.19f}},
    {{"BP_Ammo_Bolt_Pickup2", 307001, 5, 3}, {796899.44f, 13654.83f, 512.19f}},
    {{"BP_Ammo_Bolt_Pickup_97", 307001, 5, 3}, {796911.81f, 13676.86f, 512.19f}},
    {{"BP_DJ_Large_E_Pickup_54", 204011, 1, 2}, {797793.12f, 16162.29f, 512.19f}},
    {{"BP_DJ_Large_EQ_Pickup_79", 204013, 1, 2}, {797753.38f, 16186.34f, 512.19f}},
    {{"BP_DJ_Large_Q_Pickup_97", 204012, 1, 2}, {797712.56f, 16208.91f, 512.19f}},
    {{"BP_DJ_Mid_E_Pickup_44", 204004, 1, 2}, {797732.31f, 16232.48f, 512.19f}},
    {{"BP_DJ_Mid_EQ_Pickup_52", 204006, 1, 2}, {797809.75f, 16184.33f, 512.19f}},
    {{"BP_DJ_Mid_Q_Pickup_176", 204005, 1, 2}, {797767.12f, 16208.68f, 512.19f}},
    {{"BP_DJ_Sniper_E_Pickup_80", 204007, 1, 2}, {797825.75f, 16205.60f, 512.19f}},
    {{"BP_DJ_Sniper_EQ_Pickup_83", 204009, 1, 2}, {797782.44f, 16232.82f, 512.19f}},
    {{"BP_DJ_Sniper_Q_Pickup_86", 204008, 1, 2}, {797741.88f, 16257.43f, 512.19f}},
    {{"BP_MachineGun_TommyGun_Wrapper_LPC_266", 102004, 1, 1}, {797340.19f, 14364.16f, 512.18f}},
    {{"BP_MachineGun_UMP9_Wrapper_LPC_304", 102002, 1, 1}, {797258.56f, 14236.43f, 512.18f}},
    {{"BP_MachineGun_Uzi_Wrapper_LPC_157", 102001, 1, 1}, {797216.06f, 14174.23f, 511.68f}},
    {{"BP_MachineGun_Vector_Wrapper_LPC_128", 102003, 1, 1}, {797307.69f, 14306.44f, 512.18f}},
    {{"BP_MZJ_2X_Pickup_76", 203003, 1, 2}, {797465.25f, 15766.99f, 512.18f}},
    {{"BP_MZJ_3X_Pickup_70", 203014, 1, 2}, {797446.44f, 15739.71f, 509.90f}},
    {{"BP_MZJ_4X_Pickup2", 203004, 1, 2}, {797494.44f, 15747.95f, 512.19f}},
    {{"BP_MZJ_4X_Pickup_97", 203004, 1, 2}, {797477.25f, 15720.82f, 512.19f}},
    {{"BP_MZJ_6X_Pickup_299", 203015, 1, 2}, {797503.81f, 15701.00f, 509.50f}},
    {{"BP_MZJ_8X_Pickup_89", 203005, 1, 2}, {797525.88f, 15734.32f, 512.19f}},
    {{"BP_MZJ_HD_Pickup_92", 203001, 1, 2}, {797433.69f, 15785.00f, 509.81f}},
    {{"BP_MZJ_QX_Pickup_40", 203002, 1, 2}, {797411.31f, 15749.75f, 509.81f}},
    {{"BP_Other_CrossBow_Wrapper_102", 107001, 1, 1}, {796856.19f, 13633.84f, 512.19f}},
    {{"BP_Other_DP28_Wrapper_LPC_155", 105002, 1, 1}, {797074.19f, 13989.02f, 512.15f}},
    {{"BP_Other_M249_Wrapper_LPC_281", 105001, 1, 1}, {797044.88f, 13917.28f, 512.18f}},
    {{"BP_Pistol_P18C_Wrapper_LPC_83", 106004, 1, 1}, {797942.69f, 15325.56f, 510.55f}},
    {{"BP_Pistol_P1911_Wrapper_LPC_87", 106002, 1, 1}, {798018.19f, 15439.55f, 510.76f}},
    {{"BP_Pistol_P92_Wrapper_LPC_29", 106001, 1, 1}, {797980.31f, 15377.13f, 511.07f}},
    {{"BP_Pistol_R1895_Wrapper_LPC_43", 106003, 1, 1}, {798053.06f, 15488.77f, 509.96f}},
    {{"BP_Pistol_Skorpion_Wrapper_LPC_412", 106009, 1, 1}, {797910.00f, 15260.00f, 510.00f}},
    {{"BP_QK_Choke_Pickup_52", 201001, 1, 2}, {796875.81f, 14736.09f, 512.19f}},
    {{"BP_QK_DuckBill_Pickup_77", 201012, 1, 2}, {796853.31f, 14696.67f, 509.64f}},
    {{"BP_QK_Large_Compensator_Pickup_139", 201009, 1, 2}, {797225.94f, 15238.95f, 508.16f}},
    {{"BP_QK_Large_FlashHider_Pickup_217", 201010, 1, 2}, {797207.44f, 15206.67f, 509.19f}},
    {{"BP_QK_Large_Suppressor_Pickup_114", 201011, 1, 2}, {797179.38f, 15230.11f, 508.19f}},
    {{"BP_QK_Mid_Compensator_Pickup_78", 201002, 1, 2}, {797201.88f, 15254.17f, 512.19f}},
    {{"BP_QK_Mid_FlashHider_Pickup_131", 201004, 1, 2}, {797178.88f, 15269.45f, 512.19f}},
    {{"BP_QK_Mid_Suppressor_Pickup_238", 201006, 1, 2}, {797143.69f, 15250.96f, 512.19f}},
    {{"BP_QK_Sniper_Compensator_Pickup_73", 201003, 1, 2}, {797155.69f, 15294.05f, 509.24f}},
    {{"BP_QK_Sniper_FlashHider_Pickup_129", 201005, 1, 2}, {797123.31f, 15297.26f, 512.19f}},
    {{"BP_QK_Sniper_Suppressor_Pickup_110", 201007, 1, 2}, {797111.19f, 15275.05f, 512.19f}},
    {{"BP_QT_A_Pickup2", 205002, 1, 2}, {796795.69f, 14730.57f, 512.19f}},
    {{"BP_QT_Sniper_Pickup_57", 205003, 1, 2}, {796761.75f, 14745.74f, 512.19f}},
    {{"BP_QT_UZI_Pickup_69", 205001, 1, 2}, {796822.75f, 14711.85f, 512.19f}},
    {{"BP_Rifle_AKM_Wrapper_162", 101001, 1, 1}, {798552.19f, 16250.68f, 512.19f}},
    {{"BP_Rifle_AUG_Wrapper_328", 101006, 1, 1}, {798728.81f, 16522.60f, 512.19f}},
    {{"BP_Rifle_Groza_Wrapper_82", 101005, 1, 1}, {798422.38f, 16046.15f, 512.19f}},
    {{"BP_Rifle_M16A4_Wrapper_275", 101002, 1, 1}, {798673.75f, 16459.29f, 512.18f}},
    {{"BP_Rifle_M416_Wrapper_140", 101004, 1, 1}, {798597.94f, 16317.94f, 512.19f}},
    {{"BP_Rifle_M762_Wrapper_LPC_40", 101008, 1, 1}, {798446.50f, 16112.40f, 513.10f}},
    {{"BP_Rifle_Mk47_Wrapper_317", 101009, 1, 1}, {798500.81f, 16189.40f, 512.18f}},
    {{"BP_Rifle_SCAR_Wrapper_206", 101003, 1, 1}, {798636.38f, 16391.55f, 512.19f}},
    {{"BP_ShotGun_S12K_Wrapper_LPC_48", 104003, 1, 1}, {797436.94f, 14554.75f, 512.18f}},
    {{"BP_ShotGun_S1897_Wrapper_LPC_57", 104002, 1, 1}, {797491.31f, 14641.78f, 512.18f}},
    {{"BP_ShotGun_S686_Wrapper_LPC_63", 104001, 1, 1}, {797546.38f, 14729.53f, 512.18f}},
    {{"BP_SideRail_Dotsight_Pickup_137", 203017, 1, 2}, {796850.00f, 14750.00f, 510.00f}},
    {{"BP_Sniper_AWM_Wrapper_38", 103003, 1, 1}, {798157.25f, 15680.99f, 512.18f}},
    {{"BP_Sniper_Kar98k_Wrapper_LPC_25", 103001, 1, 1}, {798210.50f, 15772.08f, 512.18f}},
    {{"BP_Sniper_M24_Wrapper_LPC_54", 103002, 1, 1}, {798267.19f, 15864.81f, 512.01f}},
    {{"BP_Sniper_Mini14_Wrapper_LPC_112", 103006, 1, 1}, {797788.19f, 15100.24f, 512.18f}},
    {{"BP_Sniper_SKS_Wrapper_LPC_103", 103004, 1, 1}, {797695.31f, 14944.62f, 512.18f}},
    {{"BP_Sniper_SLR_Wrapper_LPC_321", 103009, 1, 1}, {797733.12f, 14989.88f, 509.21f}},
    {{"BP_Sniper_VSS_Wrapper_LPC_262", 103005, 1, 1}, {797762.38f, 15045.63f, 512.18f}},
    {{"BP_SRAmmo_12Guage_Pickup2", 304001, 10, 3}, {797455.06f, 14575.47f, 512.18f}},
    {{"BP_SRAmmo_12Guage_Pickup3", 304001, 10, 3}, {797536.25f, 14638.80f, 512.18f}},
    {{"BP_SRAmmo_12Guage_Pickup4", 304001, 10, 3}, {797507.62f, 14656.00f, 512.18f}},
    {{"BP_SRAmmo_12Guage_Pickup5", 304001, 10, 3}, {797592.69f, 14725.42f, 512.18f}},
    {{"BP_SRAmmo_12Guage_Pickup6", 304001, 10, 3}, {797564.81f, 14743.68f, 512.18f}},
    {{"BP_SRAmmo_12Guage_Pickup_86", 304001, 10, 3}, {797482.94f, 14557.22f, 512.18f}},
    {{"BP_SRAmmo_45ACP_Pickup10", 305001, 30, 3}, {797260.06f, 14264.53f, 512.32f}},
    {{"BP_SRAmmo_45ACP_Pickup5", 305001, 30, 3}, {798053.25f, 15450.79f, 512.32f}},
    {{"BP_SRAmmo_45ACP_Pickup6", 305001, 30, 3}, {798024.88f, 15469.29f, 512.32f}},
    {{"BP_SRAmmo_45ACP_Pickup7", 305001, 30, 3}, {797372.50f, 14375.70f, 512.32f}},
    {{"BP_SRAmmo_45ACP_Pickup8", 305001, 30, 3}, {797344.12f, 14394.20f, 512.32f}},
    {{"BP_SRAmmo_45ACP_Pickup9", 305001, 30, 3}, {797288.44f, 14246.03f, 512.32f}},
    {{"BP_SRAmmo_9mm_Pickup10", 301001, 30, 3}, {797307.94f, 14333.64f, 511.61f}},
    {{"BP_SRAmmo_9mm_Pickup11_425", 301001, 30, 3}, {797948.12f, 15278.24f, 511.61f}},
    {{"BP_SRAmmo_9mm_Pickup12_428", 301001, 30, 3}, {797918.81f, 15296.32f, 511.61f}},
    {{"BP_SRAmmo_9mm_Pickup2", 301001, 30, 3}, {797986.25f, 15406.48f, 511.61f}},
    {{"BP_SRAmmo_9mm_Pickup3", 301001, 30, 3}, {797799.56f, 15044.80f, 511.61f}},
    {{"BP_SRAmmo_9mm_Pickup4", 301001, 30, 3}, {797770.44f, 15063.21f, 511.61f}},
    {{"BP_SRAmmo_9mm_Pickup5", 301001, 30, 3}, {797978.12f, 15328.24f, 511.61f}},
    {{"BP_SRAmmo_9mm_Pickup6", 301001, 30, 3}, {797948.81f, 15346.32f, 511.61f}},
    {{"BP_SRAmmo_9mm_Pickup7", 301001, 30, 3}, {797253.31f, 14182.24f, 511.61f}},
    {{"BP_SRAmmo_9mm_Pickup8", 301001, 30, 3}, {797224.19f, 14200.65f, 511.61f}},
    {{"BP_SRAmmo_9mm_Pickup9", 301001, 30, 3}, {797337.06f, 14315.22f, 511.61f}},
    {{"BP_SRAmmo_9mm_Pickup_124", 301001, 30, 3}, {798013.25f, 15390.79f, 512.32f}},
    {{"BP_WB_Angled_Pickup2", 202001, 1, 2}, {796570.19f, 14221.27f, 512.19f}},
    {{"BP_WB_Angled_Pickup_74", 202001, 1, 2}, {796593.44f, 14261.56f, 512.19f}},
    {{"BP_WB_HalfGrip_Pickup2", 202005, 1, 2}, {796511.50f, 14255.34f, 512.19f}},
    {{"BP_WB_HalfGrip_Pickup_62", 202005, 1, 2}, {796538.06f, 14298.69f, 512.19f}},
    {{"BP_WB_LightGrip_Pickup2", 202004, 1, 2}, {796514.88f, 14320.63f, 512.19f}},
    {{"BP_WB_LightGrip_Pickup_62", 202004, 1, 2}, {796487.94f, 14275.83f, 512.19f}},
    {{"BP_WB_ThumbGrip_Pickup2", 202006, 1, 2}, {796535.81f, 14238.44f, 512.19f}},
    {{"BP_WB_ThumbGrip_Pickup_88", 202006, 1, 2}, {796561.31f, 14280.48f, 512.19f}},
    {{"BP_WB_Vertical_Pickup2", 202002, 1, 2}, {796614.75f, 14254.73f, 512.19f}},
    {{"BP_WB_Vertical_Pickup_85", 202002, 1, 2}, {796584.50f, 14207.29f, 512.19f}},
    {{"BP_WEP_Mk14_Pickup_LPC_44", 103007, 1, 1}, {797655.56f, 14898.42f, 512.17f}},
    {{"BP_ZDD_Crossbow_Q_Pickup_47", 205004, 1, 2}, {796785.56f, 14789.38f, 512.19f}},
    {{"BP_ZDD_Sniper_Pickup_59", 204014, 1, 2}, {796818.38f, 14775.41f, 512.19f}},
};

inline const training::MapItem* preparationItem(const std::vector<std::string>& path,
                                                 const float (&player)[3]) {
    if (path.size() != 4 || path[1] != "PersistentLevel" || path[2] != "PUBG_Forest_shooting_range" ||
        path[3] != "/Game/Maps/PUBG_Forest/PUBG_Forest_shooting_range") return nullptr;
    const auto item = std::find_if(std::begin(kPreparationItems), std::end(kPreparationItems),
        [&](const PreparationItem& entry) { return path[0] == entry.item.objectName; });
    if (item == std::end(kPreparationItems)) return nullptr;
    const auto& p = item->position;
    return std::hypot(p[0] - player[0], p[1] - player[1], p[2] - player[2]) <= 250.f
        ? &item->item : nullptr;
}

}

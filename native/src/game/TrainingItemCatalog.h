#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
namespace ogbg::game::training {
// Local Training reference host, reconciled against the shipped Item.csv.
struct MapItem {const char* objectName;int itemId,quantity,itemType;};
inline const MapItem* bodieMapItem(std::string_view name) {
    static constexpr MapItem rows[] = {
#include "game/BodiePlacedItems.inc"
    };
    const auto found = std::lower_bound(std::begin(rows), std::end(rows), name,
        [](const MapItem& item, std::string_view key) { return item.objectName < key; });
    return found != std::end(rows) && found->objectName == name ? found : nullptr;
}
inline const MapItem* mapItem(const std::string& name,bool allowInstanceSuffix=false){
 static const MapItem rows[]={
  {"bandage_pickup_230",601004,5,6},
  {"bp_ammo_12guage_pickup11_88",304001,10,3},
  {"bp_ammo_12guage_pickup12",304001,10,3},
  {"bp_ammo_12guage_pickup2_52",304001,10,3},
  {"bp_ammo_12guage_pickup3",304001,10,3},
  {"bp_ammo_12guage_pickup_109",304001,10,3},
  {"bp_ammo_300magnum_pickup2_66",306001,10,3},
  {"bp_ammo_300magnum_pickup3",306001,10,3},
  {"bp_ammo_300magnum_pickup7_35",306001,10,3},
  {"bp_ammo_300magnum_pickup8",306001,10,3},
  {"bp_ammo_300magnum_pickup_60",306001,10,3},
  {"bp_ammo_45acp_pickup13_79",305001,30,3},
  {"bp_ammo_45acp_pickup14",305001,30,3},
  {"bp_ammo_45acp_pickup2_51",305001,30,3},
  {"bp_ammo_45acp_pickup3",305001,30,3},
  {"bp_ammo_45acp_pickup4",305001,30,3},
  {"bp_ammo_45acp_pickup5",305001,30,3},
  {"bp_ammo_45acp_pickup_61",305001,30,3},
  {"bp_ammo_556mm_pickup2_49",303001,30,3},
  {"bp_ammo_556mm_pickup3",303001,30,3},
  {"bp_ammo_556mm_pickup33_157",303001,30,3},
  {"bp_ammo_556mm_pickup35_158",303001,30,3},
  {"bp_ammo_556mm_pickup4",303001,30,3},
  {"bp_ammo_556mm_pickup5",303001,30,3},
  {"bp_ammo_556mm_pickup_52",303001,30,3},
  {"bp_ammo_762mm_pickup28_130",302001,30,3},
  {"bp_ammo_762mm_pickup2_55",302001,30,3},
  {"bp_ammo_762mm_pickup3",302001,30,3},
  {"bp_ammo_762mm_pickup30_131",302001,30,3},
  {"bp_ammo_762mm_pickup4",302001,30,3},
  {"bp_ammo_762mm_pickup5_68",302001,30,3},
  {"bp_ammo_762mm_pickup_78",302001,30,3},
  {"bp_ammo_9mm_pickup10",301001,30,3},
  {"bp_ammo_9mm_pickup11",301001,30,3},
  {"bp_ammo_9mm_pickup12",301001,30,3},
  {"bp_ammo_9mm_pickup2_114",301001,30,3},
  {"bp_ammo_9mm_pickup3",301001,30,3},
  {"bp_ammo_9mm_pickup4",301001,30,3},
  {"bp_ammo_9mm_pickup5",301001,30,3},
  {"bp_ammo_9mm_pickup9_89",301001,30,3},
  {"bp_ammo_9mm_pickup_57",301001,30,3},
  {"bp_ammo_bolt_pickup5_32",307001,5,3},
  {"bp_ammo_bolt_pickup6",307001,5,3},
  {"bp_ammo_bolt_pickup_66",307001,5,3},
  {"bp_dj_large_e_pickup_51",204011,1,2},
  {"bp_dj_large_eq_pickup_49",204013,1,2},
  {"bp_dj_large_q_pickup_77",204012,1,2},
  {"bp_dj_mid_e_pickup_44",204004,1,2},
  {"bp_dj_mid_eq_pickup_66",204006,1,2},
  {"bp_dj_mid_q_pickup_47",204005,1,2},
  {"bp_dj_sniper_e_pickup_41",204007,1,2},
  {"bp_dj_sniper_eq_pickup_48",204009,1,2},
  {"bp_dj_sniper_q_pickup_47",204008,1,2},
  {"bp_grenade_burn_weapon_wrapper2_47",602003,1,6},
  {"bp_grenade_shoulei_weapon_wrapper2_42",602004,1,6},
  {"bp_grenade_shoulei_weapon_wrapper3_109",602004,1,6},
  {"bp_grenade_shoulei_weapon_wrapper4_63",602004,1,6},
  {"bp_grenade_smoke_weapon_wrapper2_66",602002,1,6},
  {"bp_grenade_stun_weapon_wrapper_175",602001,1,6},
  {"bp_machinegun_tommygun_wrapper_8",102004,1,1},
  {"bp_machinegun_ump9_wrapper_8",102002,1,1},
  {"bp_machinegun_uzi_wrapper_8",102001,1,1},
  {"bp_machinegun_vector_wrapper_16",102003,1,1},
  {"bp_mzj_2x_pickup2_17",203003,1,2},
  {"bp_mzj_3x_pickup_82",203014,1,2},
  {"bp_mzj_4x_pickup2_17",203004,1,2},
  {"bp_mzj_6x_pickup_132",203015,1,2},
  {"bp_mzj_8x_pickup2_17",203005,1,2},
  {"bp_mzj_hd_pickup_16",203001,1,2},
  {"bp_mzj_qx_pickup_16",203002,1,2},
  {"bp_other_crossbow_wrapper_8",107001,1,1},
  {"bp_other_dp28_wrapper_44",105002,1,1},
  {"bp_other_m249_wrapper_8",105001,1,1},
  {"bp_pistol_p18c_wrapper_8",106004,1,1},
  {"bp_pistol_p1911_wrapper_8",106002,1,1},
  {"bp_pistol_p92_wrapper_8",106001,1,1},
  {"bp_pistol_r1895_wrapper_8",106003,1,1},
  {"bp_pistol_r45_wrapper_118",106005,1,1},
  {"bp_pistol_skorpion_wrapper_lpc_252",106009,1,1},
  {"bp_qk_choke_pickup_58",201001,1,2},
  {"bp_qk_duckbill_pickup_88",201012,1,2},
  {"bp_qk_large_compensator_pickup_29",201009,1,2},
  {"bp_qk_large_flashhider_pickup_37",201010,1,2},
  {"bp_qk_large_suppressor_pickup_36",201011,1,2},
  {"bp_qk_mid_compensator_pickup_49",201002,1,2},
  {"bp_qk_mid_flashhider_pickup_44",201004,1,2},
  {"bp_qk_mid_suppressor_pickup_47",201006,1,2},
  {"bp_qk_sniper_compensator_pickup_46",201003,1,2},
  {"bp_qk_sniper_flashhider_pickup_40",201005,1,2},
  {"bp_qk_sniper_suppressor_pickup_44",201007,1,2},
  {"bp_qt_a_pickup_41",205002,1,2},
  {"bp_qt_sniper_pickup_53",205003,1,2},
  {"bp_qt_uzi_pickup_42",205001,1,2},
  {"bp_rifle_akm_wrapper_8",101001,1,1},
  {"bp_rifle_aug_wrapper_24",101006,1,1},
  {"bp_rifle_g36c_wrapper_lpc_432",101010,1,1},
  {"bp_rifle_groza_wrapper_8",101005,1,1},
  {"bp_rifle_m16a4_wrapper_16",101002,1,1},
  {"bp_rifle_m416_wrapper_16",101004,1,1},
  {"bp_rifle_m762_wrapper_lpc_164",101008,1,1},
  {"bp_rifle_mk47_wrapper_lpc_926",101009,1,1},
  {"bp_rifle_qbz_wrapper_212",101007,1,1},
  {"bp_rifle_scar_wrapper_16",101003,1,1},
  {"bp_shotgun_s12k_wrapper_8",104003,1,1},
  {"bp_shotgun_s1897_wrapper_8",104002,1,1},
  {"bp_shotgun_s686_wrapper_8",104001,1,1},
  {"bp_shotgun_sawedoff_wrapper_68",106006,1,1},
  {"bp_siderail_dotsight_pickup2_66",203017,1,2},
  {"bp_sniper_awm_wrapper_8",103003,1,1},
  {"bp_sniper_kar98k_wrapper_8",103001,1,1},
  {"bp_sniper_m24_wrapper_8",103002,1,1},
  {"bp_sniper_mini14_wrapper_8",103006,1,1},
  {"bp_sniper_qbu_wrapper_lpc_356",103010,1,1},
  {"bp_sniper_sks_wrapper_8",103004,1,1},
  {"bp_sniper_slr_wrapper_152",103009,1,1},
  {"bp_sniper_vss_wrapper_16",103005,1,1},
  {"bp_sniper_win94_wrapper_51",103008,1,1},
  {"bp_wb_angled_pickup_44",202001,1,2},
  {"bp_wb_halfgrip_pickup_105",202005,1,2},
  {"bp_wb_lightgrip_pickup_128",202004,1,2},
  {"bp_wb_thumbgrip_pickup_115",202006,1,2},
  {"bp_wb_vertical_pickup_31",202002,1,2},
  {"bp_wep_cowbar_pickup_59",108002,1,1},
  {"bp_wep_machete_pickup_34",108001,1,1},
  {"bp_wep_mk14_pickup_8",103007,1,1},
  {"bp_wep_pan_pickup_49",108004,1,1},
  {"bp_wep_sickle_pickup_35",108003,1,1},
  {"bp_zdd_crossbow_q_pickup_46",205004,1,2},
  {"bp_zdd_sniper_pickup_117",204014,1,2},
  {"drink_pickup_100",601001,1,6},
  {"firstaid_pickup_133",601005,1,6},
  {"firstaidbox_pickup_162",601006,1,6},
  {"gascan_pickup13_124",603001,1,6},
  {"gascan_pickup5_116",603001,1,6},
  {"gascan_pickup_112",603001,1,6},
  {"injection_pickup_115",601002,1,6},
  {"pickup_bp_armor_lv4_21",503001,1,5},
  {"pickup_bp_armor_lv5_21",503002,1,5},
  {"pickup_bp_armor_lv6_21",503003,1,5},
  {"pickup_bp_bag_lv3_16",501003,1,5},
  {"pickup_bp_bag_lv5_21",501002,1,5},
  {"pickup_bp_bag_lv6_21",501001,1,5},
  {"pickup_bp_ghillie_27",403045,1,4},
  {"pickup_bp_ghillie_42",403187,1,4},
  {"pickup_bp_helmet_lv4_21",502003,1,5},
  {"pickup_bp_helmet_lv5_21",502002,1,5},
  {"pickup_bp_helmet_lv6_21",502001,1,5},
  {"pills_pickup_157",601003,1,6},
 };
 std::string key=name;std::transform(key.begin(),key.end(),key.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
 if(allowInstanceSuffix){
  // Exact placed-object names from Periverka's School_Guns level. These are
  // scoped to that map; names like dep6 carry no portable item-type meaning.
  static const MapItem periverkaRows[]={
#include "game/PeriverkaSchoolItems.inc"
  };
  for(const auto& row:periverkaRows)if(key==row.objectName)return &row;
 }
 for(const auto& row:rows){if(key==row.objectName)return &row;}
 if(allowInstanceSuffix){
  // Placed Periverka actors can have a different instance suffix and an LPC
  // blueprint suffix. Match the same asset stem and reject ambiguous IDs.
  const auto stem=[](std::string value){
   const auto pos=value.rfind('_');
   if(pos!=std::string::npos&&pos+1<value.size()&&std::all_of(value.begin()+pos+1,value.end(),[](unsigned char c){return std::isdigit(c)!=0;}))value.resize(pos);
   const auto lpc=value.rfind("_lpc");
   if(lpc!=std::string::npos&&std::all_of(value.begin()+lpc+4,value.end(),[](unsigned char c){return std::isdigit(c)!=0;}))value.resize(lpc);
   return value;
  };
  const auto wanted=stem(key);const MapItem* found=nullptr;
  for(const auto& row:rows){
   if(stem(row.objectName)!=wanted)continue;
   if(found&&(found->itemId!=row.itemId||found->quantity!=row.quantity||found->itemType!=row.itemType))return nullptr;
   found=&row;
  }
  return found;
 }
 return nullptr;
}
}

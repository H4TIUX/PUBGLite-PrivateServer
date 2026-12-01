#pragma once
#include <algorithm>
#include <cmath>
#include "game/InventoryWire.h"
#include "game/WeaponWire.h"

namespace ogbg::game::training {
// Paths measured from the original Lite host. Null means no supported model.
inline const char* opticPickupBlueprint(int id){
    switch(id){case 203001:return "BP_MZJ_HD_Pickup";case 203002:return "BP_MZJ_QX_Pickup";
      case 203003:return "BP_MZJ_2X_Pickup";case 203004:return "BP_MZJ_4X_Pickup";
      case 203005:return "BP_MZJ_8X_Pickup";case 203014:return "BP_MZJ_3X_Pickup";
      case 203015:return "BP_MZJ_6X_Pickup";default:return nullptr;}
}
inline const char* itemPickupPackage(int id){
    struct Row{int id;const char* package;};
    static const Row rows[]={
      {201001,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QK/BP_QK_Choke_Pickup"},
      {201002,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QK/BP_QK_Mid_Compensator_Pickup"},
      {201003,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QK/BP_QK_Sniper_Compensator_Pickup"},
      {201004,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QK/BP_QK_Mid_FlashHider_Pickup"},
      {201005,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QK/BP_QK_Sniper_FlashHider_Pickup"},
      {201006,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QK/BP_QK_Mid_Suppressor_Pickup"},
      {201007,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QK/BP_QK_Sniper_Suppressor_Pickup"},
      {201008,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QK/BP_QK_Small_Suppressor_Pickup"},
      {201009,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QK/BP_QK_Large_Compensator_Pickup"},
      {201010,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QK/BP_QK_Large_FlashHider_Pickup"},
      {201011,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QK/BP_QK_Large_Suppressor_Pickup"},
      {201012,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QK/BP_QK_DuckBill_Pickup"},
      {202001,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/WB/BP_WB_Angled_Pickup"},
      {202002,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/WB/BP_WB_Vertical_Pickup"},
      {202004,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/WB/BP_WB_LightGrip_Pickup"},
      {202005,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/WB/BP_WB_HalfGrip_Pickup"},
      {202006,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/WB/BP_WB_ThumbGrip_Pickup"},
      {203001,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/MZJ/BP_MZJ_HD_Pickup"},
      {203002,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/MZJ/BP_MZJ_QX_Pickup"},
      {203003,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/MZJ/BP_MZJ_2X_Pickup"},
      {203004,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/MZJ/BP_MZJ_4X_Pickup"},
      {203005,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/MZJ/BP_MZJ_8X_Pickup"},
      {203014,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/MZJ/BP_MZJ_3X_Pickup"},
      {203015,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/MZJ/BP_MZJ_6X_Pickup"},
      {203017,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/MZJ/BP_SideRail_Dotsight_Pickup"},
      {204001,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/DJ/BP_DJ_Small_E_Pickup"},
      {204002,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/DJ/BP_DJ_Small_Q_Pickup"},
      {204003,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/DJ/BP_DJ_Small_EQ_Pickup"},
      {204004,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/DJ/BP_DJ_Mid_E_Pickup"},
      {204005,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/DJ/BP_DJ_Mid_Q_Pickup"},
      {204006,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/DJ/BP_DJ_Mid_EQ_Pickup"},
      {204007,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/DJ/BP_DJ_Sniper_E_Pickup"},
      {204008,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/DJ/BP_DJ_Sniper_Q_Pickup"},
      {204009,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/DJ/BP_DJ_Sniper_EQ_Pickup"},
      {204010,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/ZDD/BP_ZDD_Shotgun_Pickup"},
      {204011,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/DJ/BP_DJ_Large_E_Pickup"},
      {204012,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/DJ/BP_DJ_Large_Q_Pickup"},
      {204013,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/DJ/BP_DJ_Large_EQ_Pickup"},
      {204014,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/ZDD/BP_ZDD_Sniper_Pickup"},
      {205001,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QT/BP_QT_UZI_Pickup"},
      {205002,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QT/BP_QT_A_Pickup"},
      {205003,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/QT/BP_QT_Sniper_Pickup"},
      {205004,"/Game/Arts_PlayerBluePrints/Weapon/Attachments/ZDD/BP_ZDD_Crossbow_Q_Pickup"},
      {403045,"/Game/Arts_PlayerBluePrints/Character/Avatar/AvatarPickUp/Cloth/PickUp_BP_Ghillie_1"},
      {403187,"/Game/Arts_PlayerBluePrints/Character/Avatar/AvatarPickUp/Cloth/PickUp_BP_Ghillie_2"},
      {501001,"/Game/Arts_PlayerBluePrints/Character/Equip/EquipPickUp/PickUp_BP_Bag_Lv1"},
      {501002,"/Game/Arts_PlayerBluePrints/Character/Equip/EquipPickUp/PickUp_BP_Bag_Lv2"},
      {501003,"/Game/Arts_PlayerBluePrints/Character/Equip/EquipPickUp/PickUp_BP_Bag_Lv3"},
      {502001,"/Game/Arts_PlayerBluePrints/Character/Equip/EquipPickUp/PickUp_BP_Helmet_Lv1"},
      {502002,"/Game/Arts_PlayerBluePrints/Character/Equip/EquipPickUp/PickUp_BP_Helmet_Lv2"},
      {502003,"/Game/Arts_PlayerBluePrints/Character/Equip/EquipPickUp/PickUp_BP_Helmet_Lv3"},
      {503001,"/Game/Arts_PlayerBluePrints/Character/Equip/EquipPickUp/PickUp_BP_Armor_Lv1"},
      {503002,"/Game/Arts_PlayerBluePrints/Character/Equip/EquipPickUp/PickUp_BP_Armor_Lv2"},
      {503003,"/Game/Arts_PlayerBluePrints/Character/Equip/EquipPickUp/PickUp_BP_Armor_Lv3"},
      {601001,"/Game/Arts_PlayerBluePrints/Consumables/Drink_Pickup"},
      {601002,"/Game/Arts_PlayerBluePrints/Consumables/Injection_Pickup"},
      {601003,"/Game/Arts_PlayerBluePrints/Consumables/Pills_Pickup"},
      {601004,"/Game/Arts_PlayerBluePrints/Consumables/Bandage_Pickup"},
      {601005,"/Game/Arts_PlayerBluePrints/Consumables/Firstaid_Pickup"},
      {601006,"/Game/Arts_PlayerBluePrints/Consumables/FirstAidbox_Pickup"},
      {602001,"/Game/Arts_PlayerBluePrints/Weapon/Grenade/Grenade_Stun/BP_Grenade_Stun_Weapon_Wrapper"},
      {602002,"/Game/Arts_PlayerBluePrints/Weapon/Grenade/Grenade_Smoke/BP_Grenade_Smoke_Weapon_Wrapper"},
      {602003,"/Game/Arts_PlayerBluePrints/Weapon/Grenade/Grenade_Burn/BP_Grenade_Burn_Weapon_Wrapper"},
      {602004,"/Game/Arts_PlayerBluePrints/Weapon/Grenade/Grenade_Shoulei/BP_Grenade_Shoulei_Weapon_Wrapper"},
      {603001,"/Game/Arts_PlayerBluePrints/Consumables/GasCan_Pickup"}
    };
    for(const auto& row:rows)if(row.id==id)return row.package;
    return nullptr;
}
struct AmmoPickupAsset {const char* package;const char* archetype;};
inline const AmmoPickupAsset* ammoPickupAsset(int id){
    static const AmmoPickupAsset assets[]={
      {"/Game/Arts_PlayerBluePrints/Weapon/Ammo/BP_Ammo_9mm_Pickup","Default__BP_Ammo_9mm_Pickup_C"},
      {"/Game/Arts_PlayerBluePrints/Weapon/Ammo/BP_Ammo_762mm_Pickup","Default__BP_Ammo_762mm_Pickup_C"},
      {"/Game/Arts_PlayerBluePrints/Weapon/Ammo/BP_Ammo_556mm_PickUp","Default__BP_Ammo_556mm_Pickup_C"},
      {"/Game/Arts_PlayerBluePrints/Weapon/Ammo/BP_Ammo_12Guage_Pickup","Default__BP_Ammo_12Guage_Pickup_C"},
      {"/Game/Arts_PlayerBluePrints/Weapon/Ammo/BP_Ammo_45ACP_Pickup","Default__BP_Ammo_45ACP_Pickup_C"},
      {"/Game/Arts_PlayerBluePrints/Weapon/Ammo/BP_Ammo_300Magnum_Pickup","Default__BP_Ammo_300Magnum_Pickup_C"},
      {"/Game/Arts_PlayerBluePrints/Weapon/Ammo/BP_Ammo_bolt_Pickup","Default__BP_Ammo_Bolt_Pickup_C"}};
    switch(id){case 301001:return &assets[0];case 302001:return &assets[1];case 303001:return &assets[2];
      case 304001:return &assets[3];case 305001:return &assets[4];case 306001:return &assets[5];case 307001:return &assets[6];default:return nullptr;}
}
// Dynamic pickup serialization measured against the unchanged Lite 1.4.2.681
// client. Optic drop/pickup has been exercised; other item types need tests.
inline void pickupVector(net::BitWriter& w,float x,float y,float z){
    const int v[]={static_cast<int>(std::round(x*10)),static_cast<int>(std::round(y*10)),static_cast<int>(std::round(z*10))};
    unsigned max=0;for(int a:v)max=(std::max)(max,static_cast<unsigned>(std::abs(a)));
    unsigned n=0;while(n<22&&(1u<<(n+1))<=max)++n;
    w.writeIntWrapped(n,24);const int bias=1<<(n+1);
    for(int a:v)w.writeIntWrapped(a+bias,1<<(n+2));
}
inline void pickupInitial(net::BitWriter& w, std::uint32_t actor, std::uint32_t archetype,
                          float x, float y, float z, std::uint16_t yaw = 0,
                          std::uint16_t pitch = 0, std::uint16_t roll = 0) {
    w.writeIntPacked(actor);
    w.writeIntPacked(archetype);
    w.writeBit(1);
    pickupVector(w,x,y,z);
    w.writeBit(pitch || yaw || roll);
    if (pitch || yaw || roll) {
        for (const auto angle : {pitch, yaw, roll}) {
            w.writeBit(angle != 0);
            if (angle) w.writeIntWrapped(angle, 65536);
        }
    }
    w.writeBit(0);w.writeBit(0); // scale and velocity use CDO
}
// FVector_NetQuantize100 for the experimental attachment position.
inline void attachmentVector100(net::BitWriter& w,float x,float y,float z){
    const int v[]={static_cast<int>(std::round(x*100)),static_cast<int>(std::round(y*100)),static_cast<int>(std::round(z*100))};
    unsigned max=0;for(int a:v)max=(std::max)(max,static_cast<unsigned>(std::abs(a)));
    unsigned n=0;while(n<28&&(1u<<(n+1))<=max)++n;
    w.writeIntWrapped(n,30);const int bias=1<<(n+1);
    for(int a:v)w.writeIntWrapped(a+bias,1<<(n+2));
}
inline void pickupProperties(net::BitWriter& w,const inventory::ItemId& id,int count,float durability=-1.0f){
    w.writeBit(0); // no per-property checksums
    w.writeIntPacked(18);w.writeBit(1); // bDropedByPlayer
    w.writeIntPacked(22);w.writeInt32(count);
    for(int i=0;i<6;++i){w.writeIntPacked(23+i);inventory::idField(w,id,i);}
    if(durability>=0.0f){
        // PickUpWrapperActor.SavedAdditionalDataList, after OwnerName in the
        // measured replication layout. The client uses this for dropped gear.
        w.writeIntPacked(31);inventory::u16(w,1);
        w.writeIntPacked(1);w.writeFloat(durability);
        w.writeIntPacked(2);inventory::name(w,"RemainingDuability");
        w.writeIntPacked(3);w.writeString("");
        w.writeIntPacked(0);
    }
    w.writeIntPacked(0);
}
}

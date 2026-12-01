#pragma once
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
#include "net/UeBitStream.h"
#include "game/TrainingItemDefinitions.h"

namespace ogbg::game::inventory {
// Lite 1.4.2.681, measured from the reference host's UProperty tree and its wire delta.
// Handles are case-insensitive lexical property order, NOT the SDK memory offsets.
struct ItemId { std::int32_t avatar=0; bool validInstance=true,validItem=true; std::uint64_t instance=0; std::int32_t type=1,specific=0; };
struct Association { std::uint16_t index=0; std::string name; ItemId target; std::uint32_t handle=0; };
struct AdditionalData { std::string name; float value=0; std::string text; };
struct Item {
    ItemId id; bool equipped=false; std::int32_t count=1;
    std::string description,icon,name;
    bool autoEquip=false,consumable=false,equippable=false,stackable=false,unique=false;
    std::int32_t type=0,maxCount=1,sortingPriority=0;float weight=0;
    std::uint32_t handle=0;
    std::uint16_t associationCount=0;std::vector<Association> associations;
    std::vector<AdditionalData> additionalData;
};
struct Update { std::uint16_t index; Item item; std::uint32_t fields=0x7ffffe; };
inline void u16(net::BitWriter&w,std::uint16_t v){w.writeUInt8(v&255);w.writeUInt8(v>>8);}
inline void u64(net::BitWriter&w,std::uint64_t v){w.writeUInt32(static_cast<std::uint32_t>(v));w.writeUInt32(static_cast<std::uint32_t>(v>>32));}
inline void name(net::BitWriter&w,const std::string&v){w.writeBit(0);w.writeString(v);w.writeUInt32(0);}
inline void idField(net::BitWriter&w,const ItemId&id,int field){
 switch(field){case 0:w.writeInt32(id.avatar);break;case 1:w.writeBit(id.validInstance);break;case 2:w.writeBit(id.validItem);break;
 case 3:u64(w,id.instance);break;case 4:w.writeInt32(id.type);break;case 5:w.writeInt32(id.specific);break;}
}
inline void associations(net::BitWriter&w,const Item&i){
 u16(w,i.associationCount);
 for(const auto&a:i.associations){if(a.index>=i.associationCount)throw std::invalid_argument("association index");
  for(int field=0;field<8;++field){w.writeIntPacked(a.index*8+field+1);if(field==0)name(w,a.name);else if(field<7)idField(w,a.target,field-1);else w.writeIntPacked(a.handle);}
 }
 w.writeIntPacked(0);
}
inline void field(net::BitWriter&w,const Item&i,unsigned f){
 if(f>=5&&f<=10){idField(w,i.id,f-5);return;}
 switch(f){
 case 1:
  if(i.additionalData.size()>65535)throw std::invalid_argument("additional data count");
  u16(w,static_cast<std::uint16_t>(i.additionalData.size()));
  for(std::size_t n=0;n<i.additionalData.size();++n){const auto& data=i.additionalData[n];
   w.writeIntPacked(static_cast<std::uint32_t>(n*3+1));w.writeFloat(data.value);
   w.writeIntPacked(static_cast<std::uint32_t>(n*3+2));name(w,data.name);
   w.writeIntPacked(static_cast<std::uint32_t>(n*3+3));w.writeString(data.text);
  }
  w.writeIntPacked(0);break;
 case 2:associations(w,i);break;
 case 3:w.writeBit(i.equipped);break;case 4:w.writeInt32(i.count);break;
 case 11:w.writeString(i.description);break;
 case 12:w.writeBit(i.autoEquip);break;case 13:w.writeBit(i.consumable);break;case 14:w.writeBit(i.equippable);break;
 case 15:w.writeBit(i.stackable);break;case 16:w.writeBit(i.unique);break;case 17:w.writeInt32(i.type);break;
 case 18:w.writeInt32(i.maxCount);break;case 19:w.writeInt32(i.sortingPriority);break;case 20:w.writeFloat(i.weight);break;
 case 21:w.writeString(i.icon);break;case 22:w.writeIntPacked(i.handle);break;case 23:w.writeString(i.name);break;
 default:throw std::invalid_argument("inventory field");
 }
}
inline void delta(net::BitWriter&w,std::uint16_t length,const std::vector<Update>& updates){
 w.writeBit(0); // no per-property checksums
 w.writeIntPacked(4); // BackpackComponent.ItemList (Capacity precedes it)
 u16(w,length);
 int last=-1;
 for(const auto&u:updates){if(u.index>=length||u.index<=last||u.fields>>23)throw std::invalid_argument("inventory update index/fields");last=u.index;
  for(unsigned f=1;f<=23;++f)if(u.fields&(1u<<(f-1))){w.writeIntPacked(u.index*23+f);field(w,u.item,f);}
 }
 w.writeIntPacked(0); // end array changed handles
 w.writeIntPacked(0); // end backpack property handles
}
inline Item m416(std::uint64_t instance){
 Item i;i.id.instance=instance;i.id.specific=101004;i.name="M416";i.description=training::itemDefinition(101004)->description;
 i.icon="/Game/Arts/UI/TableIcons/WeaponIcons/Icon256x128/Icon_WEP_M416_B.Icon_WEP_M416_B";
 i.autoEquip=true;i.equippable=true;i.unique=true;i.type=1;i.maxCount=1;i.sortingPriority=4404;i.weight=1;
 return i;
}
inline Item ammo556(std::uint64_t instance,int count){
 Item i;i.id.instance=instance;i.id.type=3;i.id.specific=303001;i.name="5.56mm";i.count=count;
 if(const auto* details=training::itemDefinition(i.id.specific))i.description=details->description;
 i.stackable=true;i.type=3;i.maxCount=(std::numeric_limits<std::int32_t>::max)();i.sortingPriority=303001;i.weight=.5f;return i;
}
// Values are from the Lite Item.csv, not guessed from a pickup's display name.
struct AmmoDefinition { int id, stack, maxCount, priority; float weight; const char* name; const char* icon; };
inline const AmmoDefinition* ammoDefinition(int id){
 static const AmmoDefinition rows[]={
  {301001,30,180,5870,.375f,"9mm","Icon_Ammo_9mm"},
  {302001,30,100,5850,.7f,"7.62mm","Icon_Ammo_762mm"},
  {303001,30,140,5860,.5f,"5.56mm","Icon_Ammo_556mm"},
  {304001,10,60,5880,1.25f,"12 Gauge","Icon_Ammo_12Guage"},
  {305001,30,180,5890,.4f,".45 ACP","Icon_Ammo_45ACP"},
  {306001,10,60,5840,1.f,".300 Magnum","Icon_Ammo_300Magnum"},
  {307001,5,30,5900,2.f,"Bolt","Icon_Ammo_bolt"}};
 for(const auto& row:rows)if(row.id==id)return &row;
 return nullptr;
}
inline Item ammo(const AmmoDefinition& spec,std::uint64_t instance,int count){
 Item i;i.id.instance=instance;i.id.type=3;i.id.specific=spec.id;i.name=spec.name;i.count=count;
 if(const auto* details=training::itemDefinition(i.id.specific))i.description=details->description;
 i.stackable=true;i.type=3;i.maxCount=(std::numeric_limits<std::int32_t>::max)();i.sortingPriority=spec.priority;i.weight=spec.weight;
 i.icon=std::string("/Game/Arts/UI/TableIcons/ItemIcon/Ammo/")+spec.icon+"."+spec.icon;
 return i;
}
inline Item trainingItem(const training::ItemDefinition& spec,std::uint64_t instance,int count){
 Item i;i.id.instance=instance;i.id.type=spec.type;i.id.specific=spec.id;i.name=spec.name;i.description=spec.description;
 i.icon=spec.icon;i.count=count;i.type=spec.type;i.maxCount=spec.maxCount;i.sortingPriority=spec.priority;i.weight=spec.weight;
 i.equippable=spec.equippable;i.consumable=spec.consumable;i.autoEquip=spec.autoEquip;i.stackable=spec.maxCount>1;return i;
}
}

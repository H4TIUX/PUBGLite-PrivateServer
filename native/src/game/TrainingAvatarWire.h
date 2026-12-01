#pragma once
#include <array>
#include <cstdlib>
#include "game/InventoryWire.h"
namespace ogbg::game::training {
inline bool maleOutfit(){return std::getenv("LITE_CPP_MALE_OUTFIT")!=nullptr;}
inline int outfitItem(const char* key,int fallback){const char* s=std::getenv(key);if(!s||!*s)return fallback;char* end=nullptr;long value=std::strtol(s,&end,10);return end&&!*end&&value>0&&value<=2000000000L?static_cast<int>(value):fallback;}
inline int shirt(){return outfitItem("LITE_CPP_OUTFIT_SHIRT",403001);}
inline int pants(){return outfitItem("LITE_CPP_OUTFIT_PANTS",404006);}
inline int shoes(){return outfitItem("LITE_CPP_OUTFIT_SHOES",405001);}
using Outfit = std::array<int, 3>;
inline Outfit defaultOutfit(){return {shirt(),pants(),shoes()};}
struct AvatarAppearance {
    bool female;
    int face;
    int hair;
    int hat;
    Outfit outfit;
    int faceAccessory = 0;
};

inline AvatarAppearance defaultAppearance(bool useMaleOutfit) {
    return {!useMaleOutfit, 400101, 40601001, 0,
            useMaleOutfit ? defaultOutfit() : Outfit{201,301,401}};
}

inline constexpr int kParachuteSlot = 11;
inline constexpr int kDefaultParachuteItem = 703001;
inline constexpr std::uint64_t kDefaultParachuteInstance = 7;

struct AvatarSlot{int index,specific;std::uint64_t instance;int gender=1,operation=0,type=4;bool valid=true;};
inline void avatarArray(net::BitWriter&w,const std::vector<AvatarSlot>&slots){
 inventory::u16(w,12);
 for(const auto&s:slots){for(int f=0;f<8;++f){w.writeIntPacked(s.index*8+f+1);
  if(f<6){inventory::ItemId id;id.avatar=0;id.validInstance=s.valid;id.validItem=s.valid;id.instance=s.instance;id.type=s.type;id.specific=s.specific;inventory::idField(w,id,f);}
  else if(f==6)w.writeInt32(s.gender);else w.writeIntWrapped(s.operation,4);
 }}w.writeIntPacked(0);
}
// CleanSlot lists meshes to remove. SynData must retain the removed item's ID
// with PutOff, because the client's mesh update skips empty item IDs.
inline void equipmentAvatar(net::BitWriter& w, AvatarSlot slot) {
    const bool remove=slot.operation==1;
    w.writeBit(0);
    w.writeIntPacked(13);
    inventory::u16(w,remove?1:0);
    if(remove){
        w.writeIntPacked(1);
        w.writeInt32(slot.index);
    }
    w.writeIntPacked(0);
    w.writeIntPacked(15);
    avatarArray(w,{slot});
    w.writeIntPacked(0);
}
inline AvatarSlot packedParachute(bool useMaleOutfit, bool visible) {
    return {kParachuteSlot, kDefaultParachuteItem, kDefaultParachuteInstance,
            useMaleOutfit ? 0 : 1, visible ? 0 : 1};
}

inline std::vector<AvatarSlot> clothingSlots(const AvatarAppearance& appearance) {
    const auto& outfit = appearance.outfit;
    const int gender = appearance.female ? 1 : 0;
    const bool legacy = appearance.female && outfit == Outfit{201,301,401};
    const std::uint64_t firstInstance = legacy ? 3 : 8;
    std::vector<AvatarSlot> slots;
    if (appearance.hat) slots.push_back({3, appearance.hat, 11, gender});
    if (appearance.faceAccessory) slots.push_back({4, appearance.faceAccessory, 12, gender});
    for (unsigned i = 0; i < outfit.size(); ++i)
        if (outfit[i]) slots.push_back({static_cast<int>(5 + i), outfit[i], firstInstance + i, gender});
    return slots;
}

inline std::vector<int> initialAppearanceItems(const AvatarAppearance& appearance, bool clothes = true) {
    std::vector<int> items{appearance.hair, appearance.face};
    if (clothes) {
        for (const auto item : appearance.outfit)
            if (item) items.push_back(item);
        if (appearance.hat) items.push_back(appearance.hat);
        if (appearance.faceAccessory) items.push_back(appearance.faceAccessory);
    }
    return items;
}

inline void avatar(net::BitWriter& w, const AvatarAppearance& appearance, bool showPackedParachute = false,
                   const std::vector<AvatarSlot>& equipment = {}) {
    const int gender = appearance.female ? 1 : 0;
    w.writeBit(0);
    w.writeIntPacked(14);
    avatarArray(w, {{0,201,3,0},{1,301,4,0},{2,401,5,0}});
    w.writeIntPacked(15);
    std::vector<AvatarSlot> slots{{1,appearance.face,2,gender,3},{2,appearance.hair,6,gender}};
    const auto clothes = clothingSlots(appearance);
    slots.insert(slots.end(), clothes.begin(), clothes.end());
    slots.insert(slots.end(), equipment.begin(), equipment.end());
    slots.push_back(packedParachute(!appearance.female, showPackedParachute));
    avatarArray(w, slots);
    w.writeIntPacked(0);
}
inline void avatar(net::BitWriter& w, bool useMaleOutfit, bool showPackedParachute = false) {
    avatar(w, defaultAppearance(useMaleOutfit), showPackedParachute);
}
inline void avatar(net::BitWriter& w) { avatar(w, maleOutfit()); }
inline void attributes(net::BitWriter&w){w.writeBit(0);w.writeIntPacked(3);inventory::u16(w,20);for(int i=0;i<20;++i){w.writeIntPacked(i+1);w.writeUInt8(0);}w.writeIntPacked(0);w.writeIntPacked(0);}
inline void initialItems(net::BitWriter&w,const std::vector<int>&items){inventory::u16(w,static_cast<std::uint16_t>(items.size()));for(unsigned i=0;i<items.size();++i){w.writeIntPacked(i*3+2);w.writeInt32(1);w.writeIntPacked(i*3+3);w.writeInt32(items[i]);}w.writeIntPacked(0);}
}

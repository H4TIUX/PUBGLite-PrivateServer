#pragma once
#include <cstdint>
#include "net/UeBitStream.h"
#include "game/TrainingPickupWire.h"
#include "game/WeaponSkinCatalog.h"

namespace ogbg::game::training {
inline constexpr int boostUseSkill(int itemId) {
    switch (itemId) {
    case 601001: return 11; // Energy Drink
    case 601002: return 9;  // Adrenaline Syringe
    case 601003: return 15; // Painkiller
    default: return -1;
    }
}

struct BoostPropAsset { const char* package; const char* archetype; std::uint16_t pitch=0; };

// These two stock skills spawn a replicated actor at WeaponSocket_1.
// The energy drink uses UAESkillAction_AttachActor on the client.
inline const BoostPropAsset* replicatedBoostProp(int skill){
    static constexpr BoostPropAsset painkiller{
        "/Game/Arts_PlayerBluePrints/Consumables/pills","Default__pills_C"};
    static constexpr BoostPropAsset adrenaline{
        // The mesh's long axis rotates onto actor Z. Flip it about socket Y.
        "/Game/Arts_PlayerBluePrints/Consumables/injection","Default__injection_C",32768};
    if(skill==boostUseSkill(601003))return &painkiller;
    if(skill==boostUseSkill(601002))return &adrenaline;
    return nullptr;
}

// Captured Lite ServerUseItem request for a self-targeted item. Other target forms are
// deliberately rejected until their wire representation has been measured.
struct SelfItemUse {std::int32_t avatar=0,type=0,id=0;std::uint64_t instance=0;};
struct WeaponAttachmentUse {SelfItemUse item,target;};
// Forward declaration for readGrenadeUse.
inline bool readSelfItemUse(net::BitReader& reader,SelfItemUse& out);
// Exact 491-bit G-key, 488-bit inventory-drag, and 337-bit inventory-click requests for GrenadeSlot.
inline bool readGrenadeUse(net::BitReader& reader,SelfItemUse& out){
    const auto bits=reader.bitsLeft();
    if(bits==337){
        SelfItemUse item;
        if(!readSelfItemUse(reader,item)||item.type!=6||item.id<602001||item.id>602004)return false;
        out=item;return true;
    }
    if((bits!=488&&bits!=491)||!reader.readBit())return false;
    SelfItemUse item;item.avatar=reader.readInt32();const bool validInstance=reader.readBit()!=0,validItem=reader.readBit()!=0;
    const auto low=reader.readUInt32(),high=reader.readUInt32();item.instance=low|(std::uint64_t(high)<<32);item.type=reader.readInt32();item.id=reader.readInt32();
    if(reader.isError()||!validInstance||!validItem||item.avatar!=0||!item.instance||item.type!=6||item.id<602001||item.id>602004||!reader.readBit())return false;
    std::string slot;if(!readPickupEquipSlot(reader,slot)||slot!="GrenadeSlot")return false;
    if(bits==488){
        while(!reader.atEnd()&&!reader.isError())if(reader.readBit())return false;
        if(reader.isError()||!reader.atEnd())return false;
    }else{
        for(int i=0;i<162;++i)if(reader.readBit())return false;
        if(!reader.readBit()||reader.readBit()||!reader.readBit()||reader.readBit()||reader.isError()||!reader.atEnd())return false;
    }
    out=item;return true;
}

// Measured 164-bit ServerDisuseItem request for a manually removed sight.
// Other disuse reasons and item types remain deliberately unsupported.
inline bool readAttachmentDisuse(net::BitReader& reader,SelfItemUse& out){
    if(reader.bitsLeft()!=164||!reader.readBit())return false;
    SelfItemUse item;item.avatar=reader.readInt32();
    const bool validInstance=reader.readBit()!=0,validItem=reader.readBit()!=0;
    const auto low=reader.readUInt32(),high=reader.readUInt32();
    item.instance=low|(std::uint64_t(high)<<32);item.type=reader.readInt32();item.id=reader.readInt32();
    if(reader.readBit()||reader.isError()||!reader.atEnd()||item.avatar!=0||!validInstance||!validItem||item.instance==0||item.type!=2)return false;
    out=item;return true;
}

inline bool readGrenadeDisuse(net::BitReader& reader,SelfItemUse& out,int& reason){
    const auto bits=reader.bitsLeft();
    if((bits!=164&&bits!=167)||!reader.readBit())return false;
    SelfItemUse item;item.avatar=reader.readInt32();
    const bool validInstance=reader.readBit()!=0,validItem=reader.readBit()!=0;
    const auto low=reader.readUInt32(),high=reader.readUInt32();
    item.instance=low|(std::uint64_t(high)<<32);item.type=reader.readInt32();item.id=reader.readInt32();
    if(reader.isError()||item.avatar!=0||!validInstance||!validItem||item.instance==0||item.type!=6||item.id<602001||item.id>602004)return false;
    reason=reader.readBit()?reader.readIntWrapped(11):0;
    if(reader.isError()||!reader.atEnd())return false;
    out=item;return true;
}

// Observed for a Holographic Sight used on an M416 by the unmodified Lite client.
// This deliberately accepts only that measured form of the target wrapper; other
// attachment slots and use reasons need their own captures before being accepted.
inline bool readWeaponAttachmentUse(net::BitReader& reader,WeaponAttachmentUse& out){
    if(reader.bitsLeft()!=337||!reader.readBit())return false;
    auto readId=[&](SelfItemUse& id){
        id.avatar=reader.readInt32();
        const bool validInstance=reader.readBit()!=0,validItem=reader.readBit()!=0;
        const auto low=reader.readUInt32(),high=reader.readUInt32();
        id.instance=low|(std::uint64_t(high)<<32);id.type=reader.readInt32();id.id=reader.readInt32();
        return !reader.isError()&&validInstance&&validItem&&id.instance!=0;
    };
    WeaponAttachmentUse use;
    if(!readId(use.item)||!reader.readBit()||!reader.readBit())return false;
    for(int i=0;i<9;++i)if(reader.readBit())return false;
    if(!readId(use.target)||reader.readBit()||reader.isError()||!reader.atEnd())return false;
    // The target is an owned weapon instance. A stock client includes its skin
    // avatar in the same fixed-width ItemId; cosmetics do not change its base ID.
    // The attachment itself still has no avatar. Reject unrelated skin/weapon pairs.
    if(use.item.type!=2||use.item.avatar!=0||use.target.type!=1||
        (use.target.avatar!=0&&!weaponSkinMatches(use.target.id,use.target.avatar)))return false;
    out=use;return true;
}
inline bool readSelfItemUse(net::BitReader& reader,SelfItemUse& out){
    if(reader.bitsLeft()!=337||!reader.readBit())return false;
    SelfItemUse item;item.avatar=reader.readInt32();
    const bool validInstance=reader.readBit()!=0,validItem=reader.readBit()!=0;
    const auto low=reader.readUInt32(),high=reader.readUInt32();item.instance=low|(std::uint64_t(high)<<32);
    item.type=reader.readInt32();item.id=reader.readInt32();
    if(reader.isError()||!validInstance||!validItem||!reader.readBit()||!reader.readBit())return false;
    while(!reader.atEnd()&&!reader.isError())if(reader.readBit())return false;
    if(reader.isError()||item.avatar!=0||item.instance==0)return false;
    out=item;return true;
}
}

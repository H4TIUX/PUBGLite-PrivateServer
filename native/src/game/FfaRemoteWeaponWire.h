#pragma once
#include <array>
#include <map>
#include <string>
#include <cstdint>
#include "game/InventoryWire.h"

namespace ogbg::game::ffa {
struct RemoteWeapon {
    int item=0;
    std::uint64_t instance=0;
    bool active=false;
    std::map<int,std::pair<int,std::uint64_t>> attachments;
    int avatar=0;
    bool operator==(const RemoteWeapon& other)const{return item==other.item&&instance==other.instance&&active==other.active&&attachments==other.attachments&&avatar==other.avatar;}
    bool operator!=(const RemoteWeapon& other)const{return !(*this==other);}
};
using RemoteWeapons=std::map<std::string,RemoteWeapon>;
// Measured on the original CharacterWeaponManagerComponent FRepLayout.
// These are observer fields, separate from OwnerClientCreateWeaponData.
inline void remoteWeaponSlot(net::BitWriter& w,unsigned base,const std::string& slot,
                             const RemoteWeapon& state,std::uint32_t actor,int operation,int bagLevel){
    const bool present=state.item>0&&state.instance!=0&&actor!=0;
    w.writeIntPacked(base);w.writeInt32(bagLevel);
    w.writeIntPacked(base+1);w.writeBit(present&&state.active);
    w.writeIntPacked(base+2);w.writeInt32(present?state.avatar:0); // AvatarID
    w.writeIntPacked(base+3);w.writeBit(present);
    w.writeIntPacked(base+4);w.writeBit(present);
    w.writeIntPacked(base+5);inventory::u64(w,present?state.instance:0);
    w.writeIntPacked(base+6);w.writeInt32(present?(state.item>=602001&&state.item<=602004?6:1):0);
    w.writeIntPacked(base+7);w.writeInt32(present?state.item:0);
    w.writeIntPacked(base+8);inventory::name(w,slot);
    w.writeIntPacked(base+9);w.writeInt32(operation);
    w.writeIntPacked(base+10);w.writeIntPacked(present?actor:0);
}
}

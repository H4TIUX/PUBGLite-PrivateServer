#pragma once
#include <cmath>
#include <vector>
#include "net/UeBitStream.h"
#include "game/InventoryWire.h"

namespace ogbg::game::ffa {
// Original ItemNotifyComponent FRepLayout, inspected in client 1.4.2.681.
struct ItemNotice {
    int item=0;float deadline=0;bool active=false;
    bool operator==(const ItemNotice& b)const{return item==b.item&&deadline==b.deadline&&active==b.active;}
};
struct ItemNotices {
    ItemNotice ready;std::vector<ItemNotice> spawned;
    bool operator==(const ItemNotices& b)const{return ready==b.ready&&spawned==b.spawned;}
    bool operator!=(const ItemNotices& b)const{return !(*this==b);}
};
inline bool validNotice(const ItemNotice& n){return std::isfinite(n.deadline)&&n.deadline>=0&&(!n.active||n.item==101005||n.item==101006);}
inline bool itemNotifyProperties(net::BitWriter& w,const ItemNotices& n){
    if(!validNotice(n.ready)||n.spawned.size()>2)return false;
    for(const auto& s:n.spawned)if(!validNotice(s))return false;
    w.writeBit(0);
    w.writeIntPacked(3);w.writeBit(n.ready.active);
    w.writeIntPacked(4);w.writeInt32(n.ready.item);
    w.writeIntPacked(5);w.writeFloat(n.ready.deadline);
    w.writeIntPacked(6);inventory::u16(w,static_cast<unsigned>(n.spawned.size()));
    unsigned index=0;
    for(const auto& s:n.spawned){
        w.writeIntPacked(index*3+1);w.writeBit(s.active);
        w.writeIntPacked(index*3+2);w.writeInt32(s.item);
        w.writeIntPacked(index*3+3);w.writeFloat(s.deadline);++index;
    }
    w.writeIntPacked(0);w.writeIntPacked(0);return !w.isError();
}
}

#pragma once
#include <cstdint>
#include "net/UeBitStream.h"

namespace ogbg::game::training {
struct DropRequest {
    std::int32_t avatar=0,type=0,id=0,count=0;
    std::uint64_t instance=0;
};

// Measured stock client drop of one unequipped item. Other optional forms and
// drop reasons are rejected until their serialization has been verified.
inline bool readDropRequest(net::BitReader& reader,DropRequest& out){
    if(reader.bitsLeft()!=197||!reader.readBit())return false;
    DropRequest item;item.avatar=reader.readInt32();
    const bool validInstance=reader.readBit()!=0,validItem=reader.readBit()!=0;
    const auto low=reader.readUInt32(),high=reader.readUInt32();
    item.instance=low|(std::uint64_t(high)<<32);
    item.type=reader.readInt32();item.id=reader.readInt32();
    if(!reader.readBit())return false;
    item.count=reader.readInt32();
    if(reader.readBit()||reader.isError()||!reader.atEnd()||item.avatar!=0||
       !validInstance||!validItem||!item.instance||item.type<=0||item.id<=0||item.count<=0)return false;
    out=item;return true;
}
}

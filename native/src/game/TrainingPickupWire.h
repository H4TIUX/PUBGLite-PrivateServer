#pragma once
#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include "net/UeBitStream.h"

namespace ogbg::game::training {
// A ground pickup can name a slot with a non-hardcoded FName. The client may
// send different casing for that name (for example, "subSlot").
inline bool readPickupEquipSlot(net::BitReader& reader,std::string& slot){
    if(reader.readBit()||reader.isError())return false;
    auto value=reader.readString();const auto number=reader.readUInt32();
    if(reader.isError()||value.empty()||value.size()>64||number!=0)return false;
    constexpr const char* slots[]={"MainSlot1","MainSlot2","SubSlot","MeleeSlot","GrenadeSlot"};
    for(const char* name:slots){
        const auto equalAscii=[](char a,char b){
            const auto lower=[](char c){return c>='A'&&c<='Z'?c+('a'-'A'):c;};
            return lower(a)==lower(b);
        };
        const std::string_view canonical=name;
        if(value.size()==canonical.size()&&std::equal(value.begin(),value.end(),canonical.begin(),equalAscii)){
            slot=canonical;
            return true;
        }
    }
    slot=std::move(value);
    return true;
}
}

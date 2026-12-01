#pragma once

#include <cmath>
#include <cstdint>
#include "net/ObjectReferenceWire.h"
#include "net/NetObjectIds.h"

namespace ogbg::game::movement {
// This is the position reported by the client, not a server physics result.
struct ClientMove {
    float timestamp=0, acceleration[3]{}, location[3]{};
    std::uint8_t flags=0, mode=0;
    std::uint32_t view=0;
    bool hasView=false;
    std::uint32_t baseGuid=0;
    std::string baseComponent,baseOwner,baseLevel,basePackage;
    std::vector<std::string> basePrefix;
    std::uint32_t baseTailGuid=0;
    std::uint64_t deathBoxBaseId=0;
};

// A client bunch can contain actor RPCs before the movement subobject, and
// one movement block can carry an old move followed by the current move.
// Stay within both length envelopes and visit every matching RPC in order.
template<class Visitor>
bool visitClientMovementRpcs(net::BitReader reader,std::uint32_t movementGuid,Visitor&& visit){
    while(!reader.isError()&&!reader.atEnd()){
        if(reader.bitsLeft()<10)return false;
        const bool properties=reader.readBit()!=0,actor=reader.readBit()!=0;
        net::ClientObjectReference component;
        if(!actor&&!net::readClientObjectReference(reader,component))return false;
        const auto bits=reader.readIntPacked();
        if(reader.isError()||bits>reader.bitsLeft())return false;
        const auto end=reader.posBits()+bits;
        if(!properties&&!actor&&component.guid==movementGuid){
            auto block=reader;block.setNumBits(end);
            while(!block.isError()&&!block.atEnd()){
                const auto field=block.readIntWrapped(32);
                const auto parameterBits=block.readIntPacked();
                if(block.isError()||parameterBits>block.bitsLeft())return false;
                const auto parameterEnd=block.posBits()+parameterBits;
                if(field>=7&&field<=10){
                    auto parameters=block;parameters.setNumBits(parameterEnd);
                    visit(field,parameters);
                }
                block.skipBits(parameterEnd-block.posBits());
            }
            if(block.isError())return false;
        }
        reader.skipBits(end-reader.posBits());
    }
    return !reader.isError();
}

inline bool completeAssignedMovementBase(ClientMove& move,const net::NetObjectIds& ids){
    if(!move.baseGuid)return true;
    if(!move.baseComponent.empty()&&!move.baseOwner.empty()&&!move.baseLevel.empty()&&!move.basePackage.empty())return true;
    auto hierarchy=move.basePrefix;
    const auto tail=move.baseTailGuid?move.baseTailGuid:hierarchy.empty()?move.baseGuid:0;
    if(tail){std::vector<std::string> known;if(!ids.hierarchy(tail,known))return false;hierarchy.insert(hierarchy.end(),known.begin(),known.end());}
    if(hierarchy.size()!=5||hierarchy[2]!="PersistentLevel")return false;
    move.baseComponent=hierarchy[0];move.baseOwner=hierarchy[1];
    move.baseLevel=hierarchy[3];move.basePackage=hierarchy[4];return true;
}

inline bool packedVector(net::BitReader& r,int maxBits,float scale,float (&value)[3]) {
    const int bits=r.readIntWrapped(maxBits);
    if(r.isError()||bits<0||bits>=maxBits)return false;
    const int width=bits+2;
    const std::int64_t bias=std::int64_t(1)<<(bits+1);
    for(auto& component:value){
        std::uint64_t encoded=0;
        for(int i=0;i<width;++i)encoded|=std::uint64_t(r.readBit())<<i;
        component=static_cast<float>(static_cast<std::int64_t>(encoded)-bias)/scale;
    }
    return !r.isError();
}

// Decode the latest sample in ServerMove or ServerMoveDual. Old moves have no
// location and are acknowledged separately. All reads stay inside the RPC.
inline bool readClientMove(net::BitReader& r,ClientMove& move,bool dual=false) {
    if(dual){
        const float earlierTime=r.readBit()?r.readFloat():0.f;
        float earlierAcceleration[3]{};
        if(r.readBit()&&!packedVector(r,24,10.f,earlierAcceleration))return false;
        if(r.readBit())r.readUInt8();  // earlier compressed flags
        if(r.readBit())r.readUInt32(); // earlier view
        if(r.isError()||!std::isfinite(earlierTime)||earlierTime<0)return false;
    }
    if(!r.readBit())return false;
    move.timestamp=r.readFloat();
    if(r.readBit()&&!packedVector(r,24,10.f,move.acceleration))return false;
    if(!r.readBit()||!packedVector(r,30,100.f,move.location))return false;
    if(r.readBit())move.flags=static_cast<std::uint8_t>(r.readUInt8());
    if(r.readBit())r.readUInt8(); // client roll
    // RPC parameters are initialized to zero when their send bit is clear;
    // this is a zero rotation, not a request to retain the preceding view.
    move.hasView=true;move.view=r.readBit()?r.readUInt32():0;
    if(r.readBit()){
        net::ClientObjectReference base;
        if(!net::readClientObjectReference(r,base))return false;
        move.baseGuid=base.guid;
        for(const auto* part=&base;part;part=part->outer.get()){
            if(part->path.empty()){move.baseTailGuid=part->guid;break;}
            move.basePrefix.push_back(part->path);
        }
        move.baseComponent=base.path;
        if(base.outer)move.baseOwner=base.outer->path;
        if(base.outer&&base.outer->outer&&base.outer->outer->path=="PersistentLevel"&&
           base.outer->outer->outer){
            move.baseLevel=base.outer->outer->outer->path;
            if(base.outer->outer->outer->outer)move.basePackage=base.outer->outer->outer->outer->path;
        }
    }
    if(r.readBit()){ // optional base bone FName
        if(r.readBit())r.readIntWrapped(410);
        else {r.readString();r.readUInt32();}
    }
    if(r.readBit())move.mode=static_cast<std::uint8_t>(r.readUInt8());
    if(r.isError()||!r.atEnd()||!std::isfinite(move.timestamp)||move.timestamp<0)return false;
    for(float value:move.location)if(!std::isfinite(value)||std::fabs(value)>20000000.f)return false;
    return true;
}
}

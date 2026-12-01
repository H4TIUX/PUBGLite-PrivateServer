#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include "net/UeBitStream.h"

namespace ogbg::game::movement {
// Client-reported vault task; recording it does not verify world collision.
struct ClientVault {
    float additiveEndZ=0, direction=0, distance=0, speed=0;
    float apex[3]{},apexAdditive[3]{},end[3]{},start[3]{};
    float jumpStart[3]{},impact[3]{};
    bool endToFall=false,isClimb=false;
    std::uint8_t animation=0;
    std::string objectName;
};

// EVaultAnimType: LedgeGrab_* includes the up/high/low climb and vault variants.
inline bool isLedgeGrab(unsigned animation){return animation>=40&&animation<=66;}

// The observer multicast carries just InVaultTask. The request's separately
// serialized climb flag, trace vectors and object name are server inputs.
inline void writeVaultTask(net::BitWriter& w,const ClientVault& task){
    w.writeBit(1);
    w.writeFloat(task.additiveEndZ);
    w.writeBit(task.endToFall);
    w.writeFloat(task.direction);
    w.writeFloat(task.distance);
    w.writeIntWrapped(task.animation,128);
    w.writeFloat(task.speed);
    for(const auto* vector:{task.apex,task.apexAdditive,task.end,task.start})
        for(int i=0;i<3;++i)w.writeFloat(vector[i]);
}

inline bool readClientVault(net::BitReader& r,ClientVault& task){
    if(!r.readBit())return false; // InVaultTask must be present.
    task.additiveEndZ=r.readFloat();
    task.endToFall=r.readBit()!=0;
    task.direction=r.readFloat();
    task.distance=r.readFloat();
    task.animation=static_cast<std::uint8_t>(r.readIntWrapped(128));
    task.speed=r.readFloat();
    for(auto* vector:{task.apex,task.apexAdditive,task.end,task.start})
        for(int i=0;i<3;++i)vector[i]=r.readFloat();
    task.isClimb=r.readBit()!=0;
    if(r.readBit())for(float& value:task.jumpStart)value=r.readFloat();
    if(r.readBit())for(float& value:task.impact)value=r.readFloat();
    if(r.readBit()){
        if(r.readBit())r.readIntWrapped(410); // hardcoded FName
        else {task.objectName=r.readString();r.readUInt32();}
    }
    if(r.isError()||!r.atEnd()||task.animation==0||task.animation>66||
       !std::isfinite(task.additiveEndZ)||!std::isfinite(task.direction)||
       !std::isfinite(task.distance)||!std::isfinite(task.speed))return false;
    for(const auto* vector:{task.apex,task.apexAdditive,task.end,task.start,task.jumpStart,task.impact})
        for(int i=0;i<3;++i)if(!std::isfinite(vector[i])||std::fabs(vector[i])>20000000.f)return false;
    return true;
}
}

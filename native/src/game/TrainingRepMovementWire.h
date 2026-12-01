#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include "net/UeBitStream.h"

namespace ogbg::game::training {
// FRepMovement's packed vector, with the quantization level supplied by the
// actor class. Callers must validate finite, in-range values before encoding.
inline bool repMovementVector(net::BitWriter& w,const float (&value)[3],unsigned quantization,float worldLimit=400000.f){
    const int scale=quantization==2?100:quantization==1?10:1;
    const unsigned maxBits=quantization==2?30:quantization==1?27:24;
    if(quantization>2)return false;
    int values[3]{};unsigned maximum=0;
    for(int i=0;i<3;++i){
        if(!std::isfinite(value[i])||std::fabs(value[i])>worldLimit)return false;
        values[i]=static_cast<int>(std::round(value[i]*scale));
        maximum=(std::max)(maximum,static_cast<unsigned>(std::abs(values[i])));
    }
    unsigned n=0;while(n+1<maxBits&&(1u<<(n+1))<=maximum)++n;
    if(n+2>=31||maximum>=static_cast<unsigned>(1u<<(n+1)))return false;
    w.writeIntWrapped(n,maxBits);const int bias=1<<(n+1);
    for(int value:values)w.writeIntWrapped(value+bias,1<<(n+2));
    return !w.isError();
}
inline bool repMovement(net::BitWriter& w,const float (&location)[3],const float (&velocity)[3],
                        const float (&rotation)[3],unsigned locQ,unsigned velQ,unsigned rotQ,float worldLimit=400000.f){
    if(rotQ>1)return false;
    for(float value:rotation)if(!std::isfinite(value)||std::fabs(value)>360000.f)return false;
    w.writeBit(0);w.writeBit(0); // awake, non-physics
    if(!repMovementVector(w,location,locQ,worldLimit))return false;
    const unsigned modulus=rotQ?65536u:256u;
    for(float angle:rotation){
        const unsigned value=static_cast<unsigned>(static_cast<int>(std::lround(angle*modulus/360.f)))&(modulus-1);
        w.writeBit(value!=0);if(value)w.writeIntWrapped(value,modulus);
    }
    return repMovementVector(w,velocity,velQ);
}
inline bool repMovementAtRest(net::BitWriter& w,const float (&location)[3],unsigned locQ,unsigned velQ,unsigned rotQ,
                              float worldLimit=400000.f){
    const float zero[3]{};return repMovement(w,location,zero,zero,locQ,velQ,rotQ,worldLimit);
}
}

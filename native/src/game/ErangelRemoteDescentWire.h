#pragma once
#include "game/FfaRemoteMotion.h"
#include "net/UeBitStream.h"
namespace ogbg::game::erangel {
// RepLayout handles from the stock TslSkydiveComponent/SimulationStep schema.
inline bool remoteDescentProperties(net::BitWriter& writer,unsigned state,
                                     const ffa::RemoteMotion& motion,std::uint16_t sequence) {
    if(state>4||!motion.valid)return false;
    for(float p:motion.location)if(!std::isfinite(p))return false;
    for(float v:motion.velocity)if(!std::isfinite(v))return false;
    const bool diving=state==1;
    const bool active=state!=0;
    const float yaw=float(motion.view>>16)*(360.f/65536.f);
    writer.writeBit(0);
    writer.writeIntPacked(1);writer.writeBit(active);
    if(active) {
        writer.writeIntPacked(5);writer.writeBit(diving);
        for(unsigned field=6;field<=12;++field) {
            writer.writeIntPacked(field);
            writer.writeFloat(field==7?(diving?-75.f:0.f):field==10?yaw:
                (field==6||field==11)&&diving?1.f:0.f);
        }
        writer.writeIntPacked(13);
        for(float p:motion.location)writer.writeFloat(p);
        writer.writeIntPacked(14);
        writer.writeBit(0);writer.writeBit((motion.view>>16)!=0);
        if(motion.view>>16)writer.writeIntWrapped(motion.view>>16,65536);
        writer.writeBit(0);
        writer.writeIntPacked(15);writer.writeIntWrapped(sequence,65536);
        writer.writeIntPacked(16);
        for(float v:motion.velocity)writer.writeFloat(v);
    }
    writer.writeIntPacked(17);writer.writeIntWrapped(state,8);
    writer.writeIntPacked(0);
    return !writer.isError();
}
}

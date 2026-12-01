#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include "game/TrainingMovementWire.h"

namespace ogbg::game::ffa {
// The native aim animation takes pitch/yaw/roll as normalized angles
// encoded with a midpoint of 32768. Packed control angles wrap at 65536.
inline std::array<std::uint16_t,3> remoteAimOffsets(std::uint32_t view) {
    return {static_cast<std::uint16_t>((view & 0xffffu) ^ 0x8000u),
            static_cast<std::uint16_t>((view >> 16) ^ 0x8000u), 32768u};
}

// Observer animation data derived from accepted client movement. This is not
// authoritative physics. Discontinuities must never become running velocity.
struct RemoteMotion {
    float location[3]{},velocity[3]{},timestamp=0;
    float serverTransformTime = 0.f;
    std::uint32_t view=0;
    std::optional<std::array<std::uint16_t,3>> aimOffsets;
    std::uint8_t mode=0,flags=0;
    std::int8_t peek=0;
    bool sprinting=false;
    bool allowGroundPrediction=true;
    bool valid=false;
    std::uint32_t baseGuid=0;
    std::uint64_t deathBoxBaseId=0;
    std::string baseComponent,baseOwner,baseLevel,basePackage;

    void update(const movement::ClientMove& sample,bool resolved,bool teleport){
        if(!resolved){valid=false;std::fill(velocity,velocity+3,0.f);return;}
        const float dt=sample.timestamp-timestamp;
        if(!valid||teleport||dt<0.f||dt>0.25f){std::fill(velocity,velocity+3,0.f);}
        else if(dt>0.f){
            bool continuous=true;
            for(int i=0;i<3;++i){
                velocity[i]=(sample.location[i]-location[i])/dt;
                if(!std::isfinite(velocity[i])||std::fabs(velocity[i])>5000.f)continuous=false;
            }
            if(!continuous)std::fill(velocity,velocity+3,0.f);
        }
        std::copy(sample.location,sample.location+3,location);timestamp=sample.timestamp;
        view=sample.view;mode=sample.mode;flags=sample.flags;valid=true;
        baseGuid=sample.baseGuid;baseComponent=sample.baseComponent;
        deathBoxBaseId=sample.deathBoxBaseId;
        baseOwner=sample.baseOwner;baseLevel=sample.baseLevel;basePackage=sample.basePackage;
    }
    std::uint8_t pose()const{
        if(mode==4)return sprinting?7:6;
        switch(flags&0x70){
            case 0x40:return sprinting?4:1;
            case 0x10:return sprinting?5:2;
            default:return sprinting?3:0;
        }
    }
};
}

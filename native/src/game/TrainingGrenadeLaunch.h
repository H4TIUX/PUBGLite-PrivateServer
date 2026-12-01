#pragma once

#include "TrainingGrenadeDefaults.h"
#include <array>
#include <cmath>

namespace ogbg::game::training {
// Test-only launch point: asset position for the selected pose transformed by
// the measured parent yaw. The caller must establish that yaw and pose match
// the character's actual collision component before using it authoritatively.
inline std::array<float,3> throwOrigin(const float (&position)[3],float parentYawRadians,unsigned pose,bool low){
 if(pose>=3||!std::isfinite(parentYawRadians))return {NAN,NAN,NAN};
 const auto& offset=low?kGrenadeLowThrowLocations[pose]:kGrenadeHighThrowLocations[pose];const float c=std::cos(parentYawRadians),s=std::sin(parentYawRadians);
 return {position[0]+c*offset[0]-s*offset[1],position[1]+s*offset[0]+c*offset[1],position[2]+offset[2]};
}
inline std::array<float,3> highThrowOrigin(const float (&position)[3],float yaw,unsigned pose){return throwOrigin(position,yaw,pose,false);}
inline std::array<float,3> lowThrowOrigin(const float (&position)[3],float yaw,unsigned pose){return throwOrigin(position,yaw,pose,true);}
}

#pragma once

// Experimental coverage approximation. The real game's visibility logic is
// not yet established; callers must keep this out of normal gameplay.
#include "TrainingStaticCollision.h"
#include <cmath>

namespace ogbg::game::training::collision {
template<class Occluded>
bool anyCapsuleAxisVisible(Vec3 origin,Vec3 center,float radius,float halfHeight,Occluded&& occluded){
 if(!std::isfinite(radius)||!std::isfinite(halfHeight)||radius<=0||halfHeight<radius)return false;
 const float axis=halfHeight-radius;
 for(float offset:{0.f,axis,-axis})if(!occluded(origin,Vec3{center.x,center.y,center.z+offset}))return true;
 return false;
}
}

#pragma once

#include <algorithm>
#include <cmath>
#include <optional>

namespace ogbg::game::training {
// Values and curve keys read from the original Training pawn's movement
// component. The original damage routine combines the curve for horizontal
// speed with the excess vertical speed, then applies the component factor.
inline float fallHorizontalCurve(float speed) {
    // The first authored key uses constant interpolation, not linear.
    if(speed<834.f)return 0.f;
    if(speed>=1778.f)return 1000.f;
    const float width=944.f,t=(speed-834.f)/width,t2=t*t,t3=t2*t;
    return (2*t3-3*t2+1)*10.f+(-2*t3+3*t2)*1000.f+(t3-t2)*(1.682464f*width);
}

inline std::optional<float> fallDamage(float vx,float vy,float vz) {
    if(!std::isfinite(vx)||!std::isfinite(vy)||!std::isfinite(vz))return {};
    const float horizontal=std::hypot(vx,vy);
    if(!std::isfinite(horizontal))return {};
    const float vertical=(std::max)(std::abs(vz)-1300.f,0.f);
    return std::hypot(fallHorizontalCurve(horizontal),vertical)*0.1f;
}
}

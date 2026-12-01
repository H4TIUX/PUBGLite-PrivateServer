#pragma once
#include <algorithm>
#include <cmath>
#include <optional>

namespace ogbg::game::training {
// Values and tangents sampled from the installed FlashBangDebuffCurve.
// Cover blocks the blinding effect. Nearby listeners still get the stock sound debuff.
struct FlashExposure { bool soundOnly; float duration; };
inline float flashCubic(float x,float x0,float y0,float leave0,float x1,float y1,float arrive1){
 const float t=std::clamp((x-x0)/(x1-x0),0.f,1.f),t2=t*t,t3=t2*t,dx=x1-x0;
 return (2*t3-3*t2+1)*y0+(t3-2*t2+t)*dx*leave0+(-2*t3+3*t2)*y1+(t3-t2)*dx*arrive1;
}
inline std::optional<FlashExposure> flashExposure(float distance,bool facing,bool visible=true){
 if(!std::isfinite(distance)||distance<0.f||distance>=1500.f)return {};
 if(!visible)return FlashExposure{true,7.f};
 if(facing){const float d=distance<=1200.f?flashCubic(distance,0,7,0,1200,5.5f,-0.003732f):flashCubic(distance,1200,5.5f,-0.003732f,1500,3,-0.006479f);return FlashExposure{false,d};}
 if(distance<=550.f)return FlashExposure{false,flashCubic(distance,0,4,0,550,2.5f,-0.007288f)};
 return FlashExposure{true,7.f}; // game-authored validity for buff_stun_only_sound
}
}

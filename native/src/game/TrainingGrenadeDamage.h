#pragma once

// Frag radial curve from installed Lite blueprint values and two measured
// reference-host samples. Cover, armor and affected actors are separate.
#include "TrainingGrenadeDefaults.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace ogbg::game::training {
inline std::optional<float> fragDamageAtDistance(float distance){
 if(!std::isfinite(distance)||distance<0)return {};
 if(distance>kGrenadeDamageRadiusOuter)return 0.f;
 if(distance<=kGrenadeDamageRadiusInner)return kGrenadeHealthDamageInner;
 const float range=float(kGrenadeDamageRadiusOuter-kGrenadeDamageRadiusInner);
 if(range<=0)return {};
 const float fraction=(std::max)(0.f,(std::min)(1.f,(distance-kGrenadeDamageRadiusInner)/range));
 return kGrenadeHealthDamageOuter+(kGrenadeHealthDamageInner-kGrenadeHealthDamageOuter)*std::pow(1.f-fraction,kGrenadeDamageFallOffParam);
}
}

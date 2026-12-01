#pragma once

#include <cmath>
#include <optional>

namespace ogbg::game::ffa {
// Arithmetic used by the existing graphical host's FlushServerNotifyHitList
// handler. This is a reference for tests; it is not connected to hit RPCs.
enum class HitRegion { Head, UpperBody, Other };
struct DamageResult {float raw=0,healthDamage=0,durabilityAfter=0;};

inline std::optional<DamageResult> referenceDamage(float baseDamage,float coefficient,float rangeModifier,float referenceDistance,float distance,HitRegion region,int armorId,float durability){
    if(!std::isfinite(baseDamage)||!std::isfinite(coefficient)||!std::isfinite(rangeModifier)||!std::isfinite(referenceDistance)||!std::isfinite(distance)||!std::isfinite(durability)||baseDamage<0||coefficient<0||rangeModifier<=0||referenceDistance<=0||distance<0)return std::nullopt;
    const float raw=baseDamage*std::pow(rangeModifier,distance/referenceDistance)*coefficient;
    if(!std::isfinite(raw))return std::nullopt;
    const bool helmet=region==HitRegion::Head&&armorId>=502001&&armorId<=502003;
    const bool vest=region==HitRegion::UpperBody&&armorId>=503001&&armorId<=503003;
    if((!helmet&&!vest)||durability<=0)return DamageResult{raw,raw,durability};
    const int level=armorId%1000;const float reduction=level==1?.30f:level==2?.40f:.55f;
    const float factor=helmet?(level==1?.40f:level==2?.45f:.50f):(level==1?.65f:level==2?.70f:.75f);
    return DamageResult{raw,raw*(1.f-reduction),durability-raw*factor};
}
}

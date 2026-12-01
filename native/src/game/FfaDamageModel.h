#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include "game/FfaDamageReference.h"
#include "game/FfaWeaponDamageData.h"

namespace ogbg::game::ffa {
// The melee skill supplies the base strike damage before armor is applied.
inline std::optional<DamageResult> meleeDamage(float base,bool head,int armorId,float durability){
    const auto region=head?HitRegion::Head:HitRegion::UpperBody;
    auto result=referenceDamage(base,head?1.5f:1.f,1.f,1.f,0.f,region,armorId,durability);
    if(result)result->durabilityAfter=(std::max)(0.f,result->durabilityAfter);
    return result;
}

// Arithmetic reference only. Hit validity, duplicate suppression, armor
// replication, death and scoring are deliberately handled elsewhere.
inline std::optional<DamageResult> weaponDamage(int itemId,const std::string& bone,
                                               float distance,int armorId,float durability){
    const auto* weapon=weaponDamageData(itemId);if(!weapon)return {};
    HitRegion region=HitRegion::Other;float coefficient=0.f;
    if(bone=="Head"||bone=="neck_01"){region=HitRegion::Head;coefficient=weapon->head;}
    else if(bone=="clavicle_r"||bone=="clavicle_l"||bone=="spine_03"||bone=="spine_02"){
        region=HitRegion::UpperBody;coefficient=weapon->upperBody;
    }else if(bone=="pelvis")coefficient=weapon->lowerBody;
    else if(bone=="thigh_r"||bone=="thigh_l"||bone=="calf_r"||bone=="calf_l")coefficient=weapon->legs;
    else if(bone=="foot_r"||bone=="foot_l")coefficient=weapon->foot;
    else if(bone=="upperarm_r"||bone=="upperarm_l"||bone=="lowerarm_r"||bone=="lowerarm_l")coefficient=weapon->arms;
    else if(bone=="hand_r"||bone=="hand_l")coefficient=weapon->hand;
    else return {}; // Unknown bones need measurement; never invent damage.
    auto result=referenceDamage(weapon->base,coefficient,weapon->rangeModifier,
                                weapon->referenceDistance,distance,region,armorId,durability);
    if(result)result->durabilityAfter=(std::max)(0.f,result->durabilityAfter);
    return result;
}
}

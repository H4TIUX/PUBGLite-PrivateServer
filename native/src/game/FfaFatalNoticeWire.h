#pragma once
#include <string>
#include "net/UeBitStream.h"

namespace ogbg::game::ffa {
// BroadcastFatalDamageToClient uses EDamageType, which differs from the
// EDamageTypeCategory used to calculate damage and collect telemetry.
enum class FatalDamageType : int {
    Shot = 1,
    BlueZone = 13,
    Drowning = 14,
    Fall = 15,
    Melee = 16,
    Grenade = 17,
    Burning = 18,
    VehicleImpact = 20,
    VehicleExplosion = 21,
};

constexpr int damageType(FatalDamageType value) {
    return static_cast<int>(value);
}
enum class FatalDamageRelationship : int {
    OwnSideIsCauser = 0,
    NotRelated = 1,
};

constexpr FatalDamageRelationship killfeedRelationship(unsigned killer, unsigned recipient) {
    return killer && killer == recipient ? FatalDamageRelationship::OwnSideIsCauser : FatalDamageRelationship::NotRelated;
}

struct FatalNotice {
    std::string causer,victim;
    int damageType=0,item=0,kills=0;
    bool head=false,awardKill=false;
    FatalDamageRelationship relationship = FatalDamageRelationship::NotRelated;
};
// BroadcastFatalDamageToClient: root parameter order measured in the original
// controller. An environmental death has a victim but no killer/kill award.
inline bool fatalNotice(net::BitWriter& w,const FatalNotice& n){
    const bool unarmed=n.awardKill&&n.damageType==16&&n.item==-1;
    if(n.victim.empty()||n.damageType<=0||(n.item<0&&!unarmed)||n.kills<0||
       (n.awardKill&&(n.causer.empty()||n.kills<=0||(!unarmed&&n.item<=0))))return false;
    w.writeBit(!n.causer.empty());if(!n.causer.empty())w.writeString(n.causer);
    w.writeBit(1);w.writeString(n.victim);
    w.writeBit(1);w.writeInt32(n.damageType);
    w.writeBit(n.item!=0);if(n.item)w.writeInt32(n.item);
    w.writeBit(n.head?1:0);
    w.writeBit(1);w.writeInt32(2); // FinishedLastBreath
    w.writeBit(1);w.writeInt32(static_cast<int>(n.relationship));
    w.writeBit(0); // previous HealthyAlive
    w.writeBit(n.awardKill);if(n.awardKill)w.writeString(n.causer);
    w.writeBit(n.awardKill);if(n.awardKill)w.writeInt32(n.kills);
    w.writeBit(0);w.writeBit(0); // no teams
    return !w.isError();
}
}

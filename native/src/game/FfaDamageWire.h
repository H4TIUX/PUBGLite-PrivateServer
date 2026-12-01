#pragma once
#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include "net/UeBitStream.h"
#include "game/InventoryWire.h"
#include "game/TrainingGrenadeDefaults.h"

namespace ogbg::game::ffa {
struct DamageHit {
    float point[3]{},normal[3]{},traceStart[3]{};
    float location[3]{};bool separateLocation=false;
    std::uint32_t actor=0,component=0;
    std::string bone="None";
    std::uint32_t physicalMaterial=0;
};
// FVector_NetQuantize, measured native serializer: unit precision, MaxBits 20.
inline bool hitVector(net::BitWriter& w,const float* value){
    int packed[3]{};unsigned maximum=0;
    for(int i=0;i<3;++i){
        if(!std::isfinite(value[i])||std::abs(value[i])>=1048576.f)return false;
        packed[i]=static_cast<int>(std::floor(value[i]+.5f));
        maximum=(std::max)(maximum,static_cast<unsigned>(std::abs(packed[i])));
    }
    unsigned bits=0;while(bits<19&&(1u<<(bits+1))<=maximum)++bits;
    const int bias=1<<(bits+1);if(maximum>=unsigned(bias))return false;
    w.writeIntWrapped(bits,20);
    for(int x:packed)w.writeIntWrapped(x+bias,1<<(bits+2));
    return !w.isError();
}
inline bool hitNormal(net::BitWriter& w,const float* normal){
    for(int i=0;i<3;++i){
        if(!std::isfinite(normal[i])||std::abs(normal[i])>1.f)return false;
        const int n=static_cast<int>(std::floor(normal[i]*32767.f+.5f))+32768;
        w.writeIntWrapped(n,65536);
    }
    return !w.isError();
}
// Original FHitResult::NetSerialize: seven flags (not an eight-bit byte),
// time, location, normal, optional duplicate fields, trace and object references.
inline bool hitResult(net::BitWriter& w,const DamageHit& hit){
    if(!hit.actor)return false;
    const auto flags=hit.separateLocation?0x79u:0x7du;
    for(unsigned bit=0;bit<7;++bit)w.writeBit((flags>>bit)&1u);
    w.writeFloat(1.f);
    if(!hitVector(w,hit.separateLocation?hit.location:hit.point)||!hitNormal(w,hit.normal)||
       (hit.separateLocation&&!hitVector(w,hit.point))||
       !hitVector(w,hit.traceStart)||!hitVector(w,hit.point))return false;
    w.writeIntPacked(hit.physicalMaterial);
    w.writeIntPacked(hit.actor);w.writeIntPacked(hit.component);
    inventory::name(w,hit.bone);
    return !w.isError();
}
// A measured player capsule supplies the visual contact point. This does not
// claim skeletal-mesh raycast parity with the graphical engine's collision.
inline std::optional<DamageHit> capsuleDamageHit(const float* center,float radius,float halfHeight,
                                                const float* origin,std::uint32_t actor,std::uint32_t mesh){
    if(!actor||!mesh||!std::isfinite(radius)||!std::isfinite(halfHeight)||radius<=0||halfHeight<radius)return {};
    DamageHit hit;hit.actor=actor;hit.component=mesh;
    for(int i=0;i<3;++i){if(!std::isfinite(center[i])||!std::isfinite(origin[i]))return {};hit.point[i]=center[i];hit.traceStart[i]=origin[i];}
    const float axis=halfHeight-radius;
    hit.point[2]=(std::max)(center[2]-axis,(std::min)(center[2]+axis,origin[2]));
    double length=0;for(int i=0;i<3;++i){hit.normal[i]=origin[i]-hit.point[i];length+=double(hit.normal[i])*hit.normal[i];}
    length=std::sqrt(length);
    for(int i=0;i<3;++i){hit.normal[i]=length>0?static_cast<float>(hit.normal[i]/length):0.f;hit.point[i]+=hit.normal[i]*radius;}
    return hit;
}
// The original cached FRepLayout sorts reflected members within structs,
// including inherited members; RPC root parameters retain declaration order.
inline std::optional<net::BitWriter> radialDamage(float damage,const float* origin,
                                   std::uint32_t damageType,std::uint32_t instigator,
                                   float healthAfter,const DamageHit& hit){
    net::BitWriter args(2048);
    args.writeBit(1);args.writeFloat(damage);
    args.writeBit(1);
    args.writeInt32(0); // AttackId.ID
    args.writeIntWrapped(1,65536); // ComponentHits: stock GetBestHitInfo requires one
    if(!hitResult(args,hit))return {};
    for(int i=0;i<3;++i)args.writeFloat(origin[i]); // DamageStartLocation
    args.writeIntPacked(damageType);
    for(int i=0;i<3;++i)args.writeFloat(origin[i]); // Origin
    args.writeFloat(training::kGrenadeHealthDamageInner); // Params.BaseDamage
    args.writeFloat(training::kGrenadeDamageFallOffParam);
    args.writeFloat(float(training::kGrenadeDamageRadiusInner));
    args.writeFloat(training::kGrenadeHealthDamageOuter); // MinimumDamage
    args.writeFloat(float(training::kGrenadeDamageRadiusOuter));
    args.writeBit(instigator!=0);if(instigator)args.writeIntPacked(instigator);
    args.writeBit(healthAfter!=0.f);if(healthAfter!=0.f)args.writeFloat(healthAfter);
    args.writeBit(healthAfter<=0.f);args.writeBit(0);
    if(args.isError())return {};
    return args;
}

inline std::optional<net::BitWriter> pointDamage(float damage,std::uint32_t attackId,
        std::uint32_t damageType,std::uint32_t instigator,float healthAfter,
        const DamageHit& hit,const float* direction,bool head){
    if(!std::isfinite(damage)||damage<=0.f||!damageType||!std::isfinite(healthAfter)||healthAfter<0.f)return {};
    net::BitWriter args(2048);
    args.writeBit(1);args.writeFloat(damage);
    args.writeBit(1);args.writeUInt32(attackId);args.writeFloat(damage);args.writeIntPacked(damageType);
    if(!hitResult(args,hit)||!hitNormal(args,direction))return {};
    args.writeBit(instigator!=0);if(instigator)args.writeIntPacked(instigator);
    args.writeBit(healthAfter!=0.f);if(healthAfter!=0.f)args.writeFloat(healthAfter);
    args.writeBit(healthAfter<=0.f);args.writeBit(head?1:0);
    if(args.isError())return {};
    return args;
}
}

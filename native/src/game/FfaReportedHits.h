#pragma once
#include "game/FfaHitCandidate.h"
#include "net/ReliablePartialBunch.h"

namespace ogbg::game::ffa {
struct DecodedReportedHit {
    std::uint32_t attackId=0;
    std::uint16_t ammoId=0;
    ReportedHitCandidate reported;
    net::ClientObjectReference worldActor, worldMesh;
};
inline bool skipHitChecksums(net::BitReader& r){
    const auto lo=r.readUInt8();const auto hi=r.readUInt8();
    const auto count=lo|(hi<<8);
    if(r.isError()||count>128||std::size_t(count)*32>r.bitsLeft())return false;
    for(unsigned i=0;i<count;++i)r.readUInt32();
    return !r.isError();
}
// Original FlushServerNotifyHitList FRepLayout, measured read-only in the
// 1.4.2.681 client. The complete prefix provides the actual AttackId/AmmoId;
// no bit-pattern search or fixed offset is used. This decodes reports, not
// authoritative collision or the original anti-cheat checksums.
enum class ReportedBoneNames { InlineOnly, InlineOrNone };

template<class IsTargetMesh>
inline std::optional<std::vector<DecodedReportedHit>> readReportedHitsRpc(
        net::BitReader r,std::size_t bits,const IsTargetMesh& isTargetMesh,
        ReportedBoneNames boneNames=ReportedBoneNames::InlineOnly, bool includeWorldObjects=false){
    if(bits>r.bitsLeft()||bits>net::ReliablePartialBunch::maxBits)return {};
    r.setNumBits(r.posBits()+bits);
    if(r.readIntWrapped(18)!=3)return {};
    const auto args=r.readIntPacked();
    if(r.isError()||args!=r.bitsLeft()||!r.readBit())return {};
    const auto lo=r.readUInt8();const auto hi=r.readUInt8();
    const auto count=lo|(hi<<8);
    if(r.isError()||count>64)return {};
    std::vector<DecodedReportedHit> result;
    for(unsigned n=0;n<count;++n){
        DecodedReportedHit hit;float vector[3]{};
        r.readUInt32(); // AimbotCallerCheck
        for(int i=0;i<6;++i)r.readIntWrapped(65536); // AimDir, AmmoDir
        const auto ammoLo=r.readUInt8();const auto ammoHi=r.readUInt8();hit.ammoId=static_cast<std::uint16_t>(ammoLo|(ammoHi<<8));
        if(!movement::packedVector(r,20,1.f,vector))return {}; // AmmoVelocity
        r.readUInt32();r.readUInt32(); // Attachmentchksum, AttachmentTotal
        hit.attackId=r.readUInt32();
        r.readUInt32();r.readUInt32();r.readUInt32(); // Body/Bone/checksum_direction
        if(!skipHitChecksums(r))return {};
        for(int i=0;i<3;++i)if(!movement::packedVector(r,30,100.f,vector))return {}; // client-origin vectors
        const auto pitch=r.readFloat();const auto yaw=r.readFloat();
        if(!std::isfinite(pitch)||!std::isfinite(yaw))return {};
        r.readUInt32();r.readUInt32();r.readUInt32(); // HookCount/Detected/Type
        r.readUInt8();r.readUInt8(); // IsBodyPenetrated, IsUnderwater
        if(!movement::packedVector(r,30,100.f,vector))return {}; // LocalOriginAttackerLoc
        r.readUInt32();if(!skipHitChecksums(r))return {}; // LocationChecksum, LogChecksums
        if(r.readBit()){
            // Vehicle hull reports use the built-in NAME_None rather than
            // the inline string and instance number used by wheel bones.
            if(boneNames!=ReportedBoneNames::InlineOrNone||r.readIntWrapped(512)!=0||r.isError())return {};
            hit.reported.bone="None";
        }else{
            hit.reported.bone=r.readString();
            if(r.isError()||hit.reported.bone.empty()||hit.reported.bone.size()>32||r.readUInt32()!=0)return {};
        }
        net::ClientObjectReference mesh,actor;
        if(!net::readClientObjectReference(r,mesh))return {};
        auto peek=r;if(!net::readClientObjectReference(peek,actor))return {};
        hit.reported.actorGuid=actor.guid;
        hit.reported.impact=readReportedImpactFields(r,actor.guid);
        if(!hit.reported.impact)return {};
        if(isTargetMesh(actor.guid,mesh)) {
            result.push_back(std::move(hit));
        } else if(includeWorldObjects && actor.guid && hit.reported.bone=="None") {
            hit.worldActor=std::move(actor);
            hit.worldMesh=std::move(mesh);
            result.push_back(std::move(hit));
        }
    }
    if(r.isError()||!r.atEnd())return {};
    return result;
}
inline bool matchesReportedMesh(std::uint32_t actorGuid,const net::ClientObjectReference& mesh,std::uint32_t mappedGuid){
    const bool inlineMesh=mesh.guid==1&&mesh.outer&&mesh.outer->guid==actorGuid&&mesh.path=="CharacterMesh0";
    return inlineMesh||(mappedGuid>1&&mesh.guid==mappedGuid);
}
inline std::optional<std::vector<DecodedReportedHit>> readReportedHitsRpc(
        net::BitReader r,std::size_t bits,std::uint32_t expectedActor,std::uint32_t expectedMesh){
    return readReportedHitsRpc(r,bits,[&](std::uint32_t actor,const auto& mesh){
        return actor==expectedActor&&matchesReportedMesh(actor,mesh,expectedMesh);
    });
}
}

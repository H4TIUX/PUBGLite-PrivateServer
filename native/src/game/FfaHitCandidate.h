#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>
#include <cmath>
#include "net/ObjectReferenceWire.h"
#include "game/TrainingMovementWire.h"

namespace ogbg::game::ffa {
// Diagnostic only. A matching actor-owned mesh and serialized bone are
// evidence of a reported hit, not yet an authoritative damage decision.
struct ReportedImpact {
    float point[3]{},location[3]{},normal[3]{},origin[3]{},direction[3]{};
    float distance=0;
};
struct ReportedHitCandidate {
    std::uint32_t actorGuid=0;
    std::string bone;
    std::optional<ReportedImpact> impact;
};
struct BallisticsFireReport {int field=0;std::uint32_t attackId=0;};
struct CorrelatedHitCandidate {ReportedHitCandidate reported;std::uint32_t attackId=0;};

// Measured FRepLayout tail of one FServerNotifyHitArgs: the remaining
// OptimizedHitResult members, then the remaining root members. This only
// decodes the client's report; it is not a server collision verdict.
inline std::optional<ReportedImpact> readReportedImpactFields(net::BitReader& r,std::uint32_t expectedActor){
    net::ClientObjectReference actor,material;
    if(!net::readClientObjectReference(r,actor)||actor.guid!=expectedActor)return {};
    ReportedImpact hit;
    const auto normal=[&](float (&v)[3]){
        double length=0;
        for(float& x:v){x=(int(r.readIntWrapped(65536))-32768)/32767.f;if(std::abs(x)>1.f)return false;length+=double(x)*x;}
        return !r.isError()&&length>.95&&length<1.05;
    };
    if(!normal(hit.normal)||!movement::packedVector(r,20,1.f,hit.point)||
       !movement::packedVector(r,20,1.f,hit.location)||!net::readClientObjectReference(r,material))return {};
    r.readUInt32();r.readUInt32(); // PawnCallerCheck, RaycastCallerCheck
    const auto low=r.readUInt8(),high=r.readUInt8();
    const auto rotations=low|(high<<8);
    if(rotations>64||std::size_t(rotations)*32>r.bitsLeft())return {};
    for(unsigned i=0;i<rotations;++i)r.readUInt32();
    r.readUInt8();r.readUInt8(); // Segment
    if(!movement::packedVector(r,30,100.f,hit.origin)||!normal(hit.direction))return {};
    const float speedLoss=r.readFloat(),spread=r.readFloat(),time=r.readFloat();
    hit.distance=r.readFloat();
    if(r.isError()||!std::isfinite(speedLoss)||!std::isfinite(spread)||
       !std::isfinite(time)||!std::isfinite(hit.distance)||hit.distance<0.f||hit.distance>2000000.f)return {};
    return hit;
}
inline std::optional<ReportedImpact> readReportedImpactTail(net::BitReader r,std::uint32_t expectedActor){
    auto result=readReportedImpactFields(r,expectedActor);
    return result&&r.atEnd()?result:std::nullopt;
}

// Fields 8 and 9 are the two ServerHandleFiring variants in the original
// client's reflected TslBallisticsComp class. This is an observation only.
inline std::optional<BallisticsFireReport> readBallisticsFireRpc(net::BitReader payload,std::size_t payloadBits){
    if(payloadBits>payload.bitsLeft())return {};
    payload.setNumBits(payload.posBits()+payloadBits);
    const auto field=payload.readIntWrapped(18);const auto args=payload.readIntPacked();
    if(payload.isError()||(field!=8&&field!=9)||args!=33||args!=payload.bitsLeft()||!payload.readBit())return {};
    const auto id=payload.readUInt32();
    if(payload.isError()||!payload.atEnd())return {};
    return BallisticsFireReport{field,id};
}

inline std::vector<ReportedHitCandidate> findReportedHitCandidates(
        const net::BitReader& payload, std::size_t payloadBits, std::uint32_t expectedActor,
        std::uint32_t expectedMesh=0) {
    std::vector<ReportedHitCandidate> result;
    if(expectedActor<=1||payloadBits>payload.bitsLeft()||payloadBits>65536)return result;
    const auto end=payload.posBits()+payloadBits;
    for(std::size_t offset=0;offset+73<=payloadBits;++offset){
        auto r=payload;r.setNumBits(end);r.skipBits(offset);
        if(r.readBit()!=0)continue; // only the measured string FName representation
        const auto bone=r.readString();
        if(r.isError()||bone.empty()||bone.size()>32)continue;
        bool valid=true;for(char c:bone)if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_')){valid=false;break;}
        if(!valid||r.readUInt32()!=0||r.isError())continue;
        net::ClientObjectReference mesh;
        if(!net::readClientObjectReference(r,mesh))continue;
        const bool inlineMesh=mesh.guid==1&&mesh.outer&&mesh.outer->guid==expectedActor&&mesh.path=="CharacterMesh0";
        // After the authority exports the mesh for a damage event, subsequent
        // reports use that assigned NetGUID instead of an inline default ref.
        // Only accept the exact mesh assigned to this peer's current pawn.
        const bool mappedMesh=expectedMesh>1&&mesh.guid==expectedMesh;
        if(!inlineMesh&&!mappedMesh)continue;
        if(mappedMesh){auto tail=r;net::ClientObjectReference actor;if(!net::readClientObjectReference(tail,actor)||actor.guid!=expectedActor)continue;}
        result.push_back({expectedActor,bone,readReportedImpactTail(r,expectedActor)});
    }
    return result;
}

// The original 1.4.2.681 client's TslBallisticsComp exposes
// FlushServerNotifyHitList as network field 3 of 18. This validates the RPC
// envelope before searching the one reported hit. It is diagnostic only:
// the rest of FServerNotifyHitArgs, attack identity and collision are not yet
// decoded, so this must not be treated as an authoritative hit.
inline std::optional<ReportedHitCandidate> findSingleReportedHitRpc(
        net::BitReader payload, std::size_t payloadBits, std::uint32_t expectedActor,
        std::uint32_t expectedMesh=0) {
    if(payloadBits>payload.bitsLeft())return {};
    const auto end=payload.posBits()+payloadBits;
    payload.setNumBits(end);
    if(payload.readIntWrapped(18)!=3)return {};
    const auto argsBits=payload.readIntPacked();
    if(payload.isError()||argsBits!=payload.bitsLeft()||argsBits<17||!payload.readBit())return {};
    const auto low=payload.readUInt8();const auto high=payload.readUInt8();
    const auto count=low|(high<<8);
    if(payload.isError()||count!=1)return {};
    auto hits=findReportedHitCandidates(payload,payload.bitsLeft(),expectedActor,expectedMesh);
    if(hits.size()!=1)return {};
    return hits.front();
}

// Correlate a reported hit with an already observed fire RPC. Search rather
// than assuming a fixed bit offset; ambiguous matches are rejected. This is
// still diagnostic until the full hit structure and collision are validated.
inline std::optional<CorrelatedHitCandidate> correlateReportedHit(
        net::BitReader payload,std::size_t payloadBits,std::uint32_t actor,
        const std::vector<std::uint32_t>& observedAttackIds,std::uint32_t expectedMesh=0){
    const auto hit=findSingleReportedHitRpc(payload,payloadBits,actor,expectedMesh);
    if(!hit||payloadBits<32||payloadBits>payload.bitsLeft())return {};
    payload.setNumBits(payload.posBits()+payloadBits);
    const std::unordered_set<std::uint32_t> observed(observedAttackIds.begin(),observedAttackIds.end());
    if(observed.empty())return {};
    std::optional<std::uint32_t> matched;
    auto window=payload.readUInt32();
    for(std::size_t offset=0;offset+32<=payloadBits;++offset){
        if(window&&observed.count(window)){
            if(matched)return {};
            matched=window;
        }
        if(offset+32<payloadBits)window=(window>>1)|(payload.readBit()<<31);
    }
    if(!matched)return {};
    return CorrelatedHitCandidate{*hit,*matched};
}
}

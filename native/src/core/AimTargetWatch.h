#pragma once
#include "core/WeaponBehaviorConfig.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <vector>
namespace ogbg::watch {
class AimRayBudget {
    unsigned remaining_;
    std::chrono::steady_clock::time_point deadline_;
public:
    AimRayBudget(unsigned rays,std::chrono::steady_clock::time_point deadline):remaining_(rays),deadline_(deadline){}
    bool tryUse(std::chrono::steady_clock::time_point now){if(!remaining_||now>=deadline_)return false;--remaining_;return true;}
    unsigned remaining()const{return remaining_;}
};
struct AimTargetPose {
    unsigned id=0;
    std::array<float,3> position{},anchor{},reportedVelocity{};
    bool human=true;
};
struct AimCandidate {std::size_t index=0;float angleDegrees=0,distanceCm=0;unsigned id=0;};
struct AimSelection {std::vector<AimCandidate> targets;unsigned candidateCount=0;};
inline AimSelection selectAimTargets(unsigned sourceId,const std::array<float,3>& eye,std::uint32_t view,
                                     const std::vector<AimTargetPose>& poses,const AimTargetConfig& config){
    constexpr double pi=3.14159265358979323846;
    const double pitch=(view&65535u)*(2*pi/65536),yaw=(view>>16)*(2*pi/65536);
    const double direction[3]={std::cos(pitch)*std::cos(yaw),std::cos(pitch)*std::sin(yaw),std::sin(pitch)};
    AimSelection result;result.targets.reserve(config.maxTargets);
    for(std::size_t n=0;n<poses.size();++n){
        const auto& target=poses[n];if(!target.human||target.id==sourceId)continue;
        double delta[3];for(unsigned i=0;i<3;++i)delta[i]=target.anchor[i]-eye[i];
        const double distance=std::hypot(delta[0],delta[1],delta[2]);
        if(!std::isfinite(distance)||distance<1||distance>config.rangeCm)continue;
        const double dot=std::clamp((delta[0]*direction[0]+delta[1]*direction[1]+delta[2]*direction[2])/distance,-1.0,1.0);
        const float angle=static_cast<float>(std::acos(dot)*180/pi);
        if(angle>config.coneDegrees)continue;
        ++result.candidateCount;result.targets.push_back({n,angle,static_cast<float>(distance),target.id});
        std::sort(result.targets.begin(),result.targets.end(),[](const auto& a,const auto& b){
            return a.angleDegrees==b.angleDegrees?a.id<b.id:a.angleDegrees<b.angleDegrees;
        });
        if(result.targets.size()>config.maxTargets)result.targets.pop_back();
    }
    return result;
}
} // namespace ogbg::watch

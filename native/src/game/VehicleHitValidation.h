#pragma once
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <vector>
#include "game/TrainingStaticCollision.h"

namespace ogbg::game::erangel {

// World-hit claim guard, not a native dynamic-mesh reconstruction or a cheating
// verdict. Callers supply only server-accepted poses and a precise static
// weaponVisible predicate; never raw client movement or the AI visibility OBBs.
class VehicleHitValidation {
public:
    using Position = training::collision::Vec3;
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    using Milliseconds = std::chrono::milliseconds;
    using Key = std::uint64_t; // round/vehicle identity, not a reused client GUID
    using Visible = std::function<bool(Position,Position)>;
    struct Source {
        Position position{}, eye{}; // eye includes accepted stance/lean offset
        Time when{};               // pinned when the accepted fire was recorded
        bool riding = false;
    };
    // A generous body-point proximity guard only. It is NEVER an opaque box
    // intersected against the bullet segment, so actual windows stay open.
    struct Envelope { float radius = 650.f; };
    enum class Reason { Accepted, InvalidReport, StaleSource, SourceOutside,
        SourceBlocked, NoVehicleHistory, ImpactOutsideVehicle, StaticBlocked };
    struct Decision {
        Reason reason = Reason::InvalidReport;
        Position vehicle{};
        float sourceOffset = 0.f, vehicleOffset = 0.f, rayDistance = 0.f;
        float rewindMs = 0.f, sourceAgeMs = 0.f;
        explicit operator bool() const { return reason == Reason::Accepted; }
    };
    static constexpr std::size_t kMaximumSamples = 96, kMaximumVehicles = 1024;
    static constexpr auto kRetention = Milliseconds(1500);
    static constexpr auto kSampleInterval = Milliseconds(50);
    static constexpr auto kMaximumRewind = Milliseconds(1000);
    static constexpr auto kMaximumInterpolationGap = Milliseconds(250);
    static const char* label(Reason r) {
        switch(r) {
        case Reason::Accepted:return "accepted_vehicle_pose_and_static_geometry";
        case Reason::InvalidReport:return "invalid_vehicle_hit_report_or_predicate";
        case Reason::StaleSource:return "stale_or_future_accepted_fire_pose";
        case Reason::SourceOutside:return "vehicle_hit_origin_outside_accepted_fire_pose";
        case Reason::SourceBlocked:return "vehicle_hit_muzzle_blocked_from_accepted_eye";
        case Reason::NoVehicleHistory:return "vehicle_hit_missing_recent_accepted_vehicle_pose";
        case Reason::ImpactOutsideVehicle:return "vehicle_hit_point_outside_recent_vehicle_envelope";
        case Reason::StaticBlocked:return "vehicle_hit_reported_ray_static_geometry_blocked";
        }
        return "invalid_vehicle_hit_report";
    }
    void clear() { vehicles_.clear(); }
    void erase(Key key) { vehicles_.erase(key); }
    std::size_t vehicleCount() const { return vehicles_.size(); }
    std::size_t sampleCount(Key key) const {
        auto it=vehicles_.find(key);return it==vehicles_.end()?0:it->second.samples.size();
    }
    // At most one moving stored sample per50ms, at most96 samples, at most1.5s.
    // latest is always refreshed. An unchanged pose becomes a bounded constant
    // interval: parked cars stay hittable without storing stationary duplicates.
    void remember(Key key, Time now, Position pose) {
        if(!key||!finite(pose)){erase(key);return;}
        if(!vehicles_.count(key)&&vehicles_.size()>=kMaximumVehicles)return;
        auto& h=vehicles_[key];
        if(h.known&&(now<h.latest.when||!continuous(h.latest,{now,pose})))h=History{};
        h.known=true;h.latest={now,pose};
        while(!h.samples.empty()&&now-h.samples.front().until>kRetention)h.samples.pop_front();
        if(!h.samples.empty()&&distance(h.samples.back().pose,pose)<=.01f) {
            auto& last=h.samples.back();last.until=now;
            last.from=(std::max)(last.from,now-kRetention);
        } else if(h.samples.empty()||now-h.samples.back().until>=kSampleInterval) {
            h.samples.push_back({now,now,pose});
        }
        while(h.samples.size()>kMaximumSamples)h.samples.pop_front();
    }
    Decision validate(Key vehicle, const Source& source, Envelope envelope,
                      Position origin, Position point, Time received,
                      Milliseconds rewind, Time now, const Visible& visible,
                      float maximumRange=25000.f) const {
        Decision out;
        if(!vehicle||!finite(source.position)||!finite(source.eye)||!finite(origin)||!finite(point)||
           !visible||!std::isfinite(envelope.radius)||envelope.radius<=0.f||envelope.radius>1000.f||
           !std::isfinite(maximumRange)||maximumRange<=0.f||maximumRange>120000.f||
           received>now||now-received>Milliseconds(1000)||rewind.count()<0||rewind>kMaximumRewind||
           distance(source.eye,source.position)>120.f)return out;
        if(source.when>received||received-source.when>kRetention){out.reason=Reason::StaleSource;return out;}
        out.sourceAgeMs=std::chrono::duration<float,std::milli>(received-source.when).count();
        out.sourceOffset=distance(origin,source.position);
        out.rayDistance=distance(origin,point);
        if(out.sourceOffset>(source.riding?220.f:160.f)){out.reason=Reason::SourceOutside;return out;}
        if(!visible(source.eye,origin)){out.reason=Reason::SourceBlocked;return out;}
        const auto found=vehicles_.find(vehicle);
        if(found==vehicles_.end()){out.reason=Reason::NoVehicleHistory;return out;}
        const auto candidates=poses(found->second,point,received,rewind,now);
        if(candidates.empty()){out.reason=Reason::NoVehicleHistory;return out;}
        bool matchedVehicle=false;float best=10000000.f;
        for(const auto& pose:candidates) {
            const float offset=distance(point,pose.pose);
            if(offset>envelope.radius||distance(source.position,pose.pose)>maximumRange||
               out.rayDistance>maximumRange+envelope.radius+220.f)continue;
            matchedVehicle=true;
            if(offset<best){best=offset;out.vehicle=pose.pose;out.vehicleOffset=offset;
                out.rewindMs=std::chrono::duration<float,std::milli>(received-pose.when).count();}
        }
        if(!matchedVehicle){out.reason=Reason::ImpactOutsideVehicle;return out;}
        // The EXACT reported native ray is the blocking decision. Do not use a
        // replacement ray to the vehicle centre or make its envelope opaque.
        if(!visible(origin,point)){out.reason=Reason::StaticBlocked;return out;}
        out.reason=Reason::Accepted;return out;
    }
private:
    struct Point { Time when;Position pose; };
    struct Interval { Time from,until;Position pose; };
    struct History { bool known=false;Point latest{};std::deque<Interval> samples; };
    std::map<Key,History> vehicles_;
    static bool finite(Position p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z)&&
        std::abs(p.x)<=2000000.f&&std::abs(p.y)<=2000000.f&&std::abs(p.z)<=2000000.f;}
    static float distance(Position a,Position b){return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z);}
    static bool continuous(Point a,Point b) {
        const float dt=std::chrono::duration<float>(b.when-a.when).count();
        return dt>=0.f&&distance(a.pose,b.pose)<=10000.f*dt+200.f;
    }
    static Position interpolate(Position a,Position b,float t){return{a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t};}
    static std::vector<Point> poses(const History& h,Position point,Time received,Milliseconds rewind,Time now) {
        std::vector<Point> out;const auto since=received-rewind;
        if(!h.known||h.latest.when>now||now-h.latest.when>kRetention)return out;
        std::vector<Point> nodes;
        for(const auto& sample:h.samples) {
            if(now-sample.until>kRetention)continue;
            if(sample.until>=since&&sample.from<=received){
                const auto when=(std::min)(sample.until,received);
                if(when>=since)out.push_back({when,sample.pose});
            }
            nodes.push_back({sample.from,sample.pose});
            if(sample.until>sample.from)nodes.push_back({sample.until,sample.pose});
        }
        if(nodes.empty()||h.latest.when>nodes.back().when)nodes.push_back(h.latest);
        if(h.latest.when>=since&&h.latest.when<=received)out.push_back(h.latest);
        for(std::size_t i=1;i<nodes.size();++i) {
            const auto a=nodes[i-1],b=nodes[i];const auto gap=b.when-a.when;
            if(gap<=Clock::duration::zero()||gap>kMaximumInterpolationGap||!continuous(a,b))continue;
            const auto low=(std::max)(a.when,since),high=(std::min)(b.when,received);
            if(low>high)continue;
            const float dt=std::chrono::duration<float>(gap).count();
            const auto at=[&](Time t){return interpolate(a.pose,b.pose,std::chrono::duration<float>(t-a.when).count()/dt);};
            const auto p=at(low),q=at(high);
            const float dx=q.x-p.x,dy=q.y-p.y,dz=q.z-p.z,l=dx*dx+dy*dy+dz*dz;
            const float fraction=l>0.f?std::clamp(((point.x-p.x)*dx+(point.y-p.y)*dy+(point.z-p.z)*dz)/l,0.f,1.f):0.f;
            const auto when=low+std::chrono::duration_cast<Clock::duration>((high-low)*fraction);
            out.push_back({when,at(when)});
        }
        return out;
    }
};
} // namespace ogbg::game::erangel

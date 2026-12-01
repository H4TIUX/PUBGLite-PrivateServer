#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include "game/ErangelVehicleState.h"

namespace ogbg::game::erangel {

using VehicleContactPoint = BattleRoyaleRound::Position;
struct VehicleBodyBounds { VehicleContactPoint low, high; };

// Conservative server proxies from the original cooked LOD0 vertex bounds.
// These are mesh bounds, not a claim of native PhysX convex-hull parity.
inline constexpr VehicleBodyBounds vehicleBodyBounds(VehicleType type) {
    switch (type) {
    case VehicleType::Uaz: return {{-235,-112,0},{237,112,227}};
    case VehicleType::Dacia: return {{-225,-91,0},{226,91,151}};
    case VehicleType::Buggy: return {{-207,-111,-2},{199,111,145}};
    case VehicleType::Motorbike: return {{-117,-42,-3},{97,42,136}};
    case VehicleType::Boat: return {{-486,-124,-91},{487,125,149}};
    }
    return {};
}

namespace vehicle_contact {
using Point = VehicleContactPoint;
inline Point add(Point a,Point b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
inline Point sub(Point a,Point b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
inline Point scale(Point a,float s) { return {a.x*s,a.y*s,a.z*s}; }
inline float dot(Point a,Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
inline float length(Point a) { return std::sqrt(dot(a,a)); }
inline float rootReach(VehicleType type) {
    const auto b=vehicleBodyBounds(type);
    return length({(std::max)(std::abs(b.low.x),std::abs(b.high.x)),
        (std::max)(std::abs(b.low.y),std::abs(b.high.y)),
        (std::max)(std::abs(b.low.z),std::abs(b.high.z))});
}
inline Point cross(Point a,Point b) {
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
struct Box { Point center; std::array<Point,3> axes; std::array<float,3> half; };
inline Box box(VehicleType type,const MapSpot& pose) {
    const auto b=vehicleBodyBounds(type);
    auto orientation=pose;orientation.location={};
    return {parkedWheelCenter(pose,scale(add(b.low,b.high),.5f)),
        {parkedWheelCenter(orientation,{1,0,0}),
         parkedWheelCenter(orientation,{0,1,0}),
         parkedWheelCenter(orientation,{0,0,1})},
        {(b.high.x-b.low.x)*.5f,(b.high.y-b.low.y)*.5f,(b.high.z-b.low.z)*.5f}};
}
inline float radius(const Box& b,Point axis) {
    return b.half[0]*std::abs(dot(axis,b.axes[0]))+
        b.half[1]*std::abs(dot(axis,b.axes[1]))+b.half[2]*std::abs(dot(axis,b.axes[2]));
}
inline bool overlaps(const Box& a,const Box& b) {
    const auto delta=sub(a.center,b.center);
    const auto separated=[&](Point axis) {
        const float n=length(axis);
        return n>1.e-5f && std::abs(dot(delta,axis))>=radius(a,axis)+radius(b,axis)-.01f*n;
    };
    for(const auto axis:a.axes) if(separated(axis)) return false;
    for(const auto axis:b.axes) if(separated(axis)) return false;
    for(const auto x:a.axes) for(const auto y:b.axes) if(separated(cross(x,y))) return false;
    return true;
}
inline MapSpot interpolate(const MapSpot& a,const MapSpot& b,float t) {
    auto pose=a;
    pose.location=add(a.location,scale(sub(b.location,a.location),t));
    pose.pitch=a.pitch+std::remainder(b.pitch-a.pitch,360.f)*t;
    pose.yaw=a.yaw+std::remainder(b.yaw-a.yaw,360.f)*t;
    pose.roll=a.roll+std::remainder(b.roll-a.roll,360.f)*t;
    return pose;
}
}

// Horizontal minimum translation only after all fifteen 3-D SAT axes overlap.
// Cars on different floors, beside each other, or under bridges stay separate.
inline std::optional<VehicleContactPoint> vehicleBodySeparation(
        VehicleType aType,const MapSpot& aPose,VehicleType bType,const MapSpot& bPose) {
    using namespace vehicle_contact;
    const float reach=rootReach(aType)+rootReach(bType);
    const auto rootDelta=sub(aPose.location,bPose.location);
    if(dot(rootDelta,rootDelta)>reach*reach) return {};
    const auto a=box(aType,aPose),b=box(bType,bPose);
    if(!overlaps(a,b)) return {};
    const auto delta=sub(a.center,b.center);
    float best=(std::numeric_limits<float>::max)();Point push{};
    const std::array<Point,6> axes{{{1,0,0},{0,1,0},
        {a.axes[0].x,a.axes[0].y,0},{a.axes[1].x,a.axes[1].y,0},
        {b.axes[0].x,b.axes[0].y,0},{b.axes[1].x,b.axes[1].y,0}}};
    for(auto axis:axes) {
        const float n=length(axis);if(n<.01f) continue;axis=scale(axis,1.f/n);
        const float distance=dot(delta,axis);
        const float depth=radius(a,axis)+radius(b,axis)-std::abs(distance);
        if(depth<best) {best=depth;push=scale(axis,(distance>=0.f?1.f:-1.f)*(depth+2.f));}
    }
    return push;
}

// Capsule-center sweep expanded by its true radius/height. A bot already inside
// a newly arriving car may escape outward; it cannot cross through to its far side.
inline bool vehicleBodyPathClear(VehicleType type,const MapSpot& pose,
        VehicleContactPoint from,VehicleContactPoint to,float radius=34.f,float halfHeight=88.f) {
    using namespace vehicle_contact;
    const auto route=sub(to,from),offset=sub(pose.location,from);
    const float square=dot(route,route);
    const float t=square>1.f?std::clamp(dot(offset,route)/square,0.f,1.f):0.f;
    const float reach=rootReach(type)+(std::max)(radius,halfHeight);
    const auto routeOffset=sub(offset,scale(route,t));
    if(dot(routeOffset,routeOffset)>reach*reach) return true;
    const auto b=box(type,pose);
    const auto start=sub(from,b.center),delta=sub(to,from);
    float enter=0.f,leave=1.f,nearest=(std::numeric_limits<float>::max)();
    bool inside=true;float escape=0.f;
    for(unsigned i=0;i<3;++i) {
        const auto axis=b.axes[i];
        const float extent=b.half[i]+radius*std::hypot(axis.x,axis.y)+halfHeight*std::abs(axis.z);
        const float origin=dot(start,axis),travel=dot(delta,axis);
        const float depth=extent-std::abs(origin);
        if(depth<-.01f) inside=false;
        if(depth<nearest) {nearest=depth;escape=std::abs(origin)<.01f?std::abs(travel):origin>=0.f?travel:-travel;}
        if(std::abs(travel)<.0001f) {if(std::abs(origin)>extent) return true;}
        else {
            float low=(-extent-origin)/travel,high=(extent-origin)/travel;
            if(low>high) std::swap(low,high);
            enter=(std::max)(enter,low);leave=(std::min)(leave,high);
            if(enter>leave) return true;
        }
    }
    if(inside) return escape>.01f;
    return enter>1.f || leave<0.f;
}

struct VehicleBodyContact { float fraction; VehicleContactPoint outward; bool initialOverlap; };

// Exact distance between the upright capsule axis and the oriented box.
// Squared distance is quadratic between the six box-plane crossings.
inline float vehicleCapsuleDistance(VehicleType type,const MapSpot& pose,
        VehicleContactPoint center,float halfHeight=88.f,float radius=40.f) {
    using namespace vehicle_contact;
    const auto b=box(type,pose);
    const float axisLength=(std::max)(0.f,halfHeight-radius);
    const auto start=sub(sub(center,{0,0,axisLength}),b.center);
    const Point direction{0,0,axisLength*2.f};
    std::array<float,3> origin{},travel{};
    std::array<float,8> cuts{};unsigned count=2;cuts[1]=1.f;
    for(unsigned i=0;i<3;++i) {
        origin[i]=dot(start,b.axes[i]);travel[i]=dot(direction,b.axes[i]);
        if(std::abs(travel[i])>.0001f) for(const float face:{-b.half[i],b.half[i]}) {
            const float t=(face-origin[i])/travel[i];
            if(t>0.f && t<1.f) cuts[count++]=t;
        }
    }
    std::sort(cuts.begin(),cuts.begin()+count);
    const auto squareAt=[&](float t) {
        float sum=0.f;
        for(unsigned i=0;i<3;++i) {
            const float outside=(std::max)(0.f,std::abs(origin[i]+travel[i]*t)-b.half[i]);
            sum+=outside*outside;
        }
        return sum;
    };
    float best=(std::min)(squareAt(0.f),squareAt(1.f));
    for(unsigned k=1;k<count;++k) {
        const float low=cuts[k-1],high=cuts[k],mid=(low+high)*.5f;
        float numerator=0.f,denominator=0.f;
        for(unsigned i=0;i<3;++i) {
            const float at=origin[i]+travel[i]*mid;
            if(std::abs(at)<=b.half[i]) continue;
            const float offset=origin[i]-(at>0.f?b.half[i]:-b.half[i]);
            numerator+=offset*travel[i];denominator+=travel[i]*travel[i];
        }
        const float t=denominator>0.f?std::clamp(-numerator/denominator,low,high):low;
        best=(std::min)({best,squareAt(low),squareAt(high),squareAt(t)});
    }
    return std::sqrt(best);
}

inline std::optional<float> firstVehicleCapsuleContact(VehicleType type,const MapSpot& from,
        const MapSpot& to,VehicleContactPoint target,float radius=40.f,float halfHeight=88.f) {
    using namespace vehicle_contact;
    const float broadRadius=rootReach(type)+halfHeight+2.f;
    const auto route=sub(to.location,from.location),offset=sub(target,from.location);
    const float routeSquare=dot(route,route);
    const float nearest=routeSquare>1.f?std::clamp(dot(offset,route)/routeSquare,0.f,1.f):0.f;
    if(length(sub(offset,scale(route,nearest)))>broadRadius) return {};
    const auto touches=[&](float t) {
        return vehicleCapsuleDistance(type,interpolate(from,to,t),target,halfHeight,radius)<=radius;
    };
    if(touches(0.f)) return 0.f;
    const float angle=(std::max)({std::abs(std::remainder(to.pitch-from.pitch,360.f)),
        std::abs(std::remainder(to.yaw-from.yaw,360.f)),std::abs(std::remainder(to.roll-from.roll,360.f))});
    const int steps=std::clamp(static_cast<int>(std::ceil(length(sub(to.location,from.location))/
        (std::max)(5.f,radius*.4f)+angle/3.f)),1,512);
    float previous=0.f;
    for(int i=1;i<=steps;++i) {
        const float at=float(i)/steps;
        if(!touches(at)) {previous=at;continue;}
        float low=previous,high=at;
        for(int k=0;k<12;++k) {
            const float mid=(low+high)*.5f;
            if(touches(mid)) high=mid;else low=mid;
        }
        return high;
    }
    return {};
}

inline const VehiclePawnContact* recentVehiclePawnContact(const VehicleTravel& travel,unsigned id,
        std::chrono::steady_clock::time_point now) {
    if (!id || !travel.hasPoses || travel.recordedAt == std::chrono::steady_clock::time_point{} ||
        now < travel.recordedAt || now - travel.recordedAt > std::chrono::milliseconds(500)) return nullptr;
    const auto found = std::find_if(travel.pawnContacts.begin(), travel.pawnContacts.end(),
        [id](const auto& contact) { return contact.id == id; });
    return found == travel.pawnContacts.end() ? nullptr : &*found;
}

inline float vehicleBodyImpactDamage(VehicleType type,const VehicleTravel& travel,
        VehicleContactPoint target,float radius=40.f,float halfHeight=88.f,unsigned id=0,
        std::chrono::steady_clock::time_point now=std::chrono::steady_clock::now()) {
    if(!travel.hasPoses) return vehicleImpactDamage(type,travel,target);
    if(travel.speed<650.f || !std::isfinite(travel.speed)) return 0.f;
    // This contact was already matched against an authoritative capsule at TOI.
    // Re-matching the clipped path/current pawn would discard short valid hits.
    if(recentVehiclePawnContact(travel,id,now))
        return std::clamp((travel.speed-600.f)*.093f,8.f,100.f);
    // The move is clipped one centimetre outside the blocking surface. Keep the
    // contact envelope two centimetres wider, without extending past a blocker.
    if(!firstVehicleCapsuleContact(type,travel.fromPose,travel.toPose,target,radius+2.f,halfHeight)) return 0.f;
    return std::clamp((travel.speed-600.f)*.093f,8.f,100.f);
}

inline std::optional<VehicleBodyContact> firstVehicleBodyContact(VehicleType moving,
        const MapSpot& from,const MapSpot& to,VehicleType other,const MapSpot& otherPose) {
    using namespace vehicle_contact;
    const auto segment=sub(to.location,from.location),offset=sub(otherPose.location,from.location);
    const float square=dot(segment,segment);
    const float t=square>1.f?std::clamp(dot(offset,segment)/square,0.f,1.f):0.f;
    const float broadRadius=rootReach(moving)+rootReach(other);
    if(length(sub(offset,scale(segment,t)))>broadRadius) return {};
    if(const auto initial=vehicleBodySeparation(moving,from,other,otherPose))
        return VehicleBodyContact{0.f,*initial,true};
    const float angle=(std::max)({std::abs(std::remainder(to.pitch-from.pitch,360.f)),
        std::abs(std::remainder(to.yaw-from.yaw,360.f)),std::abs(std::remainder(to.roll-from.roll,360.f))});
    const int steps=std::clamp(static_cast<int>(std::ceil(length(sub(to.location,from.location))/18.f+angle/4.f)),1,256);
    float previous=0.f;
    for(int i=1;i<=steps;++i) {
        const float at=float(i)/steps;
        auto hit=vehicleBodySeparation(moving,interpolate(from,to,at),other,otherPose);
        if(!hit) {previous=at;continue;}
        float low=previous,high=at;
        for(int n=0;n<12;++n) {
            const float mid=(low+high)*.5f;
            if(vehicleBodySeparation(moving,interpolate(from,to,mid),other,otherPose)) high=mid;
            else low=mid;
        }
        hit=vehicleBodySeparation(moving,interpolate(from,to,high),other,otherPose);
        return VehicleBodyContact{low,hit.value_or(Point{}),false};
    }
    return {};
}

struct VehiclePawnBody { VehicleContactPoint center; float radius=40.f,halfHeight=88.f; unsigned id=0; };

template<class Vehicles,class Recovery>
inline VehicleMotionResult constrainVehicleMotion(const VehicleState& vehicle,const MapSpot& proposed,
        VehicleContactPoint velocity,const Vehicles& vehicles,const std::vector<VehiclePawnBody>& pawns,
        Recovery recover) {
    using namespace vehicle_contact;
    VehicleMotionResult result{proposed,velocity};
    if(isWatercraft(vehicle.type)) return result;
    float earliest=1.f;Point normal{};bool found=false;
    for(const auto& entry:vehicles) {
        const auto& other=entry.second;
        if(&other==&vehicle || isWatercraft(other.type) || other.damage.body<=0.f) continue;
        const auto contact=firstVehicleBodyContact(vehicle.type,vehicle.spot,proposed,other.type,other.spot);
        if(!contact) continue;
        if(contact->initialOverlap) {
            const auto remaining=vehicleBodySeparation(vehicle.type,proposed,other.type,other.spot);
            if(!remaining || length(*remaining)+.1f<length(contact->outward)) {
                result.initialOverlap=true;continue;
            }
            auto out=vehicle.spot;out.location=add(out.location,contact->outward);
            if(const auto grounded=recover(vehicle.type,out,vehicle.spot)) {
                result.spot=*grounded;result.velocity={};result.corrected=true;result.initialOverlap=true;
                return result;
            }
        }
        if(contact->fraction<=earliest) {
            earliest=contact->fraction;normal=contact->outward;found=true;
        }
    }
    if(found) {
        const float travel=length(sub(proposed.location,vehicle.spot.location));
        const float safe=(std::max)(0.f,earliest-1.f/(std::max)(travel,1.f));
        result.spot=interpolate(vehicle.spot,proposed,safe);
        normal.z=0;const float n=length(normal);
        if(n>.001f) {
            normal=scale(normal,1.f/n);
            const float inward=dot(result.velocity,normal);
            if(inward<0.f) result.velocity=sub(result.velocity,scale(normal,inward));
        } else result.velocity={};
        result.corrected=true;
    }
    // A pedestrian is a swept impact target, not an immovable rigid chassis.
    // First resolve solid vehicles; then detect pawn contact only on that accepted
    // path. Keep its TOI/capsule for damage without zeroing the driver's velocity.
    for(const auto& pawn:pawns) {
        if(!pawn.id) continue;
        const auto contact=firstVehicleCapsuleContact(vehicle.type,vehicle.spot,result.spot,
            pawn.center,pawn.radius,pawn.halfHeight);
        if(!contact) continue;
        const auto at=interpolate(vehicle.spot,result.spot,*contact);
        const float speed=length(velocity);
        const auto direction=speed>.01f?scale(velocity,1.f/speed):Point{};
        result.pawnContacts.push_back({pawn.id,pawn.center,pawn.radius,pawn.halfHeight,at,direction});
    }
    return result;
}

} // namespace ogbg::game::erangel

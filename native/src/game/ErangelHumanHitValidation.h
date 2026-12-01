#pragma once
#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>
#include "game/BattleRoyaleRound.h"

namespace ogbg::game::erangel {
// Bounded server snapshots, never a client-supplied rewind timestamp. These are
// accepted pawn transforms and poses, not a reconstruction of the native mesh.
class HumanHitValidation {
public:
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    using Position = BattleRoyaleRound::Position;
    struct Pose {
        Position position{};
        float radius = 40.f, halfHeight = 88.f, yaw = 0.f;
        int peek = 0;
        bool prone = false, riding = false;
    };
    enum class Reason { Accepted, InvalidReport, SourceOutsideHistory,
        SourceBlocked, TargetOutsideHistory, TargetBlocked };
    struct Decision {
        Reason reason = Reason::InvalidReport;
        Position source{}, target{}, anchor{};
        float rewindMs = 0.f, offset = 0.f, distance = 0.f;
        explicit operator bool() const { return reason == Reason::Accepted; }
    };
    static constexpr std::size_t kMaximumSamples = 96, kMaximumTargets = 100;
    static const char* label(Reason reason) {
        switch (reason) {
        case Reason::Accepted: return "accepted_server_pose_and_geometry";
        case Reason::InvalidReport: return "invalid_or_stale_report";
        case Reason::SourceOutsideHistory: return "origin_outside_recent_server_positions";
        case Reason::SourceBlocked: return "origin_blocked_from_server_pose";
        case Reason::TargetOutsideHistory: return "impact_outside_recent_server_pose";
        case Reason::TargetBlocked: return "server_geometry_blocked";
        }
        return "invalid_report";
    }
    void clear() { samples_.clear(); }
    void erase(unsigned id) { samples_.erase(id); }
    std::size_t sampleCount(unsigned id) const {
        const auto found = samples_.find(id);
        return found == samples_.end() ? 0 : found->second.size();
    }
    void remember(unsigned id, Time now, Pose pose) {
        if (!valid(pose)) { erase(id); return; }
        if (!samples_.count(id) && samples_.size() >= kMaximumTargets) return;
        auto& list = samples_[id];
        if (!list.empty() && (now < list.back().when ||
            !continuous(list.back(), {now,pose}))) list.clear();
        while (!list.empty() && now-list.front().when > std::chrono::milliseconds(1500)) list.pop_front();
        if (!list.empty() && now-list.back().when < std::chrono::milliseconds(20)) return;
        list.push_back({now,pose});
        while (list.size() > kMaximumSamples) list.pop_front();
    }
    // Visible must use the map's actual collision mesh (windows/doorways remain
    // openings). The bridge to the unpadded pose prevents the tolerance from
    // moving a covered player's hit point through a wall.
    template<class Visible>
    Decision validate(unsigned sourceId, Pose sourceNow, unsigned targetId, Pose targetNow,
                      Position origin, Position point, const std::string& bone, Time received,
                      std::chrono::milliseconds allowed, Time now, Visible&& visible) const {
        Decision result;
        if (sourceId == targetId || !finite(origin) || !finite(point) ||
            !valid(sourceNow) || !valid(targetNow) || received > now ||
            now-received > std::chrono::seconds(1) || allowed.count() < 0 || allowed.count() > 1000)
            return result;
        const auto sources = candidates(sourceId,sourceNow,origin,received,allowed,now);
        bool sourceNear = false;
        std::optional<Pose> source;
        float bestOrigin = 1000000.f;
        for (const auto& candidate : sources) {
            const auto& pose = candidate.pose;
            const float offset = distance(origin,pose.position);
            // Native muzzle is displaced by the weapon and the active lean.
            if (offset > (pose.riding ? 220.f : 160.f) || offset >= bestOrigin) continue;
            sourceNear = true;
            auto eyes = pose.position;
            eyes.z += (std::max)(0.f,pose.halfHeight-30.f);
            shiftLean(eyes,pose);
            if (!visible(eyes,origin)) continue;
            source = pose; bestOrigin = offset;
        }
        if (!source) {
            result.reason = sourceNear ? Reason::SourceBlocked : Reason::SourceOutsideHistory;
            return result;
        }
        result.source = source->position;
        const auto targets = candidates(targetId,targetNow,point,received,allowed,now);
        bool targetNear = false;
        for (const auto& candidate : targets) {
            const auto& pose = candidate.pose;
            const auto projected = project(point,pose,bone);
            // 15 cm accommodates quantization and the fact that the server has
            // a pose volume rather than the complete animated bone skeleton.
            if (distance(point,projected) > 15.f) continue;
            targetNear = true;
            // Check the actual reported muzzle, the impact and its server-pose
            // anchor. A clear ray to an unrelated point can no longer do damage.
            if (!visible(origin,point) || !visible(origin,projected) ||
                !visible(point,projected)) continue;
            result.reason = Reason::Accepted;
            result.target = pose.position; result.anchor = projected;
            result.rewindMs = std::chrono::duration<float,std::milli>(received-candidate.when).count();
            result.offset = distance(point,pose.position);
            result.distance = distance(result.source,result.target);
            return result;
        }
        result.reason = targetNear ? Reason::TargetBlocked : Reason::TargetOutsideHistory;
        return result;
    }
private:
    struct Sample { Time when; Pose pose; };
    std::map<unsigned,std::deque<Sample>> samples_;
    static bool finite(Position p) { return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z); }
    static bool valid(const Pose& p) {
        return finite(p.position) && std::isfinite(p.radius) && std::isfinite(p.halfHeight) &&
            std::isfinite(p.yaw) && p.radius >= 20.f && p.radius <= 60.f &&
            p.halfHeight >= 20.f && p.halfHeight <= 100.f && p.peek >= -1 && p.peek <= 1;
    }
    static float distance(Position a, Position b) { return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z); }
    static bool continuous(const Sample& a, const Sample& b) {
        const float dt = std::chrono::duration<float>(b.when-a.when).count();
        if (dt < 0.f || a.pose.riding != b.pose.riding) return false;
        const float speed = a.pose.riding ? 7000.f : 1500.f;
        return distance(a.pose.position,b.pose.position) <= speed*dt+60.f;
    }
    static void shiftLean(Position& point, const Pose& pose) {
        if (!pose.peek || pose.prone || pose.riding) return;
        point.x -= std::sin(pose.yaw)*float(pose.peek)*35.f;
        point.y += std::cos(pose.yaw)*float(pose.peek)*35.f;
    }
    static Position project(Position point, const Pose& pose, const std::string& bone) {
        const bool head = bone == "Head" || bone == "head" || bone == "neck_01";
        const bool arm = bone.find("hand") != std::string::npos ||
            bone.find("arm") != std::string::npos || bone.find("clavicle") != std::string::npos;
        auto centre = pose.position;
        if (point.z >= centre.z-10.f) shiftLean(centre,pose);
        const float dx=point.x-centre.x,dy=point.y-centre.y;
        const float c=std::cos(pose.yaw),s=std::sin(pose.yaw);
        float forward=dx*c+dy*s, side=-dx*s+dy*c;
        const float width = head ? 32.f : arm ? 80.f : pose.radius+10.f;
        const float length = pose.prone ? (head ? 125.f : 130.f) : width;
        const float ellipse=std::hypot(forward/length,side/width);
        if (ellipse>1.f) { forward/=ellipse;side/=ellipse; }
        // Preserve impact height for real window shots; never replace it with
        // a ray to the covered torso centre. Bound it to the native capsule.
        return {centre.x+forward*c-side*s,centre.y+forward*s+side*c,
            std::clamp(point.z,centre.z-pose.halfHeight-5.f,centre.z+pose.halfHeight+5.f)};
    }
    std::vector<Sample> candidates(unsigned id, Pose current, Position point, Time received,
                                   std::chrono::milliseconds allowed, Time now) const {
        std::vector<Sample> result;
        // Current state is only a zero-rewind candidate when it was not obtained
        // after the report. Reports are normally consumed within the same tick.
        if (now-received <= std::chrono::milliseconds(50)) result.push_back({received,current});
        const auto found=samples_.find(id);
        if (found==samples_.end()) return result;
        const auto since=received-allowed;
        const auto& list=found->second;
        for (std::size_t n=list.size(); n>0; --n) {
            const auto& b=list[n-1];
            if (b.when>=since && b.when<=received) result.push_back(b);
            if (n<2) continue;
            const auto& a=list[n-2];
            const float dt=std::chrono::duration<float>(b.when-a.when).count();
            if (dt<=0.f || dt>.25f || !continuous(a,b) || b.when<since || a.when>received ||
                a.pose.prone!=b.pose.prone || a.pose.peek!=b.pose.peek ||
                a.pose.halfHeight!=b.pose.halfHeight) continue;
            const auto low=(std::max)(a.when,since),high=(std::min)(b.when,received);
            const auto at=[&](Time when) {
                const float t=std::chrono::duration<float>(when-a.when).count()/dt;
                auto pose=a.pose;
                pose.position={a.pose.position.x+(b.pose.position.x-a.pose.position.x)*t,
                    a.pose.position.y+(b.pose.position.y-a.pose.position.y)*t,
                    a.pose.position.z+(b.pose.position.z-a.pose.position.z)*t};
                return pose;
            };
            const auto from=at(low).position,to=at(high).position;
            const float dx=to.x-from.x,dy=to.y-from.y,dz=to.z-from.z;
            const float length=dx*dx+dy*dy+dz*dz;
            const float t=length>0.f?std::clamp(((point.x-from.x)*dx+(point.y-from.y)*dy+
                (point.z-from.z)*dz)/length,0.f,1.f):0.f;
            const auto when=low+std::chrono::duration_cast<Clock::duration>((high-low)*t);
            result.push_back({when,at(when)});
        }
        return result;
    }
};
}

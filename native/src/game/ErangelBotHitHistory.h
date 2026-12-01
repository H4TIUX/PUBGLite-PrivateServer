#pragma once
#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <map>
#include <optional>
#include "game/BattleRoyaleRound.h"

namespace ogbg::game::erangel {
// Bot motion sent every 150 ms reaches the shooter before its hit report returns.
// Validate only bounded, recent SERVER positions; the client supplies no rewind time.
class BotHitHistory {
public:
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    using Position = BattleRoyaleRound::Position;
    struct Match { Position position; float rewindMs = 0.f; };
    static constexpr float kImpactTolerance = 230.f;
    static constexpr std::size_t kMaximumSamples = 96, kMaximumTargets = 100;

    static std::chrono::milliseconds window(std::optional<float> rttMs) {
        // Full RTT covers server -> rendered bot -> returned hit. Include the
        // 150 ms motion period and 100 ms smoothing; never permit unlimited rewind.
        const float rtt = rttMs && std::isfinite(*rttMs) && *rttMs >= 0.f ? *rttMs : 200.f;
        return std::chrono::milliseconds(static_cast<int>(std::clamp(rtt + 250.f, 250.f, 1000.f)));
    }
    void clear() { samples_.clear(); }
    void erase(unsigned id) { samples_.erase(id); }
    std::size_t sampleCount(unsigned id) const {
        const auto found = samples_.find(id);
        return found == samples_.end() ? 0 : found->second.size();
    }
    void remember(unsigned id, Time now, Position p) {
        if (!finite(p)) { erase(id); return; }
        auto found = samples_.find(id);
        if (found == samples_.end() && samples_.size() >= kMaximumTargets) return;
        auto& list = samples_[id];
        if (!list.empty() && now < list.back().when) list.clear();
        while (!list.empty() && now-list.front().when > std::chrono::milliseconds(1500)) list.pop_front();
        if (!list.empty() && now-list.back().when < std::chrono::milliseconds(20)) return;
        list.push_back({now,p});
        while (list.size() > kMaximumSamples) list.pop_front();
    }
    std::optional<Match> match(unsigned id, Position impact, Position current, Time received,
                               std::chrono::milliseconds allowed, Time now) const {
        if (!finite(impact) || !finite(current) || received > now ||
            now-received > std::chrono::seconds(1) || allowed.count() < 0 || allowed.count() > 1000)
            return std::nullopt;
        if (distance(impact,current) <= kImpactTolerance) return Match{current,0.f};
        const auto found = samples_.find(id);
        if (found == samples_.end()) return std::nullopt;
        const auto since = received-allowed;
        const auto& list = found->second;
        for (std::size_t n=list.size(); n>0; --n) {
            const auto& b = list[n-1];
            if (b.when >= since && b.when <= received && distance(impact,b.position) <= kImpactTolerance)
                return Match{b.position,std::chrono::duration<float,std::milli>(received-b.when).count()};
            if (n<2) continue;
            const auto& a = list[n-2];
            const float seconds = std::chrono::duration<float>(b.when-a.when).count();
            // Do not invent intermediate positions across hitches or teleports.
            if (seconds <= 0.f || seconds > .25f || b.when < since || a.when > received ||
                distance(a.position,b.position) > seconds*1500.f+60.f) continue;
            const auto low = (std::max)(a.when,since), high = (std::min)(b.when,received);
            const auto from = interpolate(a,b,low), to = interpolate(a,b,high);
            const float dx=to.x-from.x,dy=to.y-from.y,dz=to.z-from.z;
            const float length=dx*dx+dy*dy+dz*dz;
            const float alpha=length>0.f?std::clamp(((impact.x-from.x)*dx+(impact.y-from.y)*dy+
                (impact.z-from.z)*dz)/length,0.f,1.f):0.f;
            const Position closest{from.x+alpha*dx,from.y+alpha*dy,from.z+alpha*dz};
            if (distance(impact,closest) <= kImpactTolerance) {
                const auto when = low + std::chrono::duration_cast<Clock::duration>((high-low)*alpha);
                return Match{closest,std::chrono::duration<float,std::milli>(received-when).count()};
            }
        }
        return std::nullopt;
    }
private:
    struct Sample { Time when; Position position; };
    static bool finite(Position p) { return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z); }
    static float distance(Position a, Position b) { return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z); }
    static Position interpolate(const Sample& a,const Sample& b,Time when) {
        const float t=std::chrono::duration<float>(when-a.when).count()/std::chrono::duration<float>(b.when-a.when).count();
        return {a.position.x+(b.position.x-a.position.x)*t,a.position.y+(b.position.y-a.position.y)*t,
            a.position.z+(b.position.z-a.position.z)*t};
    }
    std::map<unsigned,std::deque<Sample>> samples_;
};
}

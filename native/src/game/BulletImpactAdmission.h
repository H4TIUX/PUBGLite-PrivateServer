#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <set>
#include <tuple>

namespace ogbg::game::impact {
// Cosmetic admission only. This never modifies health, ammo, or hit acceptance.
class Admission {
public:
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    struct Shot {
        Time when;
        int weapon = 0;
        std::set<std::tuple<int,int,int>> points;
    };
    bool fire(std::uint32_t actor, std::uint32_t attack, int weapon, Time now,
              Time burst, unsigned magazine, unsigned elapsedBudget) {
        expire(now);
        const auto key = std::make_pair(actor,attack);
        if (!actor || !magazine || !elapsedBudget || shots_.count(key)) return false;
        if (burst != burst_ || actor != actor_) {
            burst_ = burst;
            actor_ = actor;
            burstShots_ = 0;
        }
        if (burstShots_ >= (std::min)(magazine,elapsedBudget) || shots_.size() >= 128)
            return false;
        ++burstShots_;
        shots_.emplace(key, Shot{now,weapon,{}});
        return true;
    }
    bool impact(std::uint32_t actor, std::uint32_t attack, int x,int y,int z,Time now) {
        expire(now);
        const auto found = shots_.find({actor,attack});
        if (found == shots_.end()) return false;
        auto& shot = found->second;
        // Native shotgun rounds contain up to nine pellets. Other rounds can
        // report an entry and exit surface, but cannot flood arbitrary points.
        const unsigned maximum = (shot.weapon >= 104001 && shot.weapon <= 104003) || shot.weapon==106006 ? 9 : 2;
        if (shot.points.size() >= maximum || !allowance(now)) return false;
        if (!shot.points.emplace(x,y,z).second) return false;
        ++windowEvents_;
        return true;
    }
    std::size_t size() const { return shots_.size(); }
private:
    bool allowance(Time now) {
        if (window_ == Time{} || now-window_ >= std::chrono::seconds(1)) {
            window_ = now;
            windowEvents_ = 0;
        }
        return windowEvents_ < 128;
    }
    void expire(Time now) {
        // Attack IDs are not ordered by receipt time, so inspect every entry.
        for (auto it=shots_.begin();it!=shots_.end();)
            if (now-it->second.when > std::chrono::seconds(3)) it=shots_.erase(it);
            else ++it;
    }
    std::map<std::pair<std::uint32_t,std::uint32_t>,Shot> shots_;
    Time burst_{},window_{};
    std::uint32_t actor_=0;
    unsigned burstShots_=0,windowEvents_=0;
};
}

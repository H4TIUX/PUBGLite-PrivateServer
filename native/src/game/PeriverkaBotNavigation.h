#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <queue>
#include <vector>

#include "game/BodieTeamRules.h"
#include "game/PeriverkaSpawns.h"
#include "game/TrainingSphereSweep.h"

namespace ogbg::game::ffa {

inline float botHorizontalDistance(const Spawn& a, const Spawn& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

template<class Sweep>
bool walkPeriverkaBot(const Spawn& from, float x, float y, Spawn& to, const Sweep& sweep) {
    using training::collision::Vec3;
    constexpr float halfHeight = 88.f;
    const auto feet = from.z - halfHeight;
    const Vec3 top{x, y, feet + 52.f}, bottom{x, y, feet - 80.f};
    const auto floor = sweep(top, bottom, 0.f);
    if (!floor.hit || floor.startsOverlapping || floor.normal.z < .55f) return false;
    const float z = top.z + static_cast<float>(floor.fraction) * (bottom.z - top.z) + halfHeight + 2.f;
    if (z - from.z > 45.f || from.z - z > 64.f) return false;
    for (const float height : {-30.f, 44.f}) {
        const Vec3 start{from.x, from.y, from.z + height};
        const Vec3 end{x, y, z + height};
        if (sweep(start, end, 32.f).hit) return false;
    }
    to = {x, y, z};
    return true;
}

class PeriverkaBotNavigation {
    static constexpr float defaultGrid_ = 48.f;
    float grid_ = defaultGrid_;
    bool bodie_ = false;
    static constexpr float heightKey_ = 40.f;
    static constexpr float maxTraceStep_ = 36.f;
    static constexpr std::size_t none_ = (std::numeric_limits<std::size_t>::max)();

    struct Neighbors {
        std::array<std::size_t, 8> ids{};
        std::size_t count = 0;
    };
    struct Node {
        Spawn point;
        std::optional<Neighbors> neighbors;
    };
    struct Visit {
        float distance;
        std::size_t parent;
        bool closed = false;
    };
    struct Frontier {
        float priority;
        std::size_t id;
        bool operator<(const Frontier& other) const {
            if (priority != other.priority) return priority > other.priority;
            return id > other.id;
        }
    };
    std::vector<Node> nodes_;
    std::map<std::array<int, 3>, std::size_t> ids_;

    bool insideArena(float x, float y) const {
        if (bodie_) return x >= 29800.f && x <= 44200.f && y >= 44600.f && y <= 51400.f;
        static const auto bounds = [] {
            auto first = kPeriverkaSpawns.front();
            auto last = first;
            for (auto spot : kPeriverkaSpawns) {
                first.x = (std::min)(first.x, spot.x);
                first.y = (std::min)(first.y, spot.y);
                last.x = (std::max)(last.x, spot.x);
                last.y = (std::max)(last.y, spot.y);
            }
            return std::array<float, 4>{first.x - 500.f, first.y - 500.f, last.x + 500.f, last.y + 500.f};
        }();
        return x >= bounds[0] && y >= bounds[1] && x <= bounds[2] && y <= bounds[3];
    }

    static float distance(const Spawn& from, const Spawn& to) {
        return std::hypot(botHorizontalDistance(from, to), from.z - to.z);
    }

    static float estimate(const Spawn& from, const Spawn& to) {
        // A small heuristic weight steers a time-limited search toward the
        // destination. Every edge still has to pass its physical sweeps.
        return 1.35f * distance(from, to);
    }

    template<class Step>
    std::optional<Spawn> walkSegment(const Spawn& start, float x, float y, const Step& step) const {
        if (!insideArena(x, y)) return std::nullopt;
        const int parts = (std::max)(1, static_cast<int>(std::ceil(botHorizontalDistance(start, {x, y, start.z}) / maxTraceStep_)));
        auto previous = start;
        for (int i = 1; i <= parts; ++i) {
            const float fraction = static_cast<float>(i) / parts;
            Spawn point{};
            if (!step(previous, start.x + (x - start.x)*fraction, start.y + (y - start.y)*fraction, point))
                return std::nullopt;
            previous = point;
        }
        return previous;
    }

    std::size_t insert(const Spawn& point) {
        const std::array<int, 3> key{static_cast<int>(std::lround(point.x / grid_)),
                                    static_cast<int>(std::lround(point.y / grid_)),
                                    static_cast<int>(std::lround(point.z / heightKey_))};
        const auto [entry, inserted] = ids_.emplace(key, nodes_.size());
        if (inserted) nodes_.push_back({point, std::nullopt});
        return entry->second;
    }

    template<class Step>
    std::optional<std::size_t> anchor(const Spawn& position, const Step& step) {
        const float cellX = std::round(position.x / grid_) * grid_;
        const float cellY = std::round(position.y / grid_) * grid_;
        std::array<Spawn, 9> candidates{};
        std::size_t i = 0;
        for (int x : {-1, 0, 1}) {
            for (int y : {-1, 0, 1}) candidates[i++] = {cellX + x*grid_, cellY + y*grid_, position.z};
        }
        std::sort(candidates.begin(), candidates.end(), [&](const auto& a, const auto& b) {
            return botHorizontalDistance(position, a) < botHorizontalDistance(position, b);
        });
        for (const auto& candidate : candidates) {
            if (const auto reached = walkSegment(position, candidate.x, candidate.y, step))
                return insert(*reached);
        }
        return std::nullopt;
    }

    template<class Step>
    const Neighbors& neighbors(std::size_t id, const Step& step) {
        if (nodes_[id].neighbors) return *nodes_[id].neighbors;
        const auto point = nodes_[id].point;
        Neighbors result;
        for (int x : {-1, 0, 1}) {
            for (int y : {-1, 0, 1}) {
                if (x == 0 && y == 0) continue;
                if (const auto destination = walkSegment(point, point.x + x*grid_, point.y + y*grid_, step))
                    result.ids[result.count++] = insert(*destination);
            }
        }
        nodes_[id].neighbors = result;
        return *nodes_[id].neighbors;
    }

public:
    class Search {
        friend PeriverkaBotNavigation;
        Spawn goal_{};
        std::priority_queue<Frontier> frontier_;
        std::map<std::size_t, Visit> visited_;
        std::size_t start_ = none_, closest_ = none_, expanded_ = 0;
    };

    enum class Status { Searching, Ready, Unreachable };

    PeriverkaBotNavigation() = default;
    explicit PeriverkaBotNavigation(bool bodie) : grid_(bodie ? 72.f : defaultGrid_), bodie_(bodie) {}

    bool contains(float x, float y) const { return insideArena(x, y); }

    std::size_t size() const { return nodes_.size(); }

    template<class Step, class Stop>
    void precompute(const Step& step, const Stop& stop) {
        const auto seed = [&](const auto& spawns) {
            for (const auto& start : spawns) {
                if (stop()) return;
                anchor(start, step);
            }
        };
        if (bodie_) seed(bodie::kSpawns);
        else seed(kPeriverkaSpawns);
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            if (stop()) return;
            neighbors(i, step);
        }
    }

    template<class Generator>
    std::optional<Spawn> patrolGoal(const Spawn& here, Generator& random) const {
        if (nodes_.empty()) return std::nullopt;
        const bool exploreAnotherLevel = std::uniform_int_distribution<int>(1, 5)(random) == 1;
        std::uniform_int_distribution<std::size_t> sample(0, nodes_.size() - 1);
        std::optional<Spawn> alternative;
        for (int attempt = 0; attempt < 24; ++attempt) {
            const auto& point = nodes_[sample(random)].point;
            const float range = botHorizontalDistance(here, point);
            if (range < 380.f || range > 1350.f) continue;
            const float rise = std::abs(here.z - point.z);
            if (rise < 86.f) {
                if (!exploreAnotherLevel) return point;
                alternative = point;
            } else if (exploreAnotherLevel && rise > 230.f && rise < 410.f) return point;
        }
        return alternative;
    }

    template<class Generator>
    std::optional<Spawn> bodiePatrolGoal(const Spawn& here, const Spawn& base, float laneY, Generator& random) const {
        if (nodes_.empty() || std::abs(here.x-base.x)<550.f) return std::nullopt;
        const float direction=base.x>here.x?1.f:-1.f;
        const float targetX=here.x+direction*(std::min)(std::abs(base.x-here.x),
            std::uniform_real_distribution<float>{1400.f,2350.f}(random));
        const float targetY=laneY+std::uniform_real_distribution<float>{-200.f,200.f}(random);
        std::optional<Spawn> goal;
        float best=2600.f;
        std::uniform_int_distribution<std::size_t> sample(0,nodes_.size()-1);
        for (int attempt=0; attempt<220; ++attempt) {
            const auto& point=nodes_[sample(random)].point;
            const float progress=(point.x-here.x)*direction;
            if (progress<350.f || progress>3400.f || std::abs(point.z-here.z)>105.f) continue;
            const float score=std::hypot(point.x-targetX,point.y-targetY);
            if (score>=best) continue;
            best=score;
            goal=point;
        }
        return goal;
    }

    template<class Step>
    bool begin(Search& request, const Spawn& start, const Spawn& goal, const Step& step) {
        request = {};
        const auto first = anchor(start, step);
        if (!first) return false;
        request.goal_ = goal;
        request.start_ = request.closest_ = *first;
        request.visited_.emplace(*first, Visit{0.f, none_});
        request.frontier_.push({estimate(nodes_[*first].point, goal), *first});
        return true;
    }

    template<class Step>
    Status advance(Search& request, std::vector<Spawn>& path, unsigned newNodes, const Step& step) {
        constexpr std::size_t maxExpansions = 3200;
        constexpr unsigned expansionsPerUpdate = 104;
        unsigned expanded = 0;
        while (!request.frontier_.empty() && request.expanded_ < maxExpansions) {
            const auto current = request.frontier_.top().id;
            auto& visit = request.visited_.at(current);
            if (visit.closed) {
                request.frontier_.pop();
                continue;
            }
            const bool cached = nodes_[current].neighbors.has_value();
            if (expanded == expansionsPerUpdate || (!cached && newNodes == 0)) return Status::Searching;
            request.frontier_.pop();
            visit.closed = true;
            ++request.expanded_;
            ++expanded;
            const auto point = nodes_[current].point;
            const auto remaining = distance(point, request.goal_);
            if (remaining < distance(nodes_[request.closest_].point, request.goal_)) request.closest_ = current;
            if (remaining < 78.f && std::abs(point.z - request.goal_.z) < 55.f)
                return finish(request, current, path);
            if (!cached) --newNodes;
            const auto& adjacent = neighbors(current, step);
            for (std::size_t i = 0; i < adjacent.count; ++i) {
                const auto next = adjacent.ids[i];
                const auto& nextPoint = nodes_[next].point;
                const float cost = visit.distance + distance(point, nextPoint);
                auto [entry, inserted] = request.visited_.try_emplace(next, Visit{cost, current});
                if (!inserted && (entry->second.closed || cost >= entry->second.distance)) continue;
                entry->second = {cost, current};
                request.frontier_.push({cost + estimate(nextPoint, request.goal_), next});
            }
        }
        // A marked position can move or land on furniture. Approach the
        // reachable part of it without treating a wall as an open passage.
        if (request.closest_ != none_ && request.closest_ != request.start_ &&
            distance(nodes_[request.closest_].point, request.goal_) + 160.f <
                distance(nodes_[request.start_].point, request.goal_))
            return finish(request, request.closest_, path);
        path.clear();
        return Status::Unreachable;
    }

private:
    Status finish(const Search& request, std::size_t last, std::vector<Spawn>& path) const {
        path.clear();
        for (auto id = last; id != none_; id = request.visited_.at(id).parent) path.push_back(nodes_[id].point);
        std::reverse(path.begin(), path.end());
        return Status::Ready;
    }
};

} // namespace ogbg::game::ffa

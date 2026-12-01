#pragma once

#include "game/ErangelBotTerrain.h"
#include "game/TrainingBurnState.h"
#include "game/TrainingCapsuleVisibility.h"

#include <map>
#include <set>
#include <utility>

namespace ogbg::game::erangel {

class GroundFires {
public:
    using Position = BattleRoyaleRound::Position;
    using Time = training::TrainingBurnState::Time;

    struct BurnUpdate {
        unsigned source = 0;
        int due = 0;
        unsigned enteredSource = 0;
        bool ignite = false;
    };

    bool add(unsigned source, unsigned actor, Position position, Time now) {
        if (!source || !actor || !std::isfinite(position.x) || !std::isfinite(position.y) ||
            !std::isfinite(position.z) || !registered_.emplace(source, actor).second) return false;
        const auto duration = std::chrono::duration_cast<training::TrainingBurnState::Clock::duration>(
            std::chrono::duration<float>(training::kMolotovFireDuration));
        fires_.emplace(Key{source, actor}, Fire{position, now + duration});
        return true;
    }

    template<class IsAlive>
    void prune(Time now, IsAlive&& isAlive) {
        for (auto it = fires_.begin(); it != fires_.end();) {
            if (it->second.expires <= now) it = fires_.erase(it);
            else ++it;
        }
        for (auto it = victims_.begin(); it != victims_.end();) {
            if (!isAlive(it->first)) it = victims_.erase(it);
            else ++it;
        }
    }

    bool active() const { return !fires_.empty() || !victims_.empty(); }

    BurnUpdate update(unsigned victim, Position center, float radius, float halfHeight, Time now,
                      const MapData& map, const BotTerrain& terrain) {
        std::set<Key> touching;
        for (const auto& [key, fire] : fires_) {
            if (std::hypot(center.x - fire.position.x, center.y - fire.position.y,
                           center.z - fire.position.z) > 500.f) continue;
            if (training::collision::anyCapsuleAxisVisible(fire.position, center, radius, halfHeight,
                    [&](Position from, Position to) { return terrain.sweepThrowable(map, from, to, 0.f).hit; }))
                touching.insert(key);
        }
        if (touching.empty() && !victims_.count(victim)) return {};

        auto& state = victims_[victim];
        BurnUpdate result{state.source, state.burn.takeDue(now)};
        for (const auto& fire : touching) {
            if (state.touching.count(fire)) continue;
            // Refresh one burn timer even when several fires are entered together.
            result.enteredSource = state.source = fire.first;
            result.ignite = !state.burn.active();
            state.burn.apply(now);
            break;
        }
        state.touching = std::move(touching);
        if (!state.burn.active() && state.touching.empty()) victims_.erase(victim);
        return result;
    }

private:
    using Key = std::pair<unsigned, unsigned>;
    struct Fire { Position position; Time expires; };
    struct Victim { std::set<Key> touching; training::TrainingBurnState burn; unsigned source = 0; };

    std::set<Key> registered_;
    std::map<Key, Fire> fires_;
    std::map<unsigned, Victim> victims_;
};

}

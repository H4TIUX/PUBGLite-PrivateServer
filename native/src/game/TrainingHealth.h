#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>

namespace ogbg::game::training {
// Training players stay alive at one health after otherwise lethal damage.
// The damage source must validate armor, range and obstruction separately.
inline std::optional<float> healthAfterDamage(float health,float damage,bool lethal=false){
 if(!std::isfinite(health)||!std::isfinite(damage)||health<(lethal?0.f:1.f)||damage<0.f)return {};
 if(health==0.f)return 0.f; // Damage cannot resurrect a dead player.
 return (std::max)(lethal?0.f:1.f,health-damage);
}

class FfaHealthRecovery {
public:
    using Clock = std::chrono::steady_clock;

    void onDamage(float health, Clock::time_point now) {
        nextTick_ = health > 0.f && health < 75.f
            ? now + std::chrono::seconds(7) : Clock::time_point{};
    }

    std::optional<float> tick(float health, Clock::time_point now) {
        if (health <= 0.f || health >= 75.f) clear();
        if (nextTick_ == Clock::time_point{} || now < nextTick_) return {};
        const auto ticks = std::chrono::duration_cast<std::chrono::seconds>(now - nextTick_) +
            std::chrono::seconds(1);
        const auto recovered = (std::min)(75.f, health + 10.f * static_cast<float>(ticks.count()));
        nextTick_ += ticks;
        if (recovered >= 75.f) clear();
        return recovered;
    }

    void clear() { nextTick_ = {}; }

private:
    Clock::time_point nextTick_{};
};

}

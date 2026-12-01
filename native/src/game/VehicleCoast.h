#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>

namespace ogbg::game::training {

struct VehicleCoast {
    using Clock=std::chrono::steady_clock;
    using Vector=std::array<float,3>;

    Vector origin{}, velocity{};
    Clock::time_point start{};
    float duration=0.f;

    static VehicleCoast fromVelocity(const Vector& origin,const Vector& velocity,Clock::time_point now) {
        const float speed=std::hypot(velocity[0],velocity[1]);
        if (!std::isfinite(speed)||!std::isfinite(velocity[2])||speed<160.f||speed>5250.f||
            std::abs(velocity[2])>speed*.22f) return {};
        constexpr float rollingDeceleration=510.f; // cm/s²
        constexpr float maxDuration=1.8f;
        constexpr float maxDistance=1200.f; // cm
        const float duration=(std::min)({maxDuration,speed/rollingDeceleration,2.f*maxDistance/speed});
        return {origin,velocity,now,duration};
    }

    float elapsed(Clock::time_point now) const {
        return std::clamp(std::chrono::duration<float>(now-start).count(),0.f,duration);
    }

    Vector position(float time) const {
        if (duration<=0.f) return origin;
        const float t=std::clamp(time,0.f,duration);
        const float travel=t*(1.f-t/(2.f*duration));
        return {origin[0]+velocity[0]*travel,origin[1]+velocity[1]*travel,origin[2]+velocity[2]*travel};
    }

    Vector speed(float time) const {
        if (duration<=0.f) return {};
        const float factor=1.f-std::clamp(time,0.f,duration)/duration;
        return {velocity[0]*factor,velocity[1]*factor,velocity[2]*factor};
    }

    explicit operator bool() const {return duration>0.f;}
};

}

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace ogbg::game::bot {

struct AimOrigin {
    std::array<float, 3> point;
    std::int8_t peek = 0;
};

template<class Visible>
std::optional<AimOrigin> aimOrigin(const float (&center)[3], const float (&target)[3], const Visible& visible) {
    if (visible(center, target)) return AimOrigin{{center[0], center[1], center[2]}};
    const float x = target[0] - center[0];
    const float y = target[1] - center[1];
    const float range = std::hypot(x, y);
    if (range < 80.f) return std::nullopt;
    constexpr float reach = 38.f;
    for (const std::int8_t side : {std::int8_t{-1}, std::int8_t{1}}) {
        const float eye[]{center[0] - side*y*reach/range, center[1] + side*x*reach/range, center[2]};
        if (visible(center, eye) && visible(eye, target)) return AimOrigin{{eye[0], eye[1], eye[2]}, side};
    }
    return std::nullopt;
}

}

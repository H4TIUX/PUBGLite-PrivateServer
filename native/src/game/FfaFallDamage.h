#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include "game/TrainingMovementWire.h"

namespace ogbg::game::ffa {

class FallDamageTracker {
public:
    void reset() {
        previous_.reset();
        peakZ_.reset();
    }

    float update(const movement::ClientMove& sample) {
        if (!std::isfinite(sample.timestamp) || !std::isfinite(sample.location[0]) ||
            !std::isfinite(sample.location[1]) || !std::isfinite(sample.location[2])) {
            reset();
            return 0.f;
        }
        if (previous_ && sample.timestamp == previous_->timestamp) return 0.f;

        constexpr unsigned walking = 1;
        constexpr unsigned falling = 3;
        // Periverka reports native vault root motion as custom mode 16. The
        // character may already have descended before switching to falling.
        constexpr unsigned vaulting = 16;
        const bool continuous = previous_ && isContinuous(*previous_, sample);
        if (!continuous) peakZ_.reset();

        const float z = sample.location[2];
        float damage = 0.f;
        if (sample.mode == falling || sample.mode == vaulting) {
            const float takeoffZ = continuous && previous_->mode == walking ? previous_->z : z;
            peakZ_ = (std::max)({peakZ_.value_or(z), takeoffZ, z});
        } else {
            if (sample.mode == walking && peakZ_) {
                constexpr float safeDropCm = 800.f;
                constexpr float damagePerCm = 0.15f;
                damage = std::clamp((*peakZ_ - z - safeDropCm) * damagePerCm, 0.f, 100.f);
            }
            peakZ_.reset();
        }
        previous_ = Move{sample.timestamp, sample.location[0], sample.location[1], z, sample.mode};
        return damage;
    }

private:
    struct Move {
        float timestamp, x, y, z;
        unsigned mode;
    };

    static bool isContinuous(const Move& previous, const movement::ClientMove& current) {
        const float dt = current.timestamp - previous.timestamp;
        if (dt <= 0.f || dt > 0.25f) return false;

        // Discard position corrections and other jumps between movement samples.
        const float maxStep = 5000.f * dt;
        return std::abs(current.location[0] - previous.x) <= maxStep &&
               std::abs(current.location[1] - previous.y) <= maxStep &&
               std::abs(current.location[2] - previous.z) <= maxStep;
    }

    std::optional<Move> previous_;
    std::optional<float> peakZ_;
};

}

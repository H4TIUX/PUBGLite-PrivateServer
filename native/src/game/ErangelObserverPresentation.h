#pragma once

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <deque>
#include <utility>

#include "game/BattleRoyaleRound.h"

namespace ogbg::game::erangel {

inline const BattleRoyaleRound::Circle& observerCircle(const BattleRoyaleRound::ZoneState& zone) {
    return zone.warning || zone.releasing ? zone.next : zone.current;
}

inline constexpr auto kObserverPresentationDelay = std::chrono::seconds(2);

// Keep a single ordered stream of the observer's encoded game updates. Packet
// sequence numbers are assigned on playback, so transport ACKs remain live.
template<class Update>
class ObserverPresentation {
    using Clock = std::chrono::steady_clock;
    struct Entry {
        Clock::time_point at;
        Update update;
        std::size_t bytes;
    };

    std::deque<Entry> entries_;
    std::size_t bytes_ = 0;

public:
    bool push(Clock::time_point now, Update update, std::size_t bytes) {
        constexpr std::size_t maxBytes = 2 * 1024 * 1024;
        constexpr std::size_t maxUpdates = 8192;
        if (bytes > maxBytes - bytes_ || entries_.size() >= maxUpdates) return false;
        bytes_ += bytes;
        entries_.push_back({now + kObserverPresentationDelay, std::move(update), bytes});
        return true;
    }

    template<class Send>
    bool dispatch(Clock::time_point now, Send send) {
        while (!entries_.empty() && entries_.front().at <= now) {
            const auto& next = entries_.front();
            if (!send(next.update)) return false;
            bytes_ -= next.bytes;
            entries_.pop_front();
        }
        return true;
    }

    bool empty() const { return entries_.empty(); }
    void clear() { entries_.clear(); bytes_ = 0; }
};

}

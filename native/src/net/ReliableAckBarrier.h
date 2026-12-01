#pragma once
#include <cstddef>
#include <cstdint>
#include <set>
#include <utility>

namespace ogbg::net {
// Tracks reliable channel sequences, not packet IDs: retransmission can place
// the same bunch in a different packet, and packets can arrive out of order.
class ReliableAckBarrier {
public:
    void clear() { pending_.clear(); }
    void track(std::int32_t channel, std::int32_t sequence) { pending_.emplace(channel, sequence); }
    void acknowledge(std::int32_t channel, std::int32_t sequence) { pending_.erase({channel, sequence}); }
    bool contains(std::int32_t channel, std::int32_t sequence) const { return pending_.count({channel,sequence}) != 0; }
    bool empty() const { return pending_.empty(); }
    std::size_t size() const { return pending_.size(); }
private:
    std::set<std::pair<std::int32_t, std::int32_t>> pending_;
};
}

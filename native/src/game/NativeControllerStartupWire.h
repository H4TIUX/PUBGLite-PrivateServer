#pragma once

#include "net/UeNetConnection.h"

#include <algorithm>
#include <cstddef>

namespace ogbg::game {

inline constexpr std::size_t kControllerStartupBufferBits = 16 * 1024;

// The controller's package-map export has already opened this partial chain.
// Keep intermediate payloads byte-aligned and move the must-map flag to its final bunch.
inline bool queueControllerStartupPayload(net::UeNetConnection& connection,
                                           net::UeNetConnection::Bunch bunch,
                                           const net::BitWriter& payload) {
    constexpr std::size_t fragmentBits = 1180 * 8;
    if (payload.isError() || !payload.numBits()) return false;
    const bool hasMustBeMappedGuids = bunch.hasMustBeMappedGuids;
    for (std::size_t offset = 0; offset < payload.numBits();) {
        const auto size = (std::min)(fragmentBits, payload.numBits() - offset);
        bunch.partialFinal = offset + size == payload.numBits();
        bunch.hasMustBeMappedGuids = bunch.partialFinal && hasMustBeMappedGuids;
        if (!connection.queueBunch(bunch, [&](net::BitWriter& chunk) {
            chunk.serializeBits(payload.data() + offset / 8, size);
        })) return false;
        offset += size;
    }
    return true;
}

}

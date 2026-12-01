#pragma once

#include <cstdint>
#include "net/UeBitStream.h"

namespace ogbg::game::ffa {

// Stock STExtraBaseCharacter::ServerSetPeekState(IsLeft, ButtonDown).
// Bool RPC arguments have no optional-value prefix on this client's wire.
struct ClientPeekRequest {
    bool left = false;
    bool pressed = false;
};

inline bool readClientPeekRequest(net::BitReader reader, ClientPeekRequest& result) {
    if (reader.isError() || reader.bitsLeft() != 2) return false;
    ClientPeekRequest request;
    request.left = reader.readBit() != 0;
    request.pressed = reader.readBit() != 0;
    if (reader.isError() || !reader.atEnd()) return false;
    result = request;
    return true;
}

inline std::int8_t applyClientPeekRequest(std::int8_t current, const ClientPeekRequest& request) {
    const std::int8_t side = request.left ? -1 : 1;
    if (request.pressed) return side;
    // A delayed release from the other key must not cancel the current lean.
    return current == side ? 0 : current;
}

// Stock STExtraAnimInstance::EvaluateLeaning checks character state 10 before
// reading either side flag. A simulated proxy reads ServerSimulateStates.
// Sending NM_SetPeekState alone therefore changes flags without animating.
inline int withPeekSimulatedState(int states, std::int8_t peek) {
    constexpr int peeking = 1 << 10;
    return (states & ~peeking) | (peek ? peeking : 0);
}

// NM_SetPeekState(Enable, IsLeft) changes one side. Releasing a left lean
// must disable the left side, and switching sides must clear the old side.
template<class Send>
void writePeekTransition(std::int8_t previous, std::int8_t current, Send&& send) {
    if (previous == current) return;
    const auto update = [&](bool enable, bool left) {
        net::BitWriter parameters(8);
        parameters.writeBit(enable);
        parameters.writeBit(left);
        send(parameters);
    };
    if (previous) update(false, previous < 0);
    if (current) update(true, current < 0);
}

}

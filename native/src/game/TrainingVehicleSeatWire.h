#pragma once

#include <array>
#include "net/UeBitStream.h"

namespace ogbg::game::training {

inline bool readVehicleSeatType(net::BitReader& reader) {
    return reader.readBit() && reader.readIntWrapped(2) == 1;
}

inline void writeVehicleSeatType(net::BitWriter& writer, bool passenger) {
    writer.writeBit(passenger);
    if (passenger) writer.writeIntWrapped(1, 2);
}

inline void writeVehicleSeatChange(net::BitWriter& writer, bool success, int seat, bool indexed) {
    writer.writeBit(success);
    if (indexed) {
        writer.writeBit(seat != 0);
        if (seat != 0) writer.writeInt32(seat);
    } else {
        writeVehicleSeatType(writer, seat > 0);
    }
}

inline int freeVehicleSeat(const std::array<unsigned,8>& riders, int count, int first, int skip = -1) {
    for (int step = 0; step < count; ++step) {
        const int seat = (first + step) % count;
        if (seat != skip && riders[seat] == 0) return seat;
    }
    return -1;
}

inline std::array<float,3> trainingVehicleExitPosition(const std::array<float,3>& position,
                                                       float forwardX, float forwardY,
                                                       bool swimming, bool narrow, float waterSurface) {
    // Keep a land exit within the client's handled interaction distance.
    const float side = swimming ? 320.f : narrow ? 135.f : 200.f;
    return {position[0] - forwardY * side, position[1] + forwardX * side,
            swimming ? waterSurface + 50.f : position[2] + 100.f};
}

}

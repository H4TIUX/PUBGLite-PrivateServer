#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "game/InventoryWire.h"
#include "game/TrainingRepMovementWire.h"

namespace ogbg::game::erangel {

struct ObserverMapPlayer {
    std::uint32_t key;
    int team;
    std::string name;
    std::array<int, 3> position;
    int health;
    int kills;
    int liveState;
    std::uint32_t view=0;
};

inline bool sameObserverRoster(const ObserverMapPlayer& a, const ObserverMapPlayer& b) {
    return a.key == b.key && a.team == b.team && a.name == b.name;
}

inline bool sameObserverPosition(const ObserverMapPlayer& a, const ObserverMapPlayer& b) {
    return a.key == b.key && a.position == b.position && a.health == b.health &&
           a.kills == b.kills && a.liveState == b.liveState && a.view == b.view;
}

inline void writeViewDirection(net::BitWriter& writer,std::uint32_t view,unsigned handle) {
    writer.writeIntPacked(handle);
    constexpr double radians=6.28318530717958647692/65536.0;
    const double pitch=double(view&65535u)*radians,yaw=double(view>>16)*radians;
    for(double component:{std::cos(pitch)*std::cos(yaw),std::cos(pitch)*std::sin(yaw),std::sin(pitch)})
        writer.writeIntWrapped(static_cast<std::uint16_t>(std::lround((std::clamp(component,-1.0,1.0)+1.0)*32767.5)),65536);
}

// Native PC PlayerState FRepLayout, verified against the shipped executable.
inline bool writePcObserverState(net::BitWriter& writer,const ObserverMapPlayer& player) {
    writer.writeBit(0);
    writer.writeIntPacked(29);writer.writeInt32(player.kills);
    writer.writeIntPacked(31);writer.writeInt32(player.team);
    writer.writeIntPacked(40);writer.writeIntWrapped(static_cast<unsigned>(player.liveState),8);
    writer.writeIntPacked(46);writer.writeFloat(static_cast<float>(player.health));
    writer.writeIntPacked(48);
    const float location[3]={float(player.position[0]),float(player.position[1]),float(player.position[2])};
    if (!training::repMovementVector(writer,location,2,2100000.f)) return false;
    writeViewDirection(writer,player.view,49);
    writer.writeIntPacked(61);writer.writeBit(0); // Active participants are not quitters.
    writer.writeIntPacked(68);writer.writeInt32(player.kills);
    writer.writeIntPacked(86);writer.writeInt32(player.team);
    writer.writeIntPacked(0);
    return !writer.isError();
}

inline void writeObserverRoster(net::BitWriter& writer, const std::vector<ObserverMapPlayer>& players) {
    writer.writeBit(0);
    writer.writeIntPacked(27); // STExtraOBState.TotalPlayers
    inventory::u16(writer, static_cast<std::uint16_t>(players.size()));
    for (std::uint32_t i = 0; i < players.size(); ++i) {
        const auto& player = players[i];
        writer.writeIntPacked(i * 3 + 1); writer.writeUInt32(player.key);
        writer.writeIntPacked(i * 3 + 2); writer.writeString(player.name);
        writer.writeIntPacked(i * 3 + 3); writer.writeInt32(player.team);
    }
    writer.writeIntPacked(0);
    writer.writeIntPacked(0);
}

inline void writeObserverPositions(net::BitWriter& writer, const std::vector<ObserverMapPlayer>& players,
                                   const std::vector<ObserverMapPlayer>& previous) {
    writer.writeBit(0);
    writer.writeIntPacked(62); // STExtraPlayerController.TotalPlayers
    inventory::u16(writer, static_cast<std::uint16_t>(players.size()));
    for (std::uint32_t i = 0; i < players.size(); ++i) {
        const auto& player = players[i];
        if (i < previous.size() && sameObserverPosition(player, previous[i])) continue;
        writer.writeIntPacked(i * 8 + 1); writer.writeInt32(player.health);
        writer.writeIntPacked(i * 8 + 2); writer.writeInt32(100);
        writer.writeIntPacked(i * 8 + 3); writer.writeInt32(player.kills);
        writer.writeIntPacked(i * 8 + 4); writer.writeInt32(player.liveState);
        writer.writeIntPacked(i * 8 + 5); writer.writeUInt32(player.key);
        for (std::uint32_t axis = 0; axis < player.position.size(); ++axis) {
            writer.writeIntPacked(i * 8 + 6 + axis);
            writer.writeInt32(player.position[axis]);
        }
    }
    writer.writeIntPacked(0);
    writer.writeIntPacked(0);
}

}

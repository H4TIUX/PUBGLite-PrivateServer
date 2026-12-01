#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <istream>
#include <optional>
#include <string>
#include "game/ErangelBattleRoyale.h"

namespace ogbg::game::erangel {

using DoorKey = std::pair<std::string, std::string>;

struct Door {
    BattleRoyaleRound::Position location;
    static constexpr float maximumHealth = 100.f;
    std::array<int, 2> open{};
    std::optional<std::array<float, 3>> forward;
    std::array<float, 2> health{maximumHealth, maximumHealth};
    std::uint64_t revision = 0;

    bool broken(bool extra) const { return health[extra] <= 0.f; }

    bool damage(bool extra, float amount) {
        if (!std::isfinite(amount) || amount <= 0.f || broken(extra)) return false;
        health[extra] = (std::max)(0.f, health[extra] - amount);
        if (!broken(extra)) return false;
        open[extra] = 0;
        ++revision;
        return true;
    }

    bool toggle(bool extra, const BattleRoyaleRound::Position* from = nullptr) {
        if (broken(extra)) return false;
        auto& state = open[extra];
        if (state != 0) {
            state = 0;
        } else if (forward && from) {
            const auto& normal = *forward;
            const float side = (from->x - location.x) * normal[0] +
                (from->y - location.y) * normal[1] + (from->z - location.z) * normal[2];
            // Native OpenDoorBy sends -1 for the positive side and +1 otherwise.
            state = side > 0.f ? -1 : 1;
        } else {
            state = 1;
        }
        ++revision;
        return true;
    }

    void reset() {
        open = {};
        health.fill(maximumHealth);
        revision = 0;
    }
};

inline bool loadDoors(std::istream& input, std::map<DoorKey, Door>& doors) {
    std::string header;
    if (!(input >> header) || (header != "OGBG_ERANGEL_DOORS_1" && header != "OGBG_ERANGEL_DOORS_2")) return false;
    const bool oriented = header == "OGBG_ERANGEL_DOORS_2";
    std::map<DoorKey, Door> read;
    std::string tile, actor;
    while (input >> tile) {
        Door door;
        auto& p = door.location;
        if (!(input >> actor >> p.x >> p.y >> p.z) || !withinWorld(p) || read.size() >= 5000 ||
            tile.size() != 17 || tile.compare(0, 13, "pubg_forest_x") != 0 ||
            tile[13] < '0' || tile[13] > '7' || tile[14] != '_' || tile[15] != 'y' ||
            tile[16] < '0' || tile[16] > '7' || actor.size() > 170 || actor.empty() ||
            !std::all_of(actor.begin(), actor.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; }))
            return false;
        if (oriented) {
            std::array<float, 3> axis{};
            if (!(input >> axis[0] >> axis[1] >> axis[2])) return false;
            const auto magnitude = std::hypot(axis[0], axis[1], axis[2]);
            if (!std::isfinite(magnitude) || magnitude < .99f || magnitude > 1.01f) return false;
            door.forward = axis;
        }
        read.emplace(DoorKey{tile, actor}, door);
    }
    if (!input.eof() || read.empty()) return false;
    doors = std::move(read);
    return true;
}

}

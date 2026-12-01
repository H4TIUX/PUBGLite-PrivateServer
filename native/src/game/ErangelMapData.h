#pragma once

#include "game/ErangelBattleRoyale.h"
#include "game/ErangelNativeTerrain.h"

#include <array>
#include <istream>
#include <string>

namespace ogbg::game::erangel {

struct MapSpot {
    BattleRoyaleRound::Position location;
    float yaw = 0;
    float pitch = 0;
    float roll = 0;
};

struct BotBuildingBounds {
    float left, bottom, right, top, roof;
};

inline bool inSchoolBuilding(float x, float y) {
    return x >= 418341.f && x <= 425643.f && y >= 323073.f && y <= 328145.f;
}

class MapData {
public:
    bool load(std::istream& stream) {
        std::string version;
        if (!(stream >> version) || version != "OGBG_ERANGEL_MAP_1") return false;
        MapData parsed;
        char kind = 0;
        while (stream >> kind) {
            if (kind == 'H') {
                int x = 0, y = 0;
                if (!(stream >> x >> y) || x < 0 || y < 0 || x >= 4032 || y >= 4032 ||
                    x % kPatchSections || y % kPatchSections) return false;
                auto [patch, inserted] = parsed.heights_.try_emplace({x, y});
                if (!inserted) return false;
                for (auto& height : patch->second) {
                    if (!(stream >> height)) return false;
                }
            } else if (kind == 'L' || kind == 'V') {
                MapSpot spot;
                auto& position = spot.location;
                auto& points = kind == 'L' ? parsed.loot : parsed.vehicles;
                if (!(stream >> position.x >> position.y >> position.z >> spot.yaw) ||
                    !withinWorld(position) || !std::isfinite(spot.yaw) || std::abs(spot.yaw) > 180.f ||
                    points.size() >= 30000) return false;
                points.push_back(spot);
            } else {
                return false;
            }
        }
        if (!stream.eof() || parsed.heights_.size() != 1024 || parsed.loot.empty() || parsed.vehicles.empty())
            return false;
        *this = std::move(parsed);
        return true;
    }

    std::optional<float> height(float x, float y) const {
        if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f ||
            x >= kMapWidth || y >= kMapWidth) return {};
        constexpr float patchSize = kPatchSections * 200.f;
        const int patchX = static_cast<int>(x / patchSize);
        const int patchY = static_cast<int>(y / patchSize);
        const auto interpolate = [&](const std::int16_t* samples, int subdivisions) {
            const float row = std::clamp(subdivisions * (1.f - (x - patchX * patchSize) / patchSize),
                                         0.f, static_cast<float>(subdivisions));
            const float column = std::clamp(subdivisions * (y - patchY * patchSize) / patchSize,
                                            0.f, static_cast<float>(subdivisions));
            const int r = (std::min)(subdivisions - 1, static_cast<int>(row));
            const int c = (std::min)(subdivisions - 1, static_cast<int>(column));
            const int width = subdivisions + 1;
            const auto blend = [](float from, float to, float t) { return from + (to - from) * t; };
            const float firstRow = blend(samples[r * width + c], samples[r * width + c + 1], column - c);
            const float secondRow = blend(samples[(r + 1) * width + c], samples[(r + 1) * width + c + 1], column - c);
            return blend(firstRow, secondRow, row - r) * (100.f / 128.f);
        };
        if (!fineHeights_.empty()) {
            const auto index = (patchX * kPatchCount + patchY) * kFinePatchArea;
            return interpolate(fineHeights_.data() + index, kFinePatchWidth - 1);
        }
        const auto patch = heights_.find({patchX * kPatchSections, patchY * kPatchSections});
        if (patch == heights_.end()) return {};
        return interpolate(patch->second.data(), 6);
    }

    bool hasFineTerrain() const { return !fineHeights_.empty(); }

    bool loadNativeTerrain(std::istream& stream) { return nativeTerrain_.load(stream); }
    bool hasNativeTerrain() const { return nativeTerrain_.available(); }
    std::optional<float> nativeHeight(float x,float y) const { return nativeTerrain_.height(x,y); }
    std::optional<float> botGroundHeight(float x,float y) const {
        return hasNativeTerrain() ? nativeHeight(x,y) : height(x,y);
    }

    bool loadFineTerrain(std::istream& stream) {
        std::string header;
        if (!std::getline(stream, header) || header != "OGBG_ERANGEL_H2") return false;
        std::vector<std::int16_t> heights(kPatchCount * kPatchCount * kFinePatchArea);
        if (!stream.read(reinterpret_cast<char*>(heights.data()), heights.size() * sizeof(std::int16_t)) ||
            stream.peek() != std::char_traits<char>::eof()) return false;
        fineHeights_ = std::move(heights);
        return true;
    }

    std::vector<MapSpot> loot;
    std::vector<MapSpot> vehicles;
    std::vector<BotBuildingBounds> botBuildings;

    bool loadBotBuildings(std::istream& stream) {
        std::string version;
        if (!(stream >> version) || version != "OGBG_ERANGEL_BOT_BUILDINGS_1") return false;
        std::vector<BotBuildingBounds> parsed;
        while (stream >> std::ws && stream.peek() != std::char_traits<char>::eof()) {
            BotBuildingBounds bounds{};
            if (!(stream >> bounds.left >> bounds.bottom >> bounds.right >> bounds.top >> bounds.roof) ||
                !(0.f <= bounds.left && bounds.left < bounds.right && bounds.right <= kMapWidth &&
                  0.f <= bounds.bottom && bounds.bottom < bounds.top && bounds.top <= kMapWidth) ||
                bounds.right - bounds.left > 20000.f || bounds.top - bounds.bottom > 20000.f ||
                !std::isfinite(bounds.roof) || std::abs(bounds.roof) > 40000.f || parsed.size() >= 20000)
                return false;
            parsed.push_back(bounds);
        }
        if (!stream.eof() || parsed.empty()) return false;
        botBuildings = std::move(parsed);
        return true;
    }

private:
    static constexpr int kPatchSections = 126;
    static constexpr int kPatchCount = 32;
    static constexpr int kFinePatchWidth = 22;
    static constexpr int kFinePatchArea = kFinePatchWidth * kFinePatchWidth;
    std::map<std::pair<int, int>, std::array<std::int16_t, 49>> heights_;
    std::vector<std::int16_t> fineHeights_;
    NativeTerrain nativeTerrain_;
};

}

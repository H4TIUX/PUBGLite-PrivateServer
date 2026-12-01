#pragma once

#include "game/ErangelBotObstacles.h"
#include "game/ErangelDoors.h"
#include "game/ErangelMapData.h"
#include "game/ErangelThrowableCollision.h"
#include "game/TrainingSphereSweep.h"

namespace ogbg::game::erangel {

class BotTerrain {
    using Position = BattleRoyaleRound::Position;
    using Tile = std::pair<int, int>;
    static constexpr float tileSize_ = 5000.f;
    using Bounds = BotBuildingBounds;
    std::vector<Bounds> buildings_;
    std::map<Tile, std::vector<std::size_t>> index_;
    std::vector<BotObstacle> obstacles_;
    std::map<Tile, std::vector<std::uint32_t>> obstacleIndex_;
    ThrowableCollision throwableCollision_;
    ThrowableCollision lootPropCollision_;
    ThrowableCollision weaponPropCollision_;
    std::vector<bool> preciseWeaponObstacles_;

    static std::optional<float> surfaceHeight(const ThrowableCollision& geometry,
                                              float x, float y, float bottom, float top) {
        if (bottom >= top || !geometry.placementCount()) return {};
        const auto hit = geometry.sweep({x, y, top}, {x, y, bottom}, 0.f, .71);
        if (!hit.hit || hit.startsOverlapping) return {};
        return top + static_cast<float>(hit.fraction) * (bottom - top);
    }

    static Tile tile(float x, float y) {
        return {static_cast<int>(std::floor(x / tileSize_)), static_cast<int>(std::floor(y / tileSize_))};
    }

    static bool crosses(const Bounds& rect, Position from, Position to) {
        float entry = 0.f, exit = 1.f;
        const auto axis = [&](float lower, float upper, float a, float b) {
            const float dx = b - a;
            if (std::abs(dx) < .001f) return lower <= a && a <= upper;
            const auto first = (lower - a) / dx, last = (upper - a) / dx;
            entry = (std::max)(entry, (std::min)(first, last));
            exit = (std::min)(exit, (std::max)(first, last));
            return entry <= exit;
        };
        return axis(rect.left, rect.right, from.x, to.x) &&
            axis(rect.bottom, rect.top, from.y, to.y);
    }

    static bool crossesObstacle(const BotObstacle& ob, Position from, Position to,
                                float xyPad, float zBottomOffset, float zTopOffset, bool sightRay) {
        if (sightRay && !ob.opaque) return false;
        const float ux = static_cast<float>(ob.ux) * 0.0001f;
        const float uy = static_cast<float>(ob.uy) * 0.0001f;
        const float cx = static_cast<float>(ob.cx);
        const float cy = static_cast<float>(ob.cy);
        const float hx = static_cast<float>(ob.hx) + xyPad;
        const float hy = static_cast<float>(ob.hy) + xyPad;
        const float fdx = from.x - cx, fdy = from.y - cy;
        const float tdx = to.x - cx, tdy = to.y - cy;
        const float fx = fdx * ux + fdy * uy, fy = -fdx * uy + fdy * ux;
        const float tx = tdx * ux + tdy * uy, ty = -tdx * uy + tdy * ux;
        float entry = 0.f, exit = 1.f;
        const auto slab = [&](float lo, float hi, float a, float b) {
            const float d = b - a;
            if (std::abs(d) < 0.001f) return lo <= a && a <= hi;
            const float t0 = (lo - a) / d, t1 = (hi - a) / d;
            entry = (std::max)(entry, (std::min)(t0, t1));
            exit = (std::min)(exit, (std::max)(t0, t1));
            return entry <= exit;
        };
        if (!slab(-hx, hx, fx, tx) || !slab(-hy, hy, fy, ty)) return false;
        if (sightRay) {
            return slab(static_cast<float>(ob.minZ), static_cast<float>(ob.maxZ), from.z, to.z);
        }
        const float z0 = from.z + (to.z - from.z) * entry;
        const float z1 = from.z + (to.z - from.z) * exit;
        const float bodyMinZ = (std::min)(z0, z1) + zBottomOffset;
        const float bodyMaxZ = (std::max)(z0, z1) + zTopOffset;
        return bodyMaxZ >= static_cast<float>(ob.minZ) && bodyMinZ <= static_cast<float>(ob.maxZ);
    }

    void addBuilding(Bounds box, float margin) {
        box.left -= margin;
        box.right += margin;
        box.bottom -= margin;
        box.top += margin;
        const auto from = tile(box.left, box.bottom), to = tile(box.right, box.top);
        for (int x = from.first; x <= to.first; ++x)
            for (int y = from.second; y <= to.second; ++y)
                index_[{x,y}].push_back(buildings_.size());
        buildings_.push_back(box);
    }

public:
    void setObstacles(const BotObstacle* data, std::size_t count) {
        obstacles_.clear();
        obstacleIndex_.clear();
        weaponPropCollision_ = {};
        preciseWeaponObstacles_.clear();
        if (!data || !count) return;
        obstacles_.assign(data, data + count);
        for (std::size_t i = 0; i < obstacles_.size(); ++i) {
            const auto& ob = obstacles_[i];
            const float ux = std::abs(static_cast<float>(ob.ux) * 0.0001f);
            const float uy = std::abs(static_cast<float>(ob.uy) * 0.0001f);
            const float ex = ux * static_cast<float>(ob.hx) + uy * static_cast<float>(ob.hy) + 64.f;
            const float ey = uy * static_cast<float>(ob.hx) + ux * static_cast<float>(ob.hy) + 64.f;
            const auto from = tile(static_cast<float>(ob.cx) - ex, static_cast<float>(ob.cy) - ey);
            const auto to = tile(static_cast<float>(ob.cx) + ex, static_cast<float>(ob.cy) + ey);
            for (int x = from.first; x <= to.first; ++x)
                for (int y = from.second; y <= to.second; ++y)
                    obstacleIndex_[{x, y}].push_back(static_cast<std::uint32_t>(i));
        }
    }

    void setBuildings(const std::vector<Bounds>& placedBuildings, const std::map<DoorKey, Door>& doors) {
        buildings_.clear();
        index_.clear();
        obstacles_.clear();
        obstacleIndex_.clear();
        throwableCollision_ = {};
        for (auto box : placedBuildings) addBuilding(box, 44.f);
        if (!placedBuildings.empty()) setObstacles(kErangelBotObstacles, kErangelBotObstacleCount);
        std::map<DoorKey, Bounds> groups;
        for (const auto& [key, door] : doors) {
            const auto separator = key.second.find("_door");
            const auto& p = door.location;
            const DoorKey building{key.first, key.second.substr(0, separator)};
            auto [entry, inserted] = groups.try_emplace(building, Bounds{p.x,p.y,p.x,p.y,0.f});
            if (!inserted) {
                auto& bounds = entry->second;
                bounds.left = (std::min)(bounds.left, p.x);
                bounds.bottom = (std::min)(bounds.bottom, p.y);
                bounds.right = (std::max)(bounds.right, p.x);
                bounds.top = (std::max)(bounds.top, p.y);
            }
        }
        for (const auto& [key, box] : groups) {
            const float margin = box.right == box.left && box.top == box.bottom ? 800.f : 500.f;
            addBuilding(box, margin);
        }
    }

    bool loadThrowableCollision(std::istream& input) {
        return throwableCollision_.load(input);
    }

    std::size_t throwableCollisionPlacements() const {
        return throwableCollision_.placementCount();
    }

    bool loadLootPropCollision(std::istream& input) {
        return lootPropCollision_.load(input);
    }

    // Optional narrowphase for selected static props. Coverage records identify
    // the exact legacy OBB table entries; unmatched props retain the old block.
    // This never changes AI visibility, navigation, or throwable collision.
    bool loadWeaponPropCollision(std::istream& input) {
        std::string header;
        if (!std::getline(input, header) || header != "OGBG_ERANGEL_W1") return false;
        std::uint32_t tableCount = 0, count = 0;
        if (!input.read(reinterpret_cast<char*>(&tableCount), sizeof(tableCount)) ||
            !input.read(reinterpret_cast<char*>(&count), sizeof(count)) ||
            tableCount != obstacles_.size() || !count || count > tableCount) return false;
        std::vector<bool> covered(tableCount, false);
        for (std::uint32_t n = 0; n < count; ++n) {
            std::array<std::int32_t, 10> record{};
            if (!input.read(reinterpret_cast<char*>(record.data()), sizeof(record)) ||
                record[0] < 0 || static_cast<std::size_t>(record[0]) >= obstacles_.size() ||
                covered[record[0]]) return false;
            const auto& ob = obstacles_[record[0]];
            const std::array<std::int32_t, 9> expected{{ob.cx, ob.cy, ob.minZ, ob.maxZ,
                ob.hx, ob.hy, ob.ux, ob.uy, ob.opaque}};
            if (!std::equal(expected.begin(), expected.end(), record.begin() + 1)) return false;
            covered[record[0]] = true;
        }
        ThrowableCollision parsed;
        if (!parsed.load(input) || parsed.placementCount() < count) return false;
        weaponPropCollision_ = std::move(parsed);
        preciseWeaponObstacles_ = std::move(covered);
        return true;
    }

    std::size_t weaponPropCollisionPlacements() const {
        return weaponPropCollision_.placementCount();
    }

    std::optional<float> walkableSurface(float x,float y,float bottom,float top) const {
        return surfaceHeight(throwableCollision_, x, y, bottom, top);
    }

    std::optional<float> enclosedWalkableFloor(Position center,float halfHeight,float radius) const {
        return throwableCollision_.enclosedWalkableFloor(center,halfHeight,radius);
    }

    std::optional<float> lootSurface(float x, float y, float bottom, float top) const {
        const auto floor = walkableSurface(x, y, bottom, top);
        const auto prop = surfaceHeight(lootPropCollision_, x, y, bottom, top);
        return prop && (!floor || *prop > *floor) ? prop : floor;
    }

    // Both positions are capsule feet in world space. Require the same slab
    // throughout so a real opening or change in roof height is traversable.
    std::optional<float> schoolRoofSupport(Position previous, Position current) const {
        const float travel = std::hypot(current.x - previous.x, current.y - previous.y);
        if (!inSchoolBuilding(current.x, current.y) ||
            !inSchoolBuilding(previous.x, previous.y) || travel > 330.f)
            return {};
        const auto roofAt = [this](Position p) {
            return walkableSurface(p.x, p.y, 550.f, 3000.f);
        };
        const auto first = roofAt(previous);
        // The previous sample can have a standing/crouching capsule offset
        // or be the first shallow penetration of the same roof.
        if (!first || previous.z < *first - 12.f || previous.z > *first + 32.f) return {};
        const auto last = roofAt(current);
        if (!last || std::abs(*last - *first) > 4.f) return {};

        // Consecutive sprint samples can straddle a skylight with both ends on
        // the same slab. Check the horizontal path before correcting the fall.
        for (float offset = 25.f; offset < travel; offset += 25.f) {
            const float fraction = offset / travel;
            const auto between = roofAt({previous.x + (current.x - previous.x) * fraction,
                                         previous.y + (current.y - previous.y) * fraction, 0.f});
            if (!between || std::abs(*between - *first) > 4.f) return {};
        }
        return last;
    }

    std::optional<float> crossedSchoolRoof(Position previous, Position current) const {
        if (current.z >= previous.z) return {};
        const auto roof = schoolRoofSupport(previous, current);
        if (!roof || current.z >= *roof - 4.f) return {};

        // A short move can cross a real opening and finish under the far lip.
        // Require the downward path itself to intersect the exterior slab.
        const auto first = walkableSurface(previous.x, previous.y, 550.f, 3000.f);
        if (!first) return {};
        previous.z = (std::max)(previous.z, *first + 2.f);
        const auto hit = throwableCollision_.sweep(previous, current, 0.f, .71);
        if (!hit.hit) return {};
        const double contactZ = previous.z + (current.z - previous.z) * hit.fraction;
        if (std::abs(contactZ - *roof) > 4.f) return {};
        return roof;
    }

    std::optional<float> placementSurface(const MapData& map, Position marker,
                                          float maxDrop, float maxRise) const {
        const float bottom = marker.z - maxDrop;
        const float top = marker.z + maxRise;
        auto floor = walkableSurface(marker.x, marker.y, bottom, top);
        const auto ground = map.botGroundHeight(marker.x, marker.y);
        if (ground && *ground >= bottom && *ground <= top && (!floor || *ground > *floor))
            floor = ground;
        return floor;
    }

    float roofHeight(float x, float y) const {
        float roof = 0.f;
        const auto found = index_.find(tile(x, y));
        if (found == index_.end()) return roof;
        for (const auto id : found->second) {
            const auto& box = buildings_[id];
            if (box.left <= x && x <= box.right && box.bottom <= y && y <= box.top)
                roof = (std::max)(roof, box.roof);
        }
        return roof;
    }

    bool clearsBuildings(Position from, Position to) const {
        const auto begin = tile((std::min)(from.x, to.x), (std::min)(from.y, to.y));
        const auto end = tile((std::max)(from.x, to.x), (std::max)(from.y, to.y));
        for (int x = begin.first; x <= end.first; ++x) {
            for (int y = begin.second; y <= end.second; ++y) {
                const auto found = index_.find({x,y});
                if (found == index_.end()) continue;
                for (const auto id : found->second)
                    if (crosses(buildings_[id], from, to)) return false;
            }
        }
        return true;
    }

    bool clearsObstacles(Position from, Position to, float xyPad = 34.f) const {
        if (obstacles_.empty()) return true;
        const auto begin = tile((std::min)(from.x, to.x) - xyPad, (std::min)(from.y, to.y) - xyPad);
        const auto end = tile((std::max)(from.x, to.x) + xyPad, (std::max)(from.y, to.y) + xyPad);
        for (int x = begin.first; x <= end.first; ++x) {
            for (int y = begin.second; y <= end.second; ++y) {
                const auto found = obstacleIndex_.find({x, y});
                if (found == obstacleIndex_.end()) continue;
                for (const auto id : found->second)
                    if (crossesObstacle(obstacles_[id], from, to, xyPad, -58.f, 78.f, false)) return false;
            }
        }
        return true;
    }

    bool clearsSightObstacles(Position from, Position to) const {
        if (obstacles_.empty()) return true;
        const auto begin = tile((std::min)(from.x, to.x), (std::min)(from.y, to.y));
        const auto end = tile((std::max)(from.x, to.x), (std::max)(from.y, to.y));
        for (int x = begin.first; x <= end.first; ++x) {
            for (int y = begin.second; y <= end.second; ++y) {
                const auto found = obstacleIndex_.find({x, y});
                if (found == obstacleIndex_.end()) continue;
                for (const auto id : found->second)
                    if (crossesObstacle(obstacles_[id], from, to, 0.f, 0.f, 0.f, true)) return false;
            }
        }
        return true;
    }

    training::collision::SphereTriangleHit sweepStructures(Position from, Position to, float radius) const {
        if (!throwableCollision_.placementCount()) return {};
        return throwableCollision_.sweep(from, to, radius);
    }

    training::collision::SphereTriangleHit sweepThrowable(const MapData& map, Position from, Position to,
                                                           float radius) const {
        using namespace training::collision;
        SphereTriangleHit closest;
        const auto firstHeight = map.botGroundHeight(from.x, from.y);
        const auto lastHeight = map.botGroundHeight(to.x, to.y);
        if (firstHeight && lastHeight) {
            const float a = from.z - (std::max)(kClientWaterlineZ, *firstHeight) - radius;
            const float b = to.z - (std::max)(kClientWaterlineZ, *lastHeight) - radius;
            if (a >= 0.f && b <= 0.f && a > b) closest = {true, false, a / (a - b), {0,0,1}};
        }

        if (throwableCollision_.placementCount()) {
            const auto hit = throwableCollision_.sweep(from, to, radius);
            if (hit.hit && (!closest.hit || hit.fraction < closest.fraction)) closest = hit;
            return closest;
        }

        const auto low = tile((std::min)(from.x,to.x)-radius, (std::min)(from.y,to.y)-radius);
        const auto high = tile((std::max)(from.x,to.x)+radius, (std::max)(from.y,to.y)+radius);
        const auto wall = [&](Position a, Position b, Position c, Position d) {
            for (const auto& triangle : {Triangle{a,b,c}, Triangle{a,c,d}}) {
                const auto hit = sweepSphereTriangle(from,to,radius,triangle);
                if (hit.hit && (!closest.hit || hit.fraction < closest.fraction)) closest = hit;
            }
        };
        for (int x = low.first; x <= high.first; ++x) for (int y = low.second; y <= high.second; ++y) {
            const auto cell = index_.find({x,y});
            if (cell == index_.end()) continue;
            for (const auto id : cell->second) {
                const auto& box = buildings_[id];
                if (!box.roof || !crosses(box,from,to)) continue;
                const auto ground = map.height((box.left + box.right)*.5f, (box.bottom + box.top)*.5f);
                if (!ground || box.roof <= *ground || (std::min)(from.z,to.z)-radius > box.roof) continue;
                const float l=box.left+44.f, r=box.right-44.f, b=box.bottom+44.f, t=box.top-44.f;
                const Position a0{l,b,*ground}, b0{r,b,*ground}, c0{r,t,*ground}, d0{l,t,*ground};
                const Position a1{l,b,box.roof}, b1{r,b,box.roof}, c1{r,t,box.roof}, d1{l,t,box.roof};
                wall(a0,b0,b1,a1);
                wall(b0,c0,c1,b1);
                wall(c0,d0,d1,c1);
                wall(d0,a0,a1,d1);
                wall(a1,b1,c1,d1);
            }
        }
        return closest;
    }

    bool visible(const MapData& map, Position from, Position to) const {
        return clearsSightObstacles(from, to) && visibleScene(map, from, to);
    }

    bool weaponVisible(const MapData& map, Position from, Position to) const {
        if (!weaponPropCollision_.placementCount()) return visible(map, from, to);
        const auto begin = tile((std::min)(from.x, to.x), (std::min)(from.y, to.y));
        const auto end = tile((std::max)(from.x, to.x), (std::max)(from.y, to.y));
        for (int x = begin.first; x <= end.first; ++x) {
            for (int y = begin.second; y <= end.second; ++y) {
                const auto found = obstacleIndex_.find({x, y});
                if (found == obstacleIndex_.end()) continue;
                for (const auto id : found->second) {
                    if (id < preciseWeaponObstacles_.size() && preciseWeaponObstacles_[id]) continue;
                    if (crossesObstacle(obstacles_[id], from, to, 0.f, 0.f, 0.f, true)) return false;
                }
            }
        }
        // Use full native placement bounds, including any shape outside the
        // shrunken AI OBB. A covered prop's body remains solid; its holes remain open.
        return !weaponPropCollision_.sweep(from, to, 0.f).hit && visibleScene(map, from, to);
    }

private:
    bool visibleScene(const MapData& map, Position from, Position to) const {
        if (throwableCollision_.placementCount()) {
            if (throwableCollision_.sweep(from,to,0.f).hit) return false;
        } else if (!clearsBuildings(from,to)) return false;
        const auto distance = std::hypot(from.x - to.x, from.y - to.y);
        const auto samples = (std::max)(2, static_cast<int>(std::ceil(distance / 650.f)));
        for (int i = 1; i < samples; ++i) {
            const auto fraction = static_cast<float>(i) / samples;
            const auto surface = map.botGroundHeight(from.x + (to.x - from.x)*fraction,
                                                     from.y + (to.y - from.y)*fraction);
            if (!surface || *surface + 28.f > from.z + (to.z - from.z)*fraction) return false;
        }
        return true;
    }
};

}

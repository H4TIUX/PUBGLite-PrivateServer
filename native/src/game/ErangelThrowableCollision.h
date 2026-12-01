#pragma once

#include "game/TrainingSphereSweep.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <istream>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ogbg::game::erangel {

class ThrowableCollision {
    using Vec3 = training::collision::Vec3;
    using Triangle = training::collision::Triangle;
    using Hit = training::collision::SphereTriangleHit;
    using Tile = std::pair<int, int>;
    using Basis = std::array<Vec3, 3>;

    static constexpr float kTileSize = 5000.f;
    static constexpr float kWorldExtent = 800000.f;
    static constexpr int kLastTile = static_cast<int>(kWorldExtent / kTileSize);

    static Vec3 minimum(Vec3 a, Vec3 b) {
        return {(std::min)(a.x, b.x), (std::min)(a.y, b.y), (std::min)(a.z, b.z)};
    }

    static Vec3 maximum(Vec3 a, Vec3 b) {
        return {(std::max)(a.x, b.x), (std::max)(a.y, b.y), (std::max)(a.z, b.z)};
    }

    struct Bounds {
        static constexpr float inf = std::numeric_limits<float>::infinity();
        Vec3 lo{inf, inf, inf}, hi{-inf, -inf, -inf};

        void include(Vec3 point) {
            lo = minimum(lo, point);
            hi = maximum(hi, point);
        }

        bool overlaps(const Bounds& other) const {
            return lo.x <= other.hi.x && other.lo.x <= hi.x &&
                   lo.y <= other.hi.y && other.lo.y <= hi.y &&
                   lo.z <= other.hi.z && other.lo.z <= hi.z;
        }
    };

    struct Node {
        Bounds bounds;
        std::uint32_t first = 0;
        std::uint32_t count = 0;
        std::uint32_t right = 0;
    };

    struct Mesh {
        std::vector<Triangle> faces;
        std::vector<Node> tree;
    };

    struct Placement {
        std::uint32_t mesh = 0;
        Vec3 position;
        Basis basis, inverse;
        Vec3 inverseScale;
        Bounds bounds;
        Tile firstTile;
    };

    std::vector<Mesh> meshes_;
    std::vector<Placement> placements_;
    std::map<Tile, std::vector<std::uint32_t>> index_;

    static Tile tile(float x, float y) {
        return {static_cast<int>(std::clamp(x / kTileSize, 0.f, float(kLastTile))),
                static_cast<int>(std::clamp(y / kTileSize, 0.f, float(kLastTile)))};
    }

    static Vec3 apply(const Basis& basis, Vec3 p) {
        return {basis[0].x * p.x + basis[0].y * p.y + basis[0].z * p.z,
                basis[1].x * p.x + basis[1].y * p.y + basis[1].z * p.z,
                basis[2].x * p.x + basis[2].y * p.y + basis[2].z * p.z};
    }

    static Vec3 worldPoint(const Placement& placement, Vec3 point) {
        const auto p = apply(placement.basis, point);
        return {p.x + placement.position.x, p.y + placement.position.y, p.z + placement.position.z};
    }

    static Vec3 localPoint(const Placement& placement, Vec3 point) {
        return apply(placement.inverse,
                     {point.x - placement.position.x, point.y - placement.position.y, point.z - placement.position.z});
    }

    static Bounds segmentBounds(Vec3 start, Vec3 end, Vec3 padding) {
        const auto lo = minimum(start, end), hi = maximum(start, end);
        return {{lo.x - padding.x, lo.y - padding.y, lo.z - padding.z},
                {hi.x + padding.x, hi.y + padding.y, hi.z + padding.z}};
    }

    static void buildTree(Mesh& mesh, std::uint32_t first, std::uint32_t last) {
        const auto at = mesh.tree.size();
        auto& node = mesh.tree.emplace_back();
        for (auto index = first; index < last; ++index) {
            const auto& face = mesh.faces[index];
            node.bounds.include(face.a);
            node.bounds.include(face.b);
            node.bounds.include(face.c);
        }
        constexpr std::uint32_t maxLeaf = 16;
        if (last - first <= maxLeaf) {
            node.first = first;
            node.count = last - first;
            return;
        }

        const auto& lo = node.bounds.lo;
        const auto& hi = node.bounds.hi;
        const std::array<float,3> dimensions{hi.x - lo.x, hi.y - lo.y, hi.z - lo.z};
        const auto axis = std::max_element(dimensions.begin(), dimensions.end()) - dimensions.begin();
        const auto coordinate = [axis](Vec3 p) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; };
        const auto centroid = [&](const Triangle& face) {
            return coordinate(face.a) + coordinate(face.b) + coordinate(face.c);
        };
        const auto middle = first + (last - first) / 2;
        std::nth_element(mesh.faces.begin() + first, mesh.faces.begin() + middle, mesh.faces.begin() + last,
                         [&](const Triangle& a, const Triangle& b) { return centroid(a) < centroid(b); });
        buildTree(mesh, first, middle);
        mesh.tree[at].right = static_cast<std::uint32_t>(mesh.tree.size());
        buildTree(mesh, middle, last);
    }

    bool indexPlacement(Placement& placement, std::uint32_t id) {
        using namespace training::collision::detail;
        const auto& rows = placement.basis;
        const auto x = cross(v(rows[1]), v(rows[2]));
        const auto y = cross(v(rows[2]), v(rows[0]));
        const auto z = cross(v(rows[0]), v(rows[1]));
        const auto determinant = dot(v(rows[0]), x);
        if (!std::isfinite(determinant) || std::abs(determinant) < 1e-8) return false;
        placement.inverse = {{{float(x.x / determinant), float(y.x / determinant), float(z.x / determinant)},
                              {float(x.y / determinant), float(y.y / determinant), float(z.y / determinant)},
                              {float(x.z / determinant), float(y.z / determinant), float(z.z / determinant)}}};
        const auto& inverse = placement.inverse;
        placement.inverseScale = {std::hypot(inverse[0].x, inverse[0].y, inverse[0].z),
                                  std::hypot(inverse[1].x, inverse[1].y, inverse[1].z),
                                  std::hypot(inverse[2].x, inverse[2].y, inverse[2].z)};
        if (!finite(v(placement.inverseScale))) return false;

        const auto& meshBounds = meshes_[placement.mesh].tree.front().bounds;
        for (float a : {meshBounds.lo.x, meshBounds.hi.x})
            for (float b : {meshBounds.lo.y, meshBounds.hi.y})
                for (float c : {meshBounds.lo.z, meshBounds.hi.z})
                    placement.bounds.include(worldPoint(placement, {a,b,c}));
        const auto& lo = placement.bounds.lo;
        const auto& hi = placement.bounds.hi;
        if (!finite(v(lo)) || !finite(v(hi)) || lo.x < -1.f || lo.y < -1.f ||
            hi.x > kWorldExtent + 1.f || hi.y > kWorldExtent + 1.f ||
            hi.x - lo.x > 20001.f || hi.y - lo.y > 20001.f) return false;
        placement.firstTile = tile(lo.x, lo.y);
        const auto end = tile(hi.x, hi.y);
        for (int a = placement.firstTile.first; a <= end.first; ++a)
            for (int b = placement.firstTile.second; b <= end.second; ++b)
                index_[{a,b}].push_back(id);
        return true;
    }

    static void sweepMesh(const Mesh& mesh, const Placement& placement, std::uint32_t index,
                          const Bounds& query, Vec3 start, Vec3 end, float radius,
                          double minimumNormalZ, Hit& best, Vec3* bestOriginalNormal=nullptr) {
        const auto& node = mesh.tree[index];
        if (!query.overlaps(node.bounds)) return;
        if (!node.count) {
            sweepMesh(mesh, placement, index + 1, query, start, end, radius, minimumNormalZ, best, bestOriginalNormal);
            sweepMesh(mesh, placement, node.right, query, start, end, radius, minimumNormalZ, best, bestOriginalNormal);
            return;
        }
        for (auto faceIndex = node.first; faceIndex < node.first + node.count; ++faceIndex) {
            const auto& face = mesh.faces[faceIndex];
            const Bounds faceBounds{minimum(face.a, minimum(face.b, face.c)), maximum(face.a, maximum(face.b, face.c))};
            if (!query.overlaps(faceBounds)) continue;
            const Triangle world{worldPoint(placement, face.a), worldPoint(placement, face.b), worldPoint(placement, face.c)};
            const auto hit = training::collision::sweepSphereTriangle(start, end, radius, world);
            if (hit.hit && hit.normal.z>=minimumNormalZ &&
                (!best.hit || hit.fraction < best.fraction)) {
                best = hit;
                if(bestOriginalNormal){
                    using namespace training::collision::detail;
                    const auto normal=unit(cross(sub(v(world.b),v(world.a)),sub(v(world.c),v(world.a))));
                    *bestOriginalNormal={static_cast<float>(normal.x),static_cast<float>(normal.y),static_cast<float>(normal.z)};
                }
            }
        }
    }

public:
    bool load(std::istream& input) {
        using namespace training::collision;
        ThrowableCollision loaded;
        std::string header;
        std::uint32_t meshes = 0, placements = 0;
        if (!std::getline(input, header) || header != "OGBG_ERANGEL_T1" ||
            !readU32(input, meshes) || meshes == 0 || meshes > 4096 ||
            !readU32(input, placements) || placements == 0 || placements > 20000) return false;
        loaded.meshes_.resize(meshes);
        std::uint32_t totalFaces = 0;
        for (auto& mesh : loaded.meshes_) {
            std::uint32_t count = 0;
            if (!readU32(input, count) || count == 0 || count > 1000000 - totalFaces) return false;
            totalFaces += count;
            mesh.faces.resize(count);
            for (auto& face : mesh.faces)
                if (!readVec(input, face.a) || !readVec(input, face.b) || !readVec(input, face.c)) return false;
            buildTree(mesh, 0, count);
        }
        loaded.placements_.resize(placements);
        for (std::uint32_t id = 0; id < placements; ++id) {
            auto& placement = loaded.placements_[id];
            if (!readU32(input, placement.mesh) || placement.mesh >= meshes || !readVec(input, placement.position))
                return false;
            for (auto& row : placement.basis)
                if (!readVec(input, row)) return false;
            if (!loaded.indexPlacement(placement, id)) return false;
        }
        if (input.peek() != std::char_traits<char>::eof()) return false;
        *this = std::move(loaded);
        return true;
    }

    std::size_t placementCount() const { return placements_.size(); }

    // Preserve only a real hollow architectural volume. A floor and overhead
    // ceiling must belong to the SAME placed mesh; an AABB or separate slabs
    // are never sufficient. Used solely to veto a below-terrain teleport.
    std::optional<float> enclosedWalkableFloor(Vec3 center,float halfHeight,float radius) const {
        using namespace training::collision::detail;
        if(!finite(v(center)) || !std::isfinite(halfHeight) || !std::isfinite(radius) ||
            radius<=0.f || halfHeight<radius || halfHeight>1000.f)return {};
        const float foot=center.z-halfHeight,head=center.z+halfHeight;
        const Bounds body{{center.x-radius,center.y-radius,foot},
                          {center.x+radius,center.y+radius,head}};
        const auto low=tile(body.lo.x,body.lo.y),high=tile(body.hi.x,body.hi.y);
        for(int x=low.first;x<=high.first;++x)for(int y=low.second;y<=high.second;++y){
            const auto cell=index_.find({x,y});if(cell==index_.end())continue;
            for(const auto id:cell->second){
                const auto& placed=placements_[id];
                if(x!=(std::max)(placed.firstTile.first,low.first) ||
                   y!=(std::max)(placed.firstTile.second,low.second) ||
                   !body.overlaps(placed.bounds))continue;
                // Bounds are broadphase only; every acceptance below is an
                // exact world-space sweep against original placed triangles.
                struct FirstSurface { Hit hit; Vec3 originalNormal{}; };
                const auto first=[&](Vec3 start,Vec3 end){
                    const auto& scale=placed.inverseScale;constexpr float pad=.125f;
                    const auto query=segmentBounds(localPoint(placed,start),localPoint(placed,end),
                        {scale.x*pad,scale.y*pad,scale.z*pad});
                    FirstSurface result;
                    // Keep the FIRST physical surface even when its winding is
                    // unsuitable. Never look through a solid boundary for a
                    // more distant correctly-facing floor or ceiling.
                    sweepMesh(meshes_[placed.mesh],placed,0,query,start,end,0.f,-1.,
                        result.hit,&result.originalNormal);
                    return result;
                };
                const Vec3 floorStart{center.x,center.y,foot+2.f},floorEnd{center.x,center.y,placed.bounds.lo.z-2.f};
                if(floorStart.z<=floorEnd.z)continue;
                const auto floor=first(floorStart,floorEnd);
                if(!floor.hit.hit || floor.hit.startsOverlapping ||
                    floor.hit.normal.z<.71f || floor.originalNormal.z<.71f)continue;
                const float floorZ=floorStart.z+(floorEnd.z-floorStart.z)*static_cast<float>(floor.hit.fraction);
                if(floorZ>foot+2.f)continue;
                const Vec3 roofStart{center.x,center.y,head-2.f},roofEnd{center.x,center.y,placed.bounds.hi.z+2.f};
                if(roofStart.z>=roofEnd.z)continue;
                const auto roof=first(roofStart,roofEnd);
                // Curved bunker ceilings may be sloped. Vertical sidewalls
                // cannot qualify as an overhead surface.
                if(!roof.hit.hit || roof.hit.startsOverlapping ||
                    roof.hit.normal.z>-.2f || roof.originalNormal.z>-.2f)continue;
                const float roofZ=roofStart.z+(roofEnd.z-roofStart.z)*static_cast<float>(roof.hit.fraction);
                if(roofZ<head-2.f || roofZ-floorZ<2.f*halfHeight-4.f)continue;
                const Vec3 bottom{center.x,center.y,foot+radius},top{center.x,center.y,head-radius};
                // A half-centimetre contact allowance avoids rejecting a stock
                // capsule resting flush against a wall; penetration still fails.
                if(sweep(bottom,top,(std::max)(0.f,radius-.5f),-1.).hit)continue;
                // A capsule fully inside a thick structural column may touch
                // no boundary. From real air, the first side surface faces the
                // ray origin; exiting a solid body gives the opposite winding.
                // Bound all four rays to this candidate placement, never the map.
                bool insideSolid=false;
                for(const Vec3 direction:std::array<Vec3,4>{{{1,0,0},{-1,0,0},{0,1,0},{0,-1,0}}}){
                    auto end=center;
                    if(direction.x)end.x=direction.x>0?placed.bounds.hi.x+2.f:placed.bounds.lo.x-2.f;
                    else end.y=direction.y>0?placed.bounds.hi.y+2.f:placed.bounds.lo.y-2.f;
                    Vec3 normal{};
                    const auto side=sweep(center,end,0.f,-1.,&normal);
                    if(side.hit && (side.startsOverlapping ||
                        normal.x*direction.x+normal.y*direction.y>1e-4f)){
                        insideSolid=true;break;
                    }
                }
                if(insideSolid)continue;
                return floorZ;
            }
        }
        return {};
    }


    Hit sweep(Vec3 start, Vec3 end, float radius, double minimumNormalZ=-1.,
              Vec3* originalNormal=nullptr) const {
        using namespace training::collision::detail;
        Hit best;if(originalNormal)*originalNormal={};
        if (!finite(v(start)) || !finite(v(end)) || !std::isfinite(radius) || radius < 0.f) return best;
        const float paddedRadius = radius + .125f;
        const auto query = segmentBounds(start, end, {paddedRadius, paddedRadius, paddedRadius});
        const auto low = tile(query.lo.x, query.lo.y), high = tile(query.hi.x, query.hi.y);
        for (int x = low.first; x <= high.first; ++x) for (int y = low.second; y <= high.second; ++y) {
            const auto cell = index_.find({x,y});
            if (cell == index_.end()) continue;
            for (const auto id : cell->second) {
                const auto& placed = placements_[id];
                // Each placement is indexed in all tiles it overlaps. Use the first
                // tile it shares with this query so a boundary crossing tests it once.
                if (x != (std::max)(placed.firstTile.first, low.first) ||
                    y != (std::max)(placed.firstTile.second, low.second) ||
                    !query.overlaps(placed.bounds)) continue;
                const auto& scale = placed.inverseScale;
                const auto localQuery = segmentBounds(localPoint(placed, start), localPoint(placed, end),
                                                      {scale.x * paddedRadius, scale.y * paddedRadius, scale.z * paddedRadius});
                sweepMesh(meshes_[placed.mesh], placed, 0, localQuery, start, end, radius, minimumNormalZ, best, originalNormal);
            }
        }
        return best;
    }
};

}

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

#include "game/TrainingStaticCollision.h"

namespace ogbg::game::erangel {

// The apron is above the landscape and is built from instanced road meshes.
inline std::optional<float> preparationRunwayHeight(float x,float y) {
    using Vertex=std::array<double,3>;
    static constexpr std::array<std::array<Vertex,3>,72> triangles{{
#include "game/ErangelPreparationRunway.inc"
    }};
    std::optional<double> highest;
    for (const auto& [a,b,c] : triangles) {
        if (x < (std::min)({a[0],b[0],c[0]}) || x > (std::max)({a[0],b[0],c[0]}) ||
            y < (std::min)({a[1],b[1],c[1]}) || y > (std::max)({a[1],b[1],c[1]})) continue;
        const double abX=b[0]-a[0], abY=b[1]-a[1], abZ=b[2]-a[2];
        const double acX=c[0]-a[0], acY=c[1]-a[1], acZ=c[2]-a[2];
        const double crossZ=abX*acY-abY*acX;
        if (std::abs(crossZ)<1.e-4 || std::abs(crossZ)<.71*
            std::hypot(abY*acZ-abZ*acY,abZ*acX-abX*acZ,crossZ)) continue;
        const double u=((x-a[0])*acY-(y-a[1])*acX)/crossZ;
        const double v=(abX*(y-a[1])-abY*(x-a[0]))/crossZ;
        if ((std::min)({u,v,1.-u-v}) < -1.e-4) continue;
        const double z=a[2]+u*abZ+v*acZ;
        if (!highest || z>*highest) highest=z;
    }
    if (!highest) return {};
    return static_cast<float>(*highest);
}

// Shooting range signboard panels used for cover. Distances are in centimetres
// in the board row's local axes. Keep the gaps traversable.
struct PreparationCover {
    using Position = training::collision::Vec3;
    static constexpr float x = 797914.94f;
    static constexpr float y = 14770.89f;
    static constexpr float cosine = .5424033f;
    static constexpr float sine = .8401183f;
    static constexpr std::array<std::array<float,2>,8> panels{{
        {-1630.9f,-1395.8f}, {-1267.8f,-1032.7f}, {-885.4f,-650.2f}, {-471.5f,-236.4f},
        {-39.f,196.2f}, {414.9f,650.f}, {872.1f,1107.2f}, {1450.7f,1685.8f}
    }};

    static Position local(Position point) {
        const float dx = point.x-x, dy = point.y-y;
        return {cosine*dx+sine*dy, -sine*dx+cosine*dy,point.z};
    }

    static Position world(float along, float across) {
        return {x+cosine*along-sine*across,y+sine*along+cosine*across,0.f};
    }

    static bool clear(Position from, Position to, float radius = 0.f) {
        from = local(from);
        to = local(to);
        if ((std::min)(from.y,to.y) > 9.f+radius || (std::max)(from.y,to.y) < -radius) return true;
        for (const auto& panel : panels) {
            const std::array low{panel[0]-radius,-radius,530.8f-radius};
            const std::array high{panel[1]+radius,9.f+radius,654.f+radius};
            const float start[]{from.x,from.y,from.z}, finish[]{to.x,to.y,to.z};
            float enter = 0.f, leave = 1.f;
            for (int axis = 0; axis < 3 && enter <= leave; ++axis) {
                const float delta = finish[axis]-start[axis];
                if (std::abs(delta)<.001f) {
                    if (start[axis]<low[axis] || start[axis]>high[axis]) enter = 2.f;
                    continue;
                }
                const float a = (low[axis]-start[axis])/delta, b = (high[axis]-start[axis])/delta;
                const float first = (std::min)(a,b), last = (std::max)(a,b);
                enter = (std::max)(enter,first);
                leave = (std::min)(leave,last);
            }
            if (enter <= leave) return false;
        }
        return true;
    }

    static float nearestGap(float along) {
        float best = panels.front()[0]-135.f;
        for (std::size_t i = 1; i < panels.size(); ++i) {
            const float gap = (panels[i-1][1]+panels[i][0])*.5f;
            if (std::abs(along-gap) < std::abs(along-best)) best = gap;
        }
        const float end = panels.back()[1]+135.f;
        return std::abs(along-end) < std::abs(along-best) ? end : best;
    }
};

}

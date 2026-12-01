#pragma once

#include <cstdlib>
#include <fstream>

#include "game/TrainingCapsuleCollision.h"
#include "game/TrainingHeightfield.h"
#include "game/TrainingTriangleCollision.h"

namespace ogbg::game::training::collision {

inline bool loadSceneFixtures(const char* terrainFile, Heightfield& terrain,
                              TriangleFixture& simple, CapsuleFixture& capsules,
                              TriangleFixture& complex, bool& partialWorld, bool& complexLoaded) {
    constexpr std::array<unsigned char, 32> clientHash{
        0xf2,0xea,0x19,0x40,0x95,0xb4,0x79,0x89,0xe2,0x68,0x59,0xce,0xa1,0x2b,0x43,0x42,
        0xfa,0xe7,0x4e,0x98,0x6e,0x23,0xa9,0x1d,0xc4,0x08,0xc0,0x29,0x9a,0xc6,0x1a,0x69
    };
    partialWorld = false;
    complexLoaded = false;
    if (const char* bodieSimple = std::getenv("LITE_CPP_BODIE_SIMPLE_COLLISION")) {
        const auto* bodieComplex = std::getenv("LITE_CPP_BODIE_COMPLEX_COLLISION");
        const auto* bodieTerrain = std::getenv("LITE_CPP_BODIE_HEIGHTFIELD");
        if (!bodieComplex || !bodieTerrain) return false;
        std::ifstream ground(bodieTerrain, std::ios::binary);
        std::ifstream simpleInput(bodieSimple, std::ios::binary), complexInput(bodieComplex, std::ios::binary);
        complexLoaded = complexInput && complex.load(complexInput, clientHash);
        partialWorld = ground && terrain.load(ground, clientHash) &&
            complexLoaded && simpleInput && simple.load(simpleInput, clientHash);
        return partialWorld;
    }
    if (!terrainFile || !*terrainFile) return false;
    std::ifstream input(terrainFile, std::ios::binary);
    bool valid = input && terrain.load(input, clientHash);
    const char* triangleFile = std::getenv("LITE_CPP_TEST_GRENADE_SIM_TRIANGLES");
    const char* capsuleFile = std::getenv("LITE_CPP_TEST_GRENADE_SIM_CAPSULES");
    if (triangleFile || capsuleFile) {
        if (!triangleFile || !capsuleFile) valid = false;
        else {
            std::ifstream triangles(triangleFile, std::ios::binary), capsuleInput(capsuleFile, std::ios::binary);
            partialWorld = triangles && capsuleInput &&
                simple.load(triangles, clientHash) && capsules.load(capsuleInput, clientHash) &&
                simple.sourceHash == capsules.sourceHash;
            valid = valid && partialWorld;
        }
    }
    if (const char* complexFile = std::getenv("LITE_CPP_TEST_GRENADE_SIM_COMPLEX")) {
        std::ifstream complexInput(complexFile, std::ios::binary);
        complexLoaded = complexInput && complex.load(complexInput, clientHash);
        valid = valid && complexLoaded && partialWorld;
    }
    return valid;
}

inline SphereTriangleHit sweepScene(Vec3 a, Vec3 b, float radius, bool visibility,
                                    const Heightfield& terrain, const TriangleFixture* simple,
                                    const CapsuleFixture* capsules, const TriangleFixture* complex,
                                    const char** hitSource = nullptr) {
    auto best = terrain.sweep(a, b, radius);
    const char* source = best.hit ? "terrain" : "none";
    std::array<unsigned char, 32> responses{
        2,2,2,0,0,2,2,1,0,0,0,0,0,0,0,0,2,2,0,0,0,0,2,2,0,0,0,0,2,0,0,0
    };
    if (visibility) responses.fill(2);
    const unsigned channel = visibility ? 3 : 30;
    const auto consider = [&](SphereTriangleHit hit, const char* name) {
        if (!hit.hit || (best.hit && hit.fraction >= best.fraction)) return;
        best = hit;
        source = name;
    };
    if (simple) consider(simple->sweep(a, b, radius, channel, responses), "triangle");
    if (complex) consider(complex->sweep(a, b, radius, channel, responses), "complex");
    if (capsules) consider(capsules->sweep(a, b, radius, channel, responses), "capsule");
    if (hitSource) *hitSource = source;
    return best;
}

} // namespace ogbg::game::training::collision

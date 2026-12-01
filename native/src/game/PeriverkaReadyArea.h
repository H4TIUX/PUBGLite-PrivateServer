#pragma once
namespace ogbg::game::ffa {
struct ReadySpawn {float x,y,z,yaw,pitch;};
// Face the south side of the original equipment tables from about 3.7 m away.
// Separate seats prevent the two local players from overlapping on arrival.
inline ReadySpawn readySpawn(unsigned seat){
    return {39750.f+300.f*(seat%4),48150.f-250.f*(seat/4),232.f,90.f,-8.f};
}
inline ReadySpawn lateReadySpawn(unsigned seat){
    return {39750.f+300.f*(seat%4),48875.f,232.f,270.f,-8.f};
}
}

#pragma once
#include <cmath>
#include <cstdlib>
namespace ogbg::watch {
struct AimTargetConfig {
    float rangeCm=120000.f,coneDegrees=10.f;
    unsigned intervalMs=250,maxTargets=3,raysPerTick=12,tickBudgetMs=2;
    static AimTargetConfig environment(){
        AimTargetConfig c;
        const auto real=[](const char* key,float current,float low,float high){
            const auto* value=std::getenv(key);if(!value)return current;
            char* end=nullptr;const float n=std::strtof(value,&end);
            return end!=value&&!*end&&std::isfinite(n)&&n>=low&&n<=high?n:current;
        };
        c.rangeCm=100.f*real("LITE_CPP_PLAYER_WATCH_AIM_RANGE_M",1200.f,50.f,2000.f);
        c.coneDegrees=real("LITE_CPP_PLAYER_WATCH_AIM_CONE_DEG",10.f,1.f,30.f);
        c.raysPerTick=static_cast<unsigned>(real("LITE_CPP_PLAYER_WATCH_AIM_RAYS_PER_TICK",12.f,1.f,24.f));
        c.tickBudgetMs=static_cast<unsigned>(real("LITE_CPP_PLAYER_WATCH_AIM_BUDGET_MS",2.f,1.f,5.f));
        return c;
    }
};
}

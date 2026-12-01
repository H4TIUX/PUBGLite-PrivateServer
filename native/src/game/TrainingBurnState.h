#pragma once

#include "TrainingMolotovDefaults.h"
#include <chrono>

namespace ogbg::game::training {
// The installed burn buff applies one immediate damage pulse and then ticks
// once a second for ten seconds. Reapplication replaces its expiry while an
// already scheduled tick remains due, as observed on the graphical host.
class TrainingBurnState {
public:
    using Clock=std::chrono::steady_clock;
    using Time=Clock::time_point;
    void apply(Time now){
        if(!active_||now>=expires_)next_=now+interval();
        expires_=now+duration();active_=true;
    }
    int takeDue(Time now){
        if(!active_)return 0;
        int due=0;
        while(next_<expires_&&next_<=now){++due;next_+=interval();}
        if(now>=expires_)active_=false;
        return due;
    }
    bool active()const{return active_;}
private:
    static Clock::duration interval(){return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(kMolotovBurnInterval));}
    static Clock::duration duration(){return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(kMolotovBurnDuration));}
    bool active_=false;Time expires_{},next_{};
};
}

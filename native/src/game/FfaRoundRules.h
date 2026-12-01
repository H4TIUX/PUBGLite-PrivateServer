#pragma once

namespace ogbg::game::ffa {
struct RoundRules {
    unsigned warmupSeconds=90,playSeconds=600;
    int killLimit=20;
    bool shouldFinish(unsigned seconds,int highestKills)const{
        return seconds>=warmupSeconds&&
            (seconds-warmupSeconds>=playSeconds||highestKills>=killLimit);
    }
};
}

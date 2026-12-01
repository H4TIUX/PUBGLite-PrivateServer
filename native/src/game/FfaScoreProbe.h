#pragma once
#include <string>
#include <vector>
namespace ogbg::game {
enum class FfaScoreResult { None, Winner, Draw, Defeat };

struct FfaScoreProbeRow {
    int id=0,kills=0,deaths=0;
    std::string name;
    FfaScoreResult result=FfaScoreResult::None;
    unsigned team=0;
    int assists=0;

    bool operator==(const FfaScoreProbeRow& other)const{
        return id==other.id&&kills==other.kills&&deaths==other.deaths&&name==other.name&&
               result==other.result&&team==other.team&&assists==other.assists;
    }
};

inline bool ffaScoreRanksBefore(const FfaScoreProbeRow& left,const FfaScoreProbeRow& right){
    if(left.kills!=right.kills)return left.kills>right.kills;
    if(left.deaths!=right.deaths)return left.deaths<right.deaths;
    return left.id<right.id;
}
}

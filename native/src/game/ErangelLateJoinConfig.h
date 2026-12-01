#pragma once
#include <charconv>
#include <istream>
#include <string>
#include <string_view>
namespace ogbg::game::erangel {
struct LateJoinConfig {
    unsigned lastZonePhase=3;
    unsigned flightIntervalSeconds=120;
};
inline bool lateJoinNumber(std::string_view value,unsigned min,unsigned max,unsigned& result) {
    unsigned parsed=0;
    const auto end=value.data()+value.size();
    const auto decoded=std::from_chars(value.data(),end,parsed);
    if(decoded.ec!=std::errc{} || decoded.ptr!=end || parsed<min || parsed>max) return false;
    result=parsed;
    return true;
}
inline bool readLateJoinConfig(std::istream& input,LateJoinConfig& result) {
    auto parsed=result;
    auto trim=[](std::string_view value) {
        const auto first=value.find_first_not_of(" \t\r");
        if(first==std::string_view::npos) return std::string_view{};
        return value.substr(first,value.find_last_not_of(" \t\r")-first+1);
    };
    bool sawWave=false,sawInterval=false;
    std::string line;
    bool firstLine=true;
    while(std::getline(input,line)) {
        if(firstLine && line.compare(0,3,"\xEF\xBB\xBF")==0) line.erase(0,3);
        firstLine=false;
        const auto value=trim(line);
        if(value.empty()||value.front()=='#')continue;
        const auto eq=value.find('=');
        if(eq==std::string_view::npos)return false;
        const auto key=trim(value.substr(0,eq)), number=trim(value.substr(eq+1));
        if(key=="LastZonePhase" && !sawWave) {
            if(!lateJoinNumber(number,0,9,parsed.lastZonePhase))return false;
            sawWave=true;
        } else if(key=="FlightIntervalSeconds" && !sawInterval) {
            if(!lateJoinNumber(number,19,3600,parsed.flightIntervalSeconds))return false;
            sawInterval=true;
        } else return false;
    }
    if(input.bad())return false;
    result=parsed;
    return true;
}
}

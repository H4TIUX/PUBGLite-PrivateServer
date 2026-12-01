#pragma once
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <map>
#include <optional>
#include <limits>
#include "game/PeriverkaRandomItemData.h"
#include "game/TrainingItemDefinitions.h"

namespace ogbg::game::ffa {
// Match-owned drops. Callers serialize access with the match lock.
class SharedDrops {
public:
    struct Drop {std::size_t id; std::uint64_t generation; int itemId,quantity; float x,y,z,durability;int magazine=-1,fireMode=-1;std::uint16_t yaw=0;};
    std::optional<Drop> add(int itemId,int count,float x,float y,float z,float durability=-1.f,int magazine=-1,int fireMode=-1,std::uint16_t yaw=0){
        const auto* def=training::itemDefinition(itemId);
        if(!def||(def->type!=1&&def->type!=2&&def->type!=3&&def->type!=4&&def->type!=5&&def->type!=6)||count<=0||
           !std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)||!std::isfinite(durability)||durability< -1.f||
           next_==(std::numeric_limits<std::size_t>::max)())return {};
        if(def->type==1&&(count!=1||magazine<0||magazine>1000||(fireMode!=1&&fireMode!=2&&fireMode!=4)))return {};
        Drop drop{next_++,1,itemId,count,x,y,z,durability,magazine,fireMode,yaw};drops_.emplace(drop.id,drop);return drop;
    }
    template<class Grant> bool claimIf(std::size_t id,std::uint64_t generation,int count,Grant grant){
        auto it=drops_.find(id);
        if(it==drops_.end()||it->second.generation!=generation||count<=0||count>it->second.quantity)return false;
        if(!grant())return false;
        it->second.quantity-=count;
        if(!it->second.quantity)drops_.erase(it);
        return true;
    }
    const Drop* get(std::size_t id)const{auto it=drops_.find(id);return it==drops_.end()?nullptr:&it->second;}
    const std::map<std::size_t,Drop>& entries()const{return drops_;}
    void reset(){drops_.clear();next_=kPeriverkaRandomSpawners.size();}
private:
    std::size_t next_=kPeriverkaRandomSpawners.size();
    std::map<std::size_t,Drop> drops_;
};
}

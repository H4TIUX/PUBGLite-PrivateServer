#pragma once

#include "game/PeriverkaRandomItemData.h"
#include "game/FfaItemNotifyWire.h"
#include "game/FfaClockWire.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

namespace ogbg::game::ffa {

// Shared state for the opt-in map-item experiment. The original randomization
// and cooldown rules still need category-by-category gameplay verification.
class RandomLootProbe {
public:
    struct Event {std::size_t spawner;std::uint64_t generation;int itemId;int quantity;};

    explicit RandomLootProbe(std::uint32_t seed,bool roofRewards=false) : roofRewards_(roofRewards),rng_(seed) {
        for (std::size_t i=0;i<slots_.size();++i)
            slots_[i].readyAt=kPeriverkaRandomSpawners[i].firstDelay;
    }

    std::vector<Event> advance(double elapsed) {
        std::vector<Event> events;
        if (!std::isfinite(elapsed) || elapsed<lastTime_) return events;
        lastTime_=elapsed;
        for (std::size_t i=0;i<slots_.size();++i) {
            auto& state=slots_[i];
            if (state.itemId || elapsed < state.readyAt) continue;
            std::vector<const RandomItemRow*> candidates;
            std::vector<double> weights;
            for (const auto& row:kRandomItemTable) {
                if (row.mode==2 && row.group==kPeriverkaRandomSpawners[i].group && resolvedItem(row)>0 && row.weight>0) {
                    candidates.push_back(&row);weights.push_back(row.weight);
                }
            }
            // Original blueprint-only roof rows resolve to their weapon definitions.
            if (candidates.empty()) continue;
            std::discrete_distribution<std::size_t> select(weights.begin(),weights.end());
            state.itemId=resolvedItem(*candidates[select(rng_)]);
            state.quantity=state.itemId==304001?10:(state.itemId>=301001&&state.itemId<=305001?30:1);
            events.push_back({i,++state.generation,state.itemId,state.quantity});
        }
        return events;
    }

    bool claim(std::size_t spawner,std::uint64_t generation,double elapsed,int quantity) {
        return claimIf(spawner,generation,elapsed,quantity,[] {return true;});
    }

    // The caller must serialize access to this model. A failed inventory
    // update leaves the shared loot intact for this and all other clients.
    template<class Grant>
    bool claimIf(std::size_t spawner,std::uint64_t generation,double elapsed,int quantity,Grant grant) {
        if (spawner>=slots_.size() || !std::isfinite(elapsed) || elapsed<lastTime_) return false;
        auto& state=slots_[spawner];
        if (!state.itemId || state.generation!=generation || elapsed<state.readyAt || quantity<=0 || quantity>state.quantity) return false;
        if (!grant()) return false;
        lastTime_=elapsed;
        state.quantity-=quantity;
        if (!state.quantity) {
            state.itemId=0;
            state.readyAt=elapsed+kPeriverkaRandomSpawners[spawner].cooldown;
        }
        return true;
    }

    std::optional<Event> current(std::size_t spawner) const {
        if (spawner>=slots_.size() || !slots_[spawner].itemId) return std::nullopt;
        const auto& state=slots_[spawner];
        return Event{spawner,state.generation,state.itemId,state.quantity};
    }

    bool isRooftopReward(std::size_t spawner) const {
        if(!roofRewards_||spawner>=slots_.size())return false;
        const auto& point=kPeriverkaRandomSpawners[spawner];
        return point.notify&&(point.group==5||point.group==6);
    }

    ItemNotices notices(double elapsed,float clockOrigin=1.f)const{
        ItemNotices result;
        if(!roofRewards_||!std::isfinite(elapsed)||elapsed<0)return result;
        for(std::size_t i=0;i<slots_.size();++i){
            if(!isRooftopReward(i))continue;
            const auto& p=kPeriverkaRandomSpawners[i];const auto& s=slots_[i];
            const int item=p.group==5?101005:101006;
            const auto deadline=static_cast<float>(clockOrigin+s.readyAt);
            if(s.itemId)result.spawned.push_back({s.itemId,deadline,true});
            else if(elapsed>=s.readyAt-p.notice&&elapsed<s.readyAt)
                result.ready={item,deadline+kDisplaySecondGuard,true};
        }
        return result;
    }

private:
    int resolvedItem(const RandomItemRow& row)const{
        if(row.itemId>0)return row.itemId;
        // Read-only RandomItemTable ItemBP paths: BP_Rifle_Groza_Wrapper_LPC_C
        // and BP_Rifle_AUG_Wrapper_LPC_C; stock weapon IDs 101005 and 101006.
        return roofRewards_&&row.mode==2?(row.group==5?101005:row.group==6?101006:0):0;
    }
    bool roofRewards_=false;
    struct Slot {int itemId=0,quantity=0;std::uint64_t generation=0;double readyAt=0;};
    std::array<Slot,kPeriverkaRandomSpawners.size()> slots_{};
    double lastTime_=0;
    std::mt19937 rng_;
};
} // namespace ogbg::game::ffa

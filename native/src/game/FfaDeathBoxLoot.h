#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "game/InventoryWire.h"
#include "game/TrainingItemDefinitions.h"

namespace ogbg::game::ffa {
struct DeathBoxItem {
    int itemId=0;
    int count=0;
    float durability=-1.f;
    int magazine=-1;
    int fireMode=-1;
};

struct DeathBoxLoot {
    std::vector<DeathBoxItem> items;
    std::uint32_t revision=1;
    std::string ownerName;
    bool supplyDrop = false;

    template<class Grant>
    bool take(int entry,int count,Grant grant) {
        if(entry<=0||static_cast<std::size_t>(entry)>items.size())return false;
        auto& item=items[static_cast<std::size_t>(entry-1)];
        const int requested=count?count:item.count;
        if(requested<=0||requested>item.count||!grant(item,requested))return false;
        item.count-=requested;
        ++revision;
        return true;
    }
};

struct DeathBoxEntry {
    std::uint16_t index;
    const DeathBoxItem* item;
};

inline inventory::ItemId deathBoxItemId(std::uint32_t actor,const DeathBoxEntry& entry) {
    inventory::ItemId id;
    id.type=training::itemDefinition(entry.item->itemId)->type;
    id.specific=entry.item->itemId;
    id.instance=(std::uint64_t(actor)<<32)|entry.index;
    return id;
}

inline void writeDeathBoxLoot(net::BitWriter& writer,std::uint32_t actor,
                              const std::vector<DeathBoxEntry>& visible,std::size_t first,std::size_t end){
    // PickUpListWrapperActor.PickUpDataList follows the wrapper's 31 inherited
    // handles. Each PickUpItemData has data, count, item ID and instance ID.
    writer.writeBit(0);
    writer.writeIntPacked(32);
    inventory::u16(writer,static_cast<std::uint16_t>(visible.size()));
    for(std::size_t index=first;index<end;++index){
        constexpr std::uint32_t fields=9;
        const auto handle=static_cast<std::uint32_t>(index)*fields;
        const auto& entry=visible[index];
        const auto& item=*entry.item;
        writer.writeIntPacked(handle+1);
        inventory::u16(writer,item.durability>=0.f?1:0);
        if(item.durability>=0.f){
            writer.writeIntPacked(1);writer.writeFloat(item.durability);
            writer.writeIntPacked(2);inventory::name(writer,"RemainingDuability");
            writer.writeIntPacked(3);writer.writeString("");
        }
        writer.writeIntPacked(0);
        writer.writeIntPacked(handle+2);writer.writeInt32(item.count);
        const auto id=deathBoxItemId(actor,entry);
        for(unsigned field=0;field<6;++field){
            writer.writeIntPacked(handle+3+field);
            inventory::idField(writer,id,field);
        }
        writer.writeIntPacked(handle+9);writer.writeInt32(entry.index);
    }
    writer.writeIntPacked(0);
    writer.writeIntPacked(0);
}

inline void writeDeathBoxSnapshot(net::BitWriter& writer,std::uint32_t actor,
                                  const std::vector<DeathBoxEntry>& entries) {
    writer.writeBit(!entries.empty());
    if (entries.empty()) return;
    inventory::u16(writer,static_cast<std::uint16_t>(entries.size()));
    for (const auto& entry:entries) {
        const auto& item=*entry.item;
        inventory::u16(writer,item.durability>=0.f?1:0);
        if (item.durability>=0.f) {
            writer.writeFloat(item.durability);
            inventory::name(writer,"RemainingDuability");
            writer.writeString("");
        }
        writer.writeInt32(item.count);
        const auto id=deathBoxItemId(actor,entry);
        for (int field=0;field<6;++field) inventory::idField(writer,id,field);
        writer.writeInt32(entry.index);
    }
}
}

#pragma once

#include "game/ErangelGroundLoot.h"
#include "game/EquipmentDurability.h"
#include "game/FfaDeathBoxLoot.h"
#include "game/TrainingRifles.h"

#include <algorithm>
#include <array>
#include <map>
#include <random>

namespace ogbg::game::erangel {

// The two primary slots and the sidearm keep their identity when a bot switches weapons.
struct BotLoadout {
    enum Slot { Close, Long, Sidearm };
    struct Gun {
        int item = 0;
        int magazine = 0;
        int mode = 1;
    };
    struct Gear {
        int item = 0;
        float durability = -1.f;
    };
    std::array<Gun,3> guns{};
    std::array<Gear,3> gear{}; // Backpack, helmet, vest, in the client's equipment-slot order.
    std::map<int,int> ammunition;
    Slot active = Close;
    bool landingKitIssued = false;

    static Slot slotFor(int item) {
        const int type = item / 1000;
        if (type == 106) return Sidearm;
        return type == 103 || type == 107 ? Long : Close;
    }
    const Gun& held() const { return guns[active]; }
    Gun& held() { return guns[active]; }
    int reserveFor(int ammoId) const {
        const auto it = ammunition.find(ammoId);
        return it == ammunition.end() ? 0 : it->second;
    }
    static int gearIndex(int item) {
        const int index = item / 1000 - 501;
        return index >= 0 && index < 3 && item % 1000 >= 1 && item % 1000 <= 3 ? index : -1;
    }
    void wear(int item, float durability) {
        const int index = gearIndex(item);
        if (index < 0) return;
        if (index && durability < 0.f) durability = static_cast<float>(training::equipmentMaxDurability(item));
        gear[index] = {item,durability};
    }
    bool needs(const BattleRoyaleRound::Loot& loot) const {
        const int index = gearIndex(loot.item);
        if (index >= 0)
            return loot.item > gear[index].item && (!index || loot.durability != 0.f);
        if (const auto* spec = training::rifle(loot.item)) {
            if (!spec->ammoId || guns[slotFor(loot.item)].item) return false;
            int clip = loot.magazine, mode = loot.fireMode;
            return training::resolveGroundWeaponState(spec,clip,mode);
        }
        if (loot.item / 100000 != 3) return false;
        for (const auto& gun : guns) {
            const auto* spec = training::rifle(gun.item);
            if (spec && loot.item == spec->ammoId && reserveFor(loot.item) < spec->capacity*2) return true;
        }
        return false;
    }
    bool collect(const BattleRoyaleRound::Loot& loot) {
        if (!needs(loot)) return false;
        if (gearIndex(loot.item) >= 0) {
            wear(loot.item,loot.durability);
        } else if (const auto* spec = training::rifle(loot.item)) {
            const Slot slot = slotFor(loot.item);
            int clip = loot.magazine, mode = loot.fireMode;
            if (!training::resolveGroundWeaponState(spec,clip,mode)) return false;
            if (!held().item) active = slot;
            guns[slot] = {loot.item,clip,mode};
        } else {
            ammunition[loot.item] += loot.quantity;
        }
        return true;
    }
    void completeLandingKit(std::mt19937& random) {
        if (landingKitIssued) return;
        const auto supply = [&](Slot slot) {
            auto& gun = guns[slot];
            if (!gun.item) {
                const auto id = slot == Long ? drawLootItem(kLongGuns,random) :
                    std::bernoulli_distribution(.5)(random) ? drawLootItem(kSubmachineGuns,random) :
                    drawLootItem(kAssaultRifles,random);
                const auto* spec = training::rifle(id);
                gun = {id,spec->capacity,training::initialFireMode(training::defaultFireModes(id))};
            }
            const auto* spec = training::rifle(gun.item);
            auto& reserve = ammunition[spec->ammoId];
            if (reserve == 0) reserve = spec->capacity*2;
        };
        supply(Close);
        supply(Long);
        for (int i=0; i<3; ++i)
            if (!gear[i].item) wear(501001+i*1000,-1.f);
        landingKitIssued = true;
    }
    Slot selectFor(float distance) const {
        Slot preferred = distance >= 5500.f ? Long : distance < 4000.f ? Close : active;
        // A loaded alternate takes priority over reloading in the open.
        for (auto slot : {preferred,active,Close,Long,Sidearm})
            if (guns[slot].magazine > 0) return slot;
        for (auto slot : {preferred,active,Close,Long,Sidearm}) {
            const auto* spec = training::rifle(guns[slot].item);
            if (spec && reserveFor(spec->ammoId) > 0) return slot;
        }
        return active;
    }
    void appendTo(ffa::DeathBoxLoot& box) const {
        for (const auto& gun : guns)
            if (gun.item) box.items.push_back({gun.item,1,-1.f,gun.magazine,gun.mode});
        for (const auto& [item,count] : ammunition)
            if (count > 0) box.items.push_back({item,count});
        for (const auto& piece : gear)
            if (piece.item) box.items.push_back({piece.item,1,piece.durability});
    }
};

}

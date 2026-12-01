#pragma once
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string_view>
#include "game/WeaponSkinCatalog.h"

namespace ogbg::game::training {
using WeaponSkinSelections = std::map<int,int>;

// The client receives an opaque one-use ticket, not trusted cosmetic IDs.
// The lobby writes the selection using its authenticated inventory catalog.
inline std::optional<WeaponSkinSelections> readMatchWeaponSkins(std::string_view ticket, unsigned port) {
    if (ticket.size()!=32 || ticket.find_first_not_of("0123456789abcdef")!=ticket.npos) return {};
    std::filesystem::path directory;
    if (const char* configured=std::getenv("OGBG_TRAINING_WARDROBE_DIR");configured&&*configured)
        directory=configured;
    else if (const char* shared=std::getenv("ProgramData");shared&&*shared)
        directory=std::filesystem::path(shared)/"OGBG-TrainingWardrobe";
    else return {};
    const auto file=directory/(std::string(ticket)+".weaponskins");
    std::error_code error;
    if (std::filesystem::file_size(file,error)>2048 || error) return {};
    WeaponSkinSelections result;
    {
        std::ifstream input(file);
        long long expiry=0;unsigned expectedPort=0,count=0;
        if (!(input>>expiry>>expectedPort>>count) || expectedPort!=port || count<1 || count>41) return {};
        const auto now=std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        if (expiry<now || expiry>now+120) return {};
        for (unsigned n=0;n<count;++n) {
            int weapon=0,skin=0;
            if (!(input>>weapon>>skin) || !weaponSkinMatches(weapon,skin) ||
                !result.emplace(weapon,skin).second) return {};
        }
        input>>std::ws;
        if (!input.eof()) return {};
    }
    if (!std::filesystem::remove(file,error) || error) return {};
    return result;
}
}

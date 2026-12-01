#pragma once

#include "game/TrainingAvatarWire.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string_view>

namespace ogbg::game::training {

inline std::optional<AvatarAppearance> readMatchWardrobe(std::string_view ticket, unsigned port) {
    if (ticket.size() != 32 || ticket.find_first_not_of("0123456789abcdef") != ticket.npos)
        return std::nullopt;
    std::filesystem::path directory;
    if (const char* configured = std::getenv("OGBG_TRAINING_WARDROBE_DIR"); configured && *configured)
        directory = configured;
    else if (const char* programData = std::getenv("ProgramData"); programData && *programData)
        directory = std::filesystem::path(programData) / "OGBG-TrainingWardrobe";
    else
        return std::nullopt;

    const auto file = directory / (std::string(ticket) + ".appearance");
    std::error_code error;
    if (std::filesystem::file_size(file, error) > 128 || error) return std::nullopt;

    int gender, face, hair;
    unsigned expectedPort;
    long long expiry;
    std::array<int, 5> garments{};
    {
        std::ifstream input(file);
        if (!(input >> expiry >> expectedPort >> gender >> face >> hair) ||
            expectedPort != port || gender < 0 || gender > 1 ||
            face < 400101 || face > 400126 || (face - 400101) % 10 > 5 ||
            hair < 40601001 || hair > 40606008 || (hair - 40601001) % 1000 > 7)
            return std::nullopt;
        const auto now = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        if (expiry < now || expiry > now + 120) return std::nullopt;
        for (int& item : garments)
            if (!(input >> item) || item < -1 || item > 100000000) return std::nullopt;
        if (garments[2] == 0) return std::nullopt;
        input >> std::ws;
        if (!input.eof()) return std::nullopt;
    }

    if (!std::filesystem::remove(file, error) || error) return std::nullopt;
    AvatarAppearance appearance{gender == 1, face, hair, 0, defaultOutfit()};
    appearance.hat = garments[0] > 0 ? garments[0] : 0;
    appearance.faceAccessory = garments[1] > 0 ? garments[1] : 0;
    for (std::size_t slot = 0; slot < appearance.outfit.size(); ++slot)
        if (garments[slot + 2] >= 0) appearance.outfit[slot] = garments[slot + 2];
    return appearance;
}

}

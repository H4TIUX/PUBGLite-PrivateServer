#pragma once

#include <vector>

namespace ogbg::game {

// One playable map. `path` is the UE4 asset id taken from the client's own tables, so it is
// the exact string the travel URL must carry.
struct MapEntry {
    const char* label;
    const char* assetPath;
    const char* source;
};

// One game mode. `gameModeClass` is the blueprint asset id of the game mode the client loads.
struct ModeEntry {
    const char* label;
    int matchModeId;
    const char* gameModeClass;
    int maxTeamPlayerNum;
    const char* source;
};

// Maps shipped in this client build (pak paths + LuaCSV/Map.csv).
const std::vector<MapEntry>& maps();
// Modes declared by LuaCSV/MatchModeTable.csv, limited to the game mode assets found in the paks.
const std::vector<ModeEntry>& modes();

}  // namespace ogbg::game

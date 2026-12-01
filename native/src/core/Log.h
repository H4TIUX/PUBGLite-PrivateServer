#pragma once

#include <string>

namespace ogbg::log {

enum class Level {
    Debug = 0,
    Info = 1,
    Warn = 2,
    Error = 3,
};

void setMinimumLevel(Level level);
std::string newMatchId();
void beginMatchLog(const std::string& matchId, const std::string& map, const std::string& mode, unsigned port);
void endMatchLog();
void write(Level level, const char* component, const std::string& message);

inline void debug(const char* component, const std::string& message) { write(Level::Debug, component, message); }
inline void info(const char* component, const std::string& message) { write(Level::Info, component, message); }
inline void warn(const char* component, const std::string& message) { write(Level::Warn, component, message); }
inline void error(const char* component, const std::string& message) { write(Level::Error, component, message); }

}  // namespace ogbg::log

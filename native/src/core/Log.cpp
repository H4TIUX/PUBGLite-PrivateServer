#include "core/Log.h"
#include "core/PlayerWatch.h"

#include <windows.h>
#include <wincrypt.h>

#include <array>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>

namespace ogbg::log {
namespace {

std::atomic<int> g_minimumLevel{static_cast<int>(Level::Info)};
std::mutex g_writeMutex;
std::filesystem::path g_matchLogPath;
std::ofstream g_matchLog;
std::size_t g_matchLogBytes = 0;
constexpr std::size_t kMatchLogChunkBytes = 1024 * 1024;

void appendMatchLog(const char* stamp, const char* level, const char* component, const std::string& message) {
    if (!g_matchLog.is_open()) return;
    const auto bytes = std::strlen(stamp) + std::strlen(level) + std::strlen(component) + message.size() + 10;
    if (g_matchLogBytes != 0 && g_matchLogBytes + bytes > kMatchLogChunkBytes) {
        g_matchLog.close();
        auto previous = g_matchLogPath;
        previous.replace_extension(".previous.log");
        std::error_code error;
        std::filesystem::remove(previous,error);
        error.clear();
        std::filesystem::rename(g_matchLogPath,previous,error);
        if (error) return;
        g_matchLog.open(g_matchLogPath,std::ios::binary|std::ios::trunc);
        g_matchLogBytes = 0;
    }
    g_matchLog << '[' << stamp << "] [" << level << "] [" << component << "] " << message << '\n';
    g_matchLog.flush();
    g_matchLogBytes += bytes;
}

std::string workerBuildSha256() {
    std::array<wchar_t,32768> module{};
    const DWORD length = GetModuleFileNameW(nullptr,module.data(),static_cast<DWORD>(module.size()));
    if (!length || length >= module.size()) return "unavailable";
    std::ifstream file(std::filesystem::path(module.data()),std::ios::binary);
    if (!file.is_open()) return "unavailable";

    HCRYPTPROV provider = 0;
    if (!CryptAcquireContextW(&provider,nullptr,nullptr,PROV_RSA_AES,CRYPT_VERIFYCONTEXT))
        return "unavailable";
    HCRYPTHASH hash = 0;
    bool success = CryptCreateHash(provider,CALG_SHA_256,0,0,&hash) != FALSE;
    std::array<BYTE,32768> chunk{};
    while (success && file) {
        file.read(reinterpret_cast<char*>(chunk.data()),chunk.size());
        const auto size = file.gcount();
        if (size) success = CryptHashData(hash,chunk.data(),static_cast<DWORD>(size),0) != FALSE;
    }
    std::array<BYTE,32> digest{};
    DWORD size = static_cast<DWORD>(digest.size());
    success = success && file.eof() && !file.bad() &&
        CryptGetHashParam(hash,HP_HASHVAL,digest.data(),&size,0) != FALSE && size == digest.size();
    if (hash) CryptDestroyHash(hash);
    CryptReleaseContext(provider,0);
    if (!success) return "unavailable";

    constexpr char hex[] = "0123456789ABCDEF";
    std::string result;
    result.reserve(digest.size()*2);
    for (const auto byte : digest) {
        result.push_back(hex[byte >> 4]);
        result.push_back(hex[byte & 15]);
    }
    return result;
}

const char* levelTag(Level level) {
    switch (level) {
        case Level::Debug: return "DEBUG";
        case Level::Info:  return "INFO ";
        case Level::Warn:  return "WARN ";
        case Level::Error: return "ERROR";
    }
    return "?????";
}

WORD levelColor(Level level) {
    switch (level) {
        case Level::Debug: return FOREGROUND_INTENSITY;
        case Level::Info:  return FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE;
        case Level::Warn:  return FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY;
        case Level::Error: return FOREGROUND_RED | FOREGROUND_INTENSITY;
    }
    return FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE;
}

}  // namespace

void setMinimumLevel(Level level) {
    g_minimumLevel.store(static_cast<int>(level));
}


std::string newMatchId() {
    std::random_device random;
    const auto upper = static_cast<unsigned>(random());
    const auto lower = static_cast<unsigned>(random());
    char id[24];
    std::snprintf(id,sizeof(id),"Battle-%08X%08X",upper,lower);
    return id;
}

void beginMatchLog(const std::string& matchId, const std::string& map, const std::string& mode, unsigned port) {
    const std::filesystem::path directory = "State/MatchLogs";
    bool opened = false;
    {
        std::lock_guard<std::mutex> lock(g_writeMutex);
        if (g_matchLog.is_open()) g_matchLog.close();
        g_matchLog.clear();
        g_matchLogBytes = 0;
        std::error_code error;
        std::filesystem::create_directories(directory,error);
        if (!error) {
            const auto cutoff = std::filesystem::file_time_type::clock::now() - std::chrono::hours(24*7);
            for (std::filesystem::directory_iterator it(directory,error), end; !error && it != end; it.increment(error)) {
                const auto name = it->path().filename().string();
                if (name.compare(0,7,"Battle-") != 0 || it->path().extension() != ".log") continue;
                std::error_code entryError;
                if (it->is_regular_file(entryError) && !entryError &&
                    it->last_write_time(entryError) < cutoff && !entryError)
                    std::filesystem::remove(it->path(),entryError);
            }
            g_matchLogPath = directory / (matchId + ".log");
            g_matchLog.open(g_matchLogPath,std::ios::binary|std::ios::trunc);
            opened = g_matchLog.is_open();
        }
    }
    if (!opened) warn("match-id","Could not open match log for " + matchId);
    static const auto build = workerBuildSha256();
    watch::writer().begin(matchId,watch::Fields().str("map",map).str("mode",mode).integer("port",port).str("build",build)
        .raw("columns",R"json(["id","x","y","z","connection_x","connection_y","connection_z","vx","vy","vz","view","hp","boost","weapon","magazine","reserve","move_mode","pose","lean","sprint","vehicle","seat","rtt_ms","naks","phase","combat"])json").str("units","cm").str("bot_tracking","combat_events_only").str("collection","passive; no automatic enforcement"));
    info("match-id",matchId + " created; map=" + map + " mode=" + mode +
        " udp=" + std::to_string(port) + " worker.sha256=" + build);
}

void endMatchLog() {
    watch::emit("end",watch::Fields().integer("dropped",watch::writer().dropped()).integer("io_errors",watch::writer().ioErrors()));
    watch::writer().stop();
    std::lock_guard<std::mutex> lock(g_writeMutex);
    if (g_matchLog.is_open()) g_matchLog.close();
}

void write(Level level, const char* component, const std::string& message) {
    // Keep connection milestones visible without flooding the console with packet dumps.
    if (level == Level::Info && std::strcmp(component, "net") == 0 && message.rfind("pickup ", 0) != 0 && !std::getenv("LITE_CPP_NET_TRACE")) return;
    if (level == Level::Info && std::strcmp(component, "match") == 0 &&
        (message.rfind("shape #", 0) == 0)) return;
    if (static_cast<int>(level) < g_minimumLevel.load()) {
        return;
    }

    // Millisecond stamps: the 30 ms tick and the peer's keepalive window are both far finer than
    // one second, and ordering our sends against the peer's close bunch needs the resolution.
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    const int millis = static_cast<int>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000);
    std::tm parts{};
    localtime_s(&parts, &seconds);

    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &parts);
    char stampMs[40];
    std::snprintf(stampMs, sizeof(stampMs), "%s.%03d", stamp, millis);

    const HANDLE console = GetStdHandle(STD_OUTPUT_HANDLE);
    std::lock_guard<std::mutex> lock(g_writeMutex);
    if (console != INVALID_HANDLE_VALUE) {
        SetConsoleTextAttribute(console, levelColor(level));
    }
    std::printf("[%s] [%s] [%-8s] %s\n", stampMs, levelTag(level), component, message.c_str());
    if (console != INVALID_HANDLE_VALUE) {
        SetConsoleTextAttribute(console, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
    }
    std::fflush(stdout);
    // Keep gameplay diagnostics and omit connection/authentication payloads.
    constexpr const char* matchComponents[] = {"match-id","startup","battle-royale","erangel-bots",
        "ffa","ffa-loot","ffa-probe","bodie","training","vehicle","observer"};
    if (level != Level::Debug) {
        for (const char* allowed : matchComponents) {
            if (std::strcmp(component,allowed) != 0) continue;
            appendMatchLog(stampMs,levelTag(level),component,message);
            break;
        }
    }
}

}  // namespace ogbg::log

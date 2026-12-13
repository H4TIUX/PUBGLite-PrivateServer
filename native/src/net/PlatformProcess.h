#pragma once

// Remaining platform seams that have no direct boost equivalent. boost.predef picks the
// platform; each helper falls back to the smallest platform API that does the job, so the
// rest of the tree never sees an #ifdef. On Windows the same kernel32/CRT calls are used as
// before (no behaviour change for the shipped binaries); on POSIX they map to unistd/pthread.

#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include <boost/predef/os.h>

#if BOOST_OS_WINDOWS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace ogbg::process {

inline void sleepFor(std::chrono::milliseconds duration) {
#if BOOST_OS_WINDOWS
    ::Sleep(static_cast<DWORD>(duration.count()));
#else
    ::usleep(static_cast<useconds_t>(duration.count()) * 1000);
#endif
}

// The navigation precomputation thread yields to the 30 ms replication tick on both
// platforms; there is no portable "below normal" priority, so POSIX uses the nicest
// scheduling class and Windows keeps THREAD_PRIORITY_BELOW_NORMAL.
inline void lowerThreadPriority() {
#if BOOST_OS_WINDOWS
    ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#elif defined(HAVE_PTHREAD_SETSCHEDPARAM) || defined(__linux__) || defined(__APPLE__)
    sched_param parameters{};
    parameters.sched_priority = 0;
    ::pthread_setschedparam(::pthread_self(), SCHED_OTHER, &parameters);
    ::nice(5);
#endif
}

// setenv/putenv: both return 0 on success. _putenv_s is MSVC CRT; POSIX uses setenv.
//
// An empty value means UNSET on Windows: _putenv_s(name, "") REMOVES the variable from the
// environment. POSIX setenv(name, "", 1) would instead leave an EMPTY STRING behind, and every
// std::getenv() probe in this tree tests only for a non-null pointer. An empty string would
// therefore flip every one of those probes to "enabled": LITE_CPP_TEST_PERIVERKA_FFA would
// look set while the Erangel Battle Royale mode runs, the server would take the Periverka FFA
// starting-equipment path, and it would close the client with "FFA rejoin equipment restore
// failed" right after the player joined. unsetenv() reproduces the Windows behaviour exactly,
// so one build behaves identically on both platforms.
inline int setEnvironment(const char* name, const char* value) {
#if BOOST_OS_WINDOWS
    return ::_putenv_s(name, value);
#else
    if (value == nullptr || value[0] == '\0') return ::unsetenv(name);
    return ::setenv(name, value, 1);
#endif
}

// localtime_s(localtime_s(&tm, &time) argument order on MSVC) vs POSIX localtime_r.
inline bool localTime(std::time_t time, std::tm& out) {
#if BOOST_OS_WINDOWS
    return ::localtime_s(&out, &time) == 0;
#else
    return ::localtime_r(&time, &out) != nullptr;
#endif
}

// Absolute path of the running executable, for the build's own SHA-256 in the match log.
// boost::dll::program_location needs a compiled boost filesystem library, so the two
// platform APIs that never need one are used directly.
inline std::string executablePath() {
#if BOOST_OS_WINDOWS
    wchar_t wide[MAX_PATH] = {0};
    const DWORD length = ::GetModuleFileNameW(nullptr, wide, MAX_PATH);
    if (!length || length >= MAX_PATH) return {};
    char narrow[MAX_PATH * 3] = {0};
    const int converted = ::WideCharToMultiByte(CP_UTF8, 0, wide, length, narrow, sizeof(narrow) - 1,
                                                 nullptr, nullptr);
    return converted > 0 ? std::string(narrow, narrow + converted) : std::string();
#else
    char buffer[4096] = {0};
    const ssize_t length = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    return length > 0 ? std::string(buffer, buffer + length) : std::string();
#endif
}

enum class ConsoleColor { Default, Info, Warn, Error, Debug };

// Coloured console output. ANSI escape codes work on every modern terminal (including
// Windows 10+ VT); on Windows the classic console attributes are kept so a legacy console
// still renders the levels exactly as before.
inline void consoleColor(ConsoleColor color) {
#if BOOST_OS_WINDOWS
    HANDLE console = ::GetStdHandle(STD_OUTPUT_HANDLE);
    if (console == INVALID_HANDLE_VALUE) return;
    switch (color) {
        case ConsoleColor::Debug:  ::SetConsoleTextAttribute(console, FOREGROUND_INTENSITY); break;
        case ConsoleColor::Info:   ::SetConsoleTextAttribute(console, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE); break;
        case ConsoleColor::Warn:   ::SetConsoleTextAttribute(console, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY); break;
        case ConsoleColor::Error:  ::SetConsoleTextAttribute(console, FOREGROUND_RED | FOREGROUND_INTENSITY); break;
        case ConsoleColor::Default: ::SetConsoleTextAttribute(console, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE); break;
    }
#else
    switch (color) {
        case ConsoleColor::Debug:  std::fputs("\033[90m", stdout); break;
        case ConsoleColor::Info:   std::fputs("\033[0m", stdout); break;
        case ConsoleColor::Warn:   std::fputs("\033[93m", stdout); break;
        case ConsoleColor::Error:  std::fputs("\033[91m", stdout); break;
        case ConsoleColor::Default: std::fputs("\033[0m", stdout); break;
    }
#endif
}

}  // namespace ogbg::process

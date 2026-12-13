cmake_minimum_required(VERSION 3.16)
project(ErangelLanServer CXX)

# Cross-platform build for the native LAN server. The original Build.ps1 drives MSVC directly
# (cl.exe with a response file); this CMake project builds the same translation units on both
# MSVC and GCC/Clang. Header-only boost (asio/uuid/endian/predef) is the only external
# dependency - no compiled boost library is linked.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(WIN32)
    # Match Build.ps1: /O2 /MT /W4 /EHsc /utf-8, plus the same system libraries
    # (ws2_32 advapi32 bcrypt) - bcrypt/ws2_32 are no longer used by the sources but stay
    # linked so the original Windows scripts keep working unchanged.
    add_compile_options(/O2 /MT /W4 /EHsc /utf-8)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
else()
    # char is unsigned by default on ARM; the sources were written for x86.
    add_compile_options(-O2 -Wall -Wextra -Wno-unused-parameter -fsigned-char)
    find_package(Threads REQUIRED)
endif()

find_package(Boost 1.71 REQUIRED)  # headers only

set(SOURCES
    native/TrainingMain.cpp
    native/src/core/Log.cpp
    native/src/game/MatchHost.cpp
    native/src/game/BattleRoyaleRound.cpp
    native/src/game/LoginFlow.cpp
    native/src/game/Replication.cpp
    native/src/net/UdpServer.cpp
    native/src/net/StatelessConnect.cpp
    native/src/net/UeBitStream.cpp
    native/src/net/UeNetConnection.cpp)

add_executable(Erangel-LAN-Server ${SOURCES})
target_include_directories(Erangel-LAN-Server PRIVATE native/src)

if(WIN32)
    target_link_libraries(Erangel-LAN-Server PRIVATE ws2_32 advapi32 bcrypt iphlpapi)
else()
    target_link_libraries(Erangel-LAN-Server PRIVATE Threads::Threads)
endif()

find_package(BoostHeaders QUIET)
if(TARGET Boost::headers)
    target_link_libraries(Erangel-LAN-Server PRIVATE Boost::headers)
endif()

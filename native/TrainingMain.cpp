#include "host/Host.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <sstream>
#include <cmath>

#include "core/Log.h"
#include "game/MatchHost.h"
#include "net/BoostPlatform.h"

// Dedicated protocol experiment: no game executable, launcher IPC, rendering or DLL injection.
// READY below describes the UDP listener, not a verified/complete game simulation.

int main(int argc, char** argv) {
    namespace process = ogbg::process;
    namespace net = ogbg::net;
    std::string bind = "0.0.0.0";
    unsigned short port = 20191;
    bool managed = false;
    bool erangelBattleRoyale = false;
    bool bodieTeamMatch = false;
    bool hosted = false;
    ogbg::host::Settings settings;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--training-worker") managed = true;
        else if (arg == "--config" && i + 1 < argc) {
            try {
                settings = ogbg::host::load(argv[++i], [](const char* name, const char* value) {
                    if (process::setEnvironment(name, value) != 0) throw std::runtime_error("cannot set environment");
                });
            } catch (const std::exception& error) {
                std::fprintf(stderr, "Config: %s\n", error.what());
                return 2;
            }
            hosted = managed = erangelBattleRoyale = true;
            bind = settings.bind;
            port = settings.port;
        }
        else if (arg == "--erangel-br") erangelBattleRoyale = true;
        else if (arg == "--bodie-tdm") bodieTeamMatch = true;
        else if (arg == "--bind" && i + 1 < argc) bind = argv[++i];
        else if (arg == "--game-port" && i + 1 < argc) {
            char* end = nullptr;
            const char* value = argv[++i];
            const long n = std::strtol(value, &end, 10);
            if (*value == 0 || !end || *end || n < 1 || n > 65535) return 2;
            port = static_cast<unsigned short>(n);
        } else { std::fprintf(stderr, "Unknown or incomplete worker argument\n"); return 2; }
    }
    if (!managed) {
        std::fprintf(stderr, "Use --config server.conf to start the match.\n");
        return 2;
    }
    if (!erangelBattleRoyale || bodieTeamMatch) {
        std::fprintf(stderr, "This build supports Erangel Battle Royale Solo LAN only.\n");
        return 2;
    }
    if (process::setEnvironment("LITE_CPP_ERANGEL_REQUIRE_ENTRY_TICKET", "1") != 0) return 3;
    // This development worker always uses the capture-free native startup.
    // Do not silently fall back to a recorded session when launched without the CMD.
    if (process::setEnvironment("LITE_CPP_NATIVE_STARTUP", "full") != 0) {
        std::fprintf(stderr,"Could not enable native Training startup\n");return 3;
    }
    if (erangelBattleRoyale &&
        (process::setEnvironment("LITE_CPP_MATCH_ERANGEL_BR", "1") != 0 ||
         process::setEnvironment("LITE_CPP_TEST_MAP", "erangel") != 0 ||
         process::setEnvironment("LITE_CPP_TEST_ERANGEL", "1") != 0 ||
         process::setEnvironment("LITE_CPP_TEST_PERIVERKA_FFA", "") != 0 ||
         process::setEnvironment("LITE_CPP_PERIVERKA_CONTINUOUS", "") != 0)) {
        std::fprintf(stderr, "Could not select the Erangel Battle Royale mode.\n");
        return 3;
    }
    if (bodieTeamMatch &&
        (process::setEnvironment("LITE_CPP_MATCH_BODIE_TDM", "1") != 0 ||
         process::setEnvironment("LITE_CPP_TEST_MAP", "bodie") != 0 ||
         process::setEnvironment("LITE_CPP_TEST_PERIVERKA_FFA", "1") != 0 ||
         process::setEnvironment("LITE_CPP_PERIVERKA_CONTINUOUS", "1") != 0 ||
         process::setEnvironment("LITE_CPP_PERIVERKA_FILL_BOTS", "") != 0 ||
         process::setEnvironment("LITE_CPP_PERIVERKA_TEST_BOT_COUNT", "") != 0 ||
         process::setEnvironment("LITE_CPP_TEST_FFA_WORLD_LOOT", "") != 0)) {
        std::fprintf(stderr, "Could not select the Bodie team deathmatch mode.\n");
        return 3;
    }
    int result = 0;
    {
        sockaddr_in address{};
        if (!net::parseAddress(bind.c_str(), address)) {
            std::fprintf(stderr, "Invalid IPv4 bind address\n");
            return 2;
        }
        ogbg::log::setMinimumLevel(ogbg::log::Level::Info);
        const bool erangel=std::getenv("LITE_CPP_TEST_ERANGEL")!=nullptr;
        const char* requestedMap=std::getenv("LITE_CPP_TEST_MAP");
        const bool miramar=requestedMap&&std::string(requestedMap)=="miramar";
        // Periverka remains opt-in: two-peer combat, numeric map-item pickup
        // and round completion have passed acceptance; full DM coverage has not.
        const bool periverka=requestedMap&&std::string(requestedMap)=="periverka";
        const ogbg::game::MapEntry training=bodieTeamMatch?ogbg::game::MapEntry{"BODIE", ogbg::game::bodie::kMap, "Bodie team arena"}:
            periverka?ogbg::game::MapEntry{"PERIVERKA PROBE", "/Game/Maps/PUBG_School/PUBG_School_Main", "map loading diagnostic; Training game state"}:
            miramar?ogbg::game::MapEntry{"MIRAMAR", "/Game/Maps/PUBG_Desert/PUBG_Desert", "isolated map experiment"}:
            erangel?ogbg::game::MapEntry{"ERANGEL", "/Game/Maps/PUBG_Forest/PUBG_Forest",
                erangelBattleRoyale ? "native Battle Royale test" : "isolated map experiment"}:
            ogbg::game::MapEntry{"TRAINING", "/Game/Maps/Shooting_Range/shooting_test/shooting_range4", "Map.csv id 2"};
        const bool ffa=periverka&&std::getenv("LITE_CPP_TEST_PERIVERKA_FFA");
        const ogbg::game::ModeEntry mode=erangelBattleRoyale?ogbg::game::ModeEntry{
            "BATTLE ROYALE SOLO", 101,
            "/Game/BluePrints/Core/Forest/BP_BattleRoyaleGameMode_PUBG.BP_BattleRoyaleGameMode_PUBG_C",
            1, "native Erangel solo test"}:
            bodieTeamMatch?ogbg::game::ModeEntry{"TEAM DEATHMATCH", 0, ogbg::game::bodie::kMode, 4, "Bodie team match"}:
            ffa?ogbg::game::ModeEntry{
            "PERIVERKA FFA PROBE", 0,
            "/Game/BluePrints/Core/DeathMatchFFAGameMode/BP_FreeForAllGameMode.BP_FreeForAllGameMode_C",
            1, "experimental native FFA; full multiplayer coverage pending"}:
            ogbg::game::ModeEntry{"TRAINING", 301,
            "/Game/BluePrints/Core/PcLite/BP_BattleRoyalTrainingGameModePC.BP_BattleRoyalTrainingGameModePC_C",
            1, "Training PC game mode"};
        ogbg::game::MatchHost host;
        // The local pair launcher still defaults to two seats. The dedicated
        // package supplies the same eight-seat cap as OG:BG matchmaking.
        const char* ffaPlayerCount=std::getenv("LITE_CPP_TEST_FFA_MAX_PLAYERS");
        int peerLimit=erangelBattleRoyale?static_cast<int>(ogbg::game::erangel::kErangelPlayerLimit):
                      bodieTeamMatch?static_cast<int>(ogbg::game::bodie::kMaxPlayers):
                      ffa&&std::getenv("LITE_CPP_TEST_TWO_CLIENTS")?2:1;
        if (ffa && ffaPlayerCount) {
            char* end = nullptr;
            const long configured = std::strtol(ffaPlayerCount, &end, 10);
            if (end != ffaPlayerCount && *end == '\0' && configured >= 1 && configured <= 8)
                peerLimit = static_cast<int>(configured);
        }
        if (!host.start(training, mode, bind, port, peerLimit)) result = 5;
        else {
            std::printf("TRAINING_WORKER_READY\n");
            std::fflush(stdout);
            std::string command;
            if (hosted) {
                try { ogbg::host::run(settings); }
                catch (const std::exception& error) { std::fprintf(stderr, "Host: %s\n", error.what()); result = 6; }
            }
            // The parent owns stdin; EOF also stops the worker if the parent exits unexpectedly.
            while (!hosted && std::getline(std::cin, command)) {
                if (command == "stop") break;
                if (erangelBattleRoyale && command.rfind("erangel-admission ",0)==0) {
                    std::istringstream query(command.substr(18));
                    unsigned request = 0;
                    std::string account, action, extra;
                    if (query >> request >> account && account.size() <= 64 &&
                        (!(query >> action) || (action == "reserve" && !(query >> extra)))) {
                        std::printf("ERANGEL_ADMISSION %u %s\n",request,host.erangelAdmissionStatus(account,action == "reserve"));
                        std::fflush(stdout);
                    }
                    continue;
                }
                if (erangelBattleRoyale && command.rfind("erangel-prepare-opening ", 0) == 0) {
                    std::istringstream query(command.substr(24));
                    unsigned request = 0;
                    std::int64_t departureAt = 0;
                    std::string extra;
                    if (query >> request >> departureAt && !(query >> extra)) {
                        std::printf("ERANGEL_PREPARE_OPENING %u %s\n", request,
                            host.prepareErangelOpening(departureAt) ? "ready" : "busy");
                        std::fflush(stdout);
                    }
                    continue;
                }
                if (erangelBattleRoyale && command.rfind("erangel-observer-humans ",0)==0) {
                    std::istringstream query(command.substr(24));unsigned request=0;std::string extra;
                    if(query>>request && !(query>>extra)){
                        if(const auto match=host.erangelObserverMatch())
                            std::printf("ERANGEL_OBSERVER_HUMANS %u %s %zu\n",request,match->id.c_str(),match->humansAlive);
                        else std::printf("ERANGEL_OBSERVER_HUMANS %u closed\n",request);
                        std::fflush(stdout);
                    }
                    continue;
                }
                if (erangelBattleRoyale && command.rfind("erangel-observer-match ", 0) == 0) {
                    std::istringstream query(command.substr(23));
                    unsigned request = 0;
                    std::string extra;
                    if (query >> request && !(query >> extra)) {
                        if (const auto match = host.erangelObserverMatch())
                            std::printf("ERANGEL_OBSERVER_MATCH %u %s %s %zu\n", request, match->id.c_str(),
                                        match->phase, match->alive);
                        else
                            std::printf("ERANGEL_OBSERVER_MATCH %u closed\n", request);
                        std::fflush(stdout);
                    }
                    continue;
                }
                if(command.rfind("test-ffa-damage ",0)==0&&std::getenv("LITE_CPP_TEST_FFA_DAMAGE_FIXTURE")){
                    std::istringstream args(command.substr(16));std::string name,bone;int weapon=0;float distance=0.f;
                    if(args>>name>>weapon>>bone>>distance&&weapon>0&&std::isfinite(distance)&&distance>=0.f)host.testFfaDamageFixture(name,weapon,bone,distance);
                }
                if(command.rfind("test-look ",0)==0&&std::getenv("LITE_CPP_TEST_LOOK_AT_LOOT")){
                    std::istringstream args(command.substr(10));float pitch=0,yaw=0;
                    if(args>>pitch>>yaw&&std::isfinite(pitch)&&std::isfinite(yaw)&&std::abs(pitch)<=90&&std::abs(yaw)<=360)host.testTrainingLook(pitch,yaw);
                }
                if(command.rfind("test-ffa-notice ",0)==0&&std::getenv("LITE_CPP_TEST_FFA_NOTICE_FIXTURE")){
                    std::istringstream args(command.substr(16));int item=0;float seconds=0;
                    if(args>>item>>seconds&&(item==101005||item==101006)&&std::isfinite(seconds)&&seconds>0&&seconds<=30)host.testFfaNoticeFixture(item,seconds);
                }
                if (command.rfind("test-place-br-bot ", 0) == 0 && bind == "127.0.0.1" &&
                    std::getenv("LITE_CPP_TEST_PRIVATE_BR_BOT_PLACEMENT")) {
                    std::istringstream input(command.substr(18));
                    unsigned id = 0;
                    ogbg::game::BattleRoyaleRound::Position position{};
                    if (input >> id >> position.x >> position.y >> position.z)
                        host.testPlaceBattleRoyaleBot(id, position);
                    continue;
                }
                if(command.rfind("test-peer-move ",0)==0&&std::getenv("LITE_CPP_TEST_REMOTE_FIXTURE")){
                    std::istringstream args(command.substr(15));std::string name;float dx=0,dy=0,dz=0;
                    if(args>>name>>dx>>dy){
                        args>>std::ws;if(!args.eof()&&!(args>>dz))continue;
                        const float limit=erangelBattleRoyale&&bind=="127.0.0.1"&&std::getenv("LITE_CPP_TEST_PRIVATE_BR_POSITION")?800000.f:300.f;
                        if(std::isfinite(dx)&&std::isfinite(dy)&&std::isfinite(dz)&&std::abs(dx)<=limit&&std::abs(dy)<=limit&&std::abs(dz)<=(limit==300.f?4000.f:limit))host.testMovePeer(name,dx,dy,dz);
                    }
                }
                if(command.rfind("test-approach-ammo ",0)==0&&std::getenv("LITE_CPP_TEST_REMOTE_FIXTURE")){
                    std::istringstream args(command.substr(19));std::string name;std::size_t spawner=0;
                    if(args>>name>>spawner)host.testApproachFfaAmmo(name,spawner);
                }
                if(command.rfind("test-damage ",0)==0&&std::getenv("LITE_CPP_TEST_DAMAGE_FIXTURE")){
                    std::istringstream args(command.substr(12));float amount=0;
                    if(args>>amount&&std::isfinite(amount)&&amount>=0&&amount<=1000)host.testTrainingDamage(amount);
                }
                if(command.rfind("test-capsule ",0)==0&&std::getenv("LITE_CPP_TEST_DAMAGE_FIXTURE")){
                    std::istringstream args(command.substr(13));float radius=0,halfHeight=0;
                    if(args>>radius>>halfHeight&&std::isfinite(radius)&&std::isfinite(halfHeight)&&radius>0&&halfHeight>=radius&&halfHeight<1000)host.testTrainingCapsule(radius,halfHeight);
                }
                if(command=="test-optic-remove"&&std::getenv("LITE_CPP_TEST_ATTACHMENT_REMOVE"))host.testTrainingOpticRemove();
                if(std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND")){
                    if(std::getenv("LITE_CPP_TEST_FFA_WORLD_LOOT")&&command.rfind("test-ffa-ammo ",0)==0){std::istringstream args(command.substr(14));std::string name;std::size_t spawner=0;int n=0;if(args>>name>>spawner>>n&&n>0&&n<=30)host.testFfaAmmoPickup(name,spawner,n);}
                    if(command.rfind("test-inventory-fixture ",0)==0){std::istringstream args(command.substr(23));int id=0,quantity=0;if(args>>id>>quantity&&quantity>0&&quantity<=30)host.testTrainingInventoryFixture(id,quantity);}
                    if(command.rfind("test-drop-item ",0)==0){std::istringstream args(command.substr(15));int id=0,count=0;if(args>>id>>count&&id>0&&count>0&&count<=30)host.testTrainingItemDrop(id,count);}
                    if(command=="test-drop-weapon")host.testTrainingWeaponDrop();
                    if(command=="test-pick-weapon")host.testTrainingWeaponPickup();
                    if(command.rfind("test-equipment-pickup ",0)==0){std::istringstream args(command.substr(22));int id=0;if(args>>id&&((id>=502001&&id<=502003)||(id>=503001&&id<=503003)||id==403045||id==403187))host.testTrainingEquipmentPickup(id);}
                    if(command.rfind("test-equipment-restore ",0)==0){std::istringstream args(command.substr(23));int id=0;if(args>>id&&((id>=502001&&id<=502003)||(id>=503001&&id<=503003)||id==403045||id==403187))host.testTrainingEquipmentRestore(id);}
                    if(command.rfind("test-attachment-equip ",0)==0){std::istringstream args(command.substr(22));int id=0;if(args>>id&&id>=201001&&id<=205004)host.testTrainingAttachmentEquip(id);}
                    if(command.rfind("test-drop-ammo ",0)==0){std::istringstream args(command.substr(15));int n=0;if(args>>n&&n>0&&n<=999)host.testTrainingAmmoDrop(n);}
                    if(command.rfind("test-pick-ammo ",0)==0){std::istringstream args(command.substr(15));int n=0;if(args>>n&&n>0&&n<=999)host.testTrainingAmmoPickup(n);}
                }
                if (command == "status") {
                    std::printf("TRAINING_STATUS\n%s\n", host.statusLine().c_str());
                    std::fflush(stdout);
                }
                if(command=="traffic")host.logTraffic();
            }
            host.stop();
        }
    }
    return result;
}

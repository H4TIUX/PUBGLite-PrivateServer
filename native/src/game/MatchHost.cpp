#include "game/BulletWaterSurface.h"
#include "game/ErangelVehicleCollision.h"
#include "game/ErangelRemoteMotion.h"
#include "game/ErangelPeerVisibility.h"
#include "game/MatchHost.h"
#include "core/PlayerWatch.h"

#include <charconv>
#include <cstdio>
#include <limits>
#include <string_view>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <utility>

#include "core/Log.h"
#include "game/BotCover.h"
#include "game/FfaDamageModel.h"
#include "game/ErangelGroundLoot.h"
#include "game/ErangelLateJoinConfig.h"
#include "game/ErangelEntryTicket.h"
#include "game/ErangelPreparationTerrain.h"
#include "game/TrainingRifles.h"
#include "game/TrainingSceneCollision.h"

namespace ogbg::game {
namespace {

constexpr std::size_t kMaxLoggedDatagrams = 24;
constexpr std::size_t kMaxDumpedBytes = 96;
constexpr std::size_t kFfaMinimumReadyPlayers = 2;
constexpr std::size_t kFfaBotFillTarget = 8;
constexpr auto kFfaResultDuration=std::chrono::seconds(10);
constexpr auto kDmWinnerBadgeDuration=std::chrono::seconds(5);
constexpr auto kDmScoreboardDuration=std::chrono::seconds(5);
constexpr auto kFfaLateJoinPreparation=std::chrono::seconds(ffa::kLateJoinPreparationSeconds);
constexpr auto kFfaPeerTimeout = std::chrono::seconds(60);
constexpr auto kFfaRejoinHandoff = std::chrono::seconds(8);
constexpr auto kFfaRejoinWindow = std::chrono::minutes(2);
constexpr std::size_t kMaxFfaRejoinRecords = 24;
constexpr auto kFfaRespawnDelay = std::chrono::seconds(5);
constexpr auto kFfaDeathBoxLifetime = std::chrono::seconds(60);
constexpr std::size_t kFfaMaxDeathBoxes = 256;
constexpr float kFfaBotCapsuleHalfHeight = 88.f;
constexpr float kFfaDeathBoxGroundClearance = 2.f;

constexpr unsigned kFirstFfaBotId = 0x100000;
constexpr std::array kFfaBotPrimaryWeapons{
    101001,101002,101003,101004,101007,101008,101009,101010,
    102001,102002,102003,102004,104001,104002,104003
};
constexpr std::array kFfaBotSidearms{106001,106002,106003,106004,106005,106006,106009};
constexpr std::array kBodieApproachLanes{45900.f,47400.f,48800.f,50200.f};
constexpr float kFfaBotSightRange = 6000.f;
constexpr auto kFfaBotThinkInterval = std::chrono::milliseconds(125);
constexpr auto kFfaBotTargetScanInterval = std::chrono::milliseconds(375);
constexpr auto kFfaBotNoiseLifetime = std::chrono::seconds(3);
constexpr auto kFfaBotInterestTime = std::chrono::seconds(15);
constexpr float kFfaBotStrafeRange = 950.f;
constexpr float kFfaBotMaxStride = 36.f;
constexpr float kFfaBotPursuitSpeed = 315.f;
constexpr float kFfaBotSprintSpeed = 495.f;
constexpr float kFfaBotCrouchSpeed = 132.f;
constexpr float kFfaBotStrafeSpeed = 192.f;
constexpr auto kFfaBotMotionRefresh = std::chrono::milliseconds(800);
constexpr std::size_t kFfaBotUpdatesPerTick = 2;
constexpr auto kFfaBotPresentationInterval = std::chrono::milliseconds(60);
constexpr auto kBodieBotSpawnInterval = std::chrono::milliseconds(750);
constexpr auto kBodieAssistTimeLimit = std::chrono::seconds(12);
constexpr auto kFfaBotCorpseRetireLead = std::chrono::milliseconds(200);
constexpr std::array<const char*, ffa::kMaxPeriverkaBotCount> kFfaBotNames{
    "Bot1", "Bot2", "Bot3", "Bot4", "Bot5", "Bot6", "Bot7", "Bot8", "Bot9", "Bot10"
};
constexpr std::array<const char*, bodie::kMaxPlayers> kBodieBotNames{
    "BlueBot4", "BlueBot1", "BlueBot2", "BlueBot3", "RedBot1", "RedBot2", "RedBot3", "RedBot4"
};

const char* ffaBotName(std::size_t index) {
    return bodie::enabled() ? kBodieBotNames[index] : kFfaBotNames[index];
}


struct FfaBotEquipment { int bag, helmet, vest; };
constexpr std::array<FfaBotEquipment, ffa::kMaxPeriverkaBotCount> kFfaBotEquipment{{
    {501001,502001,503001}, {501002,502002,503002}, {501003,502003,503001},
    {501001,502002,503003}, {501002,502003,503002}, {501003,502001,503003},
    {501001,502002,503001}, {501002,502001,503003}, {501003,502002,503002},
    {501001,502003,503003}
}};

FfaBotEquipment ffaBotEquipment(std::size_t bot, bool varied) {
    return varied ? kFfaBotEquipment[bot] : kFfaBotEquipment.front();
}

ffa::RemoteCombat botWeapon(int item, std::uint64_t instance) {
    const auto& weapon = *training::rifle(item);
    ffa::RemoteCombat combat;
    combat.instance = instance;
    combat.item = item;
    combat.capacity = combat.magazine = weapon.capacity;
    combat.fireMode = training::initialFireMode(weapon.fireModes >= 0 ? weapon.fireModes :
                                                 training::defaultFireModes(item));
    return combat;
}

template<std::size_t N>
ffa::RemoteCombat randomBotWeapon(const std::array<int,N>& pool, int previous, std::mt19937& random,
                                  std::uint64_t instance) {
    const auto previousPosition=std::find(pool.begin(),pool.end(),previous);
    const auto range=pool.size()-(previousPosition!=pool.end()?1:0);
    auto index=std::uniform_int_distribution<std::size_t>{0,range-1}(random);
    if (previousPosition!=pool.end() && index>=static_cast<std::size_t>(previousPosition-pool.begin())) ++index;
    return botWeapon(pool[index],instance);
}

std::size_t configuredFfaBotCount(const char* setting, std::size_t fallback) {
    if (const char* value = std::getenv(setting)) {
        char* end = nullptr;
        const auto count = std::strtol(value, &end, 10);
        if (end != value && *end == '\0' && count >= 0 &&
            count <= static_cast<long>(ffa::kMaxPeriverkaBotCount)) {
            return static_cast<std::size_t>(count);
        }
        ogbg::log::warn("ffa-bot", std::string("invalid Periverka bot count in ") + setting);
    }
    return fallback;
}

ffa::PeriverkaBotNavigation buildFfaBotNavigation(const std::atomic<bool>& cancelled) {
    using namespace training::collision;
    ffa::PeriverkaBotNavigation navigation(bodie::enabled());
    Heightfield terrain;
    TriangleFixture simple, complex;
    CapsuleFixture capsules;
    bool partialWorld = false, complexLoaded = false;
    if (!loadSceneFixtures(std::getenv("LITE_CPP_TEST_GRENADE_SIM_TERRAIN"), terrain,
                          simple, capsules, complex, partialWorld, complexLoaded) || !partialWorld) return navigation;
    const auto sweep = [&](Vec3 a, Vec3 b, float radius) {
        return sweepScene(a, b, radius, true, terrain, &simple, &capsules, complexLoaded ? &complex : nullptr);
    };
    const auto step = [&](const ffa::Spawn& from, float x, float y, ffa::Spawn& next) {
        return ffa::walkPeriverkaBot(from, x, y, next, sweep);
    };
    navigation.precompute(step, [&] { return cancelled.load(std::memory_order_relaxed); });
    return navigation;
}

std::string peerToString(const sockaddr_in& peer) {
    char ip[INET_ADDRSTRLEN] = {0};
    ::inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip));
    return std::string(ip) + ":" + std::to_string(ntohs(peer.sin_port));
}

std::string hexDump(const std::vector<unsigned char>& payload) {
    const std::size_t shown = payload.size() < kMaxDumpedBytes ? payload.size() : kMaxDumpedBytes;
    std::string text;
    text.reserve(shown * 3 + 48);
    for (std::size_t i = 0; i < shown; ++i) {
        char byte[8];
        std::snprintf(byte, sizeof(byte), "%02X ", payload[i]);
        text += byte;
        if ((i % 16) == 15 && i + 1 < shown) {
            text += "\n                        ";
        }
    }
    if (shown < payload.size()) {
        text += "... (" + std::to_string(payload.size()) + " bytes total)";
    }
    return text;
}

std::vector<ffa::PersonalMedal> hitMedals(bool head, bool armorBroken, bool killed) {
    using Medal = ffa::PersonalMedal;
    std::vector<Medal> medals;
    if(armorBroken)medals.push_back(head?Medal::DestroyHelmet:Medal::DestroyArmor);
    if(killed&&head)medals.push_back(Medal::HeadShot);
    return medals;
}

}  // namespace

MatchHost::~MatchHost() {
    stop();
}

void MatchHost::syncRemoteDeathPosition(Peer& victim){
    if(!std::getenv("LITE_CPP_TEST_FFA_DEATH_POSITION")||!victim.connection)return;
    float position[3]{};if(!victim.connection->testRemotePosition(position))return;
    for(auto& observer:peers_)if(&observer.second!=&victim&&observer.second.sees(victim.id)&&observer.second.login)
        if(!observer.second.login->testUpdateRemotePawn(position,true,victim.id))
            ogbg::log::warn("ffa-probe","final remote death position could not be queued");
}

void MatchHost::recordDeathBox(Peer& victim){
    if((!battleRoyale_&&!std::getenv("LITE_CPP_TEST_FFA_DEATH_BOX"))||!victim.connection||deathBoxes_.size()>=kFfaMaxDeathBoxes)return;
    DeathBox box;
    bool placedFromVehicle=false;
    if (battleRoyale_) {
        if (const auto riding = victim.connection->battleRoyaleDeathVehiclePosition()) {
            box.position[0] = riding->location.x;
            box.position[1] = riding->location.y;
            const auto floor = battleRoyaleThrowableTerrain_.placementSurface(battleRoyaleMap_, riding->location, 250.f, 40.f);
            box.position[2] = floor.value_or(riding->location.z) + kFfaDeathBoxGroundClearance;
            placedFromVehicle = true;
        }
    }
    if (!placedFromVehicle) {
        if(!victim.connection->testRemotePosition(box.position))return;
        float radius=0,halfHeight=0;victim.connection->ffaCapsule(radius,halfHeight);
        box.position[2]-=halfHeight-kFfaDeathBoxGroundClearance;
    }
    box.expires=battleRoyale_ ? (std::chrono::steady_clock::time_point::max)()
        : std::chrono::steady_clock::now()+kFfaDeathBoxLifetime;
    box.loot=victim.connection->ffaDeathBoxInventory();
    if (battleRoyale_ && victim.login) box.loot.ownerName=victim.login->playerName();
    ogbg::log::info("ffa-probe","death box recorded; items="+std::to_string(box.loot.items.size()));
    deathBoxes_.emplace(nextDeathBox_++,std::move(box));
}

void MatchHost::chooseBodieBotLoadout(FfaBot& next, std::size_t seat, unsigned id) {
    const auto& previous=ffaBots_[seat];
    const auto team=bodie::teamForSeat(seat);
    const auto teammateUses=[&](const auto& uses) {
        for (std::size_t i=0; i<bodie::kMaxPlayers; ++i) {
            const auto& bot=ffaBots_[i];
            if (i!=seat && bodieActiveBots_[i] && bodie::teamForSeat(i)==team && bot.health>0.f && uses(bot))
                return true;
        }
        return false;
    };
    const auto chooseWeapon=[&](auto pool, auto slot) {
        std::shuffle(pool.begin(),pool.end(),ffaBotRandom_);
        const auto chosen=std::find_if(pool.begin(),pool.end(),[&](int item) {
            return (previous.*slot).item!=item && !teammateUses([&](const FfaBot& bot){return (bot.*slot).item==item;});
        });
        return chosen==pool.end()?pool.front():*chosen;
    };
    next.combat=botWeapon(chooseWeapon(kFfaBotPrimaryWeapons,&FfaBot::combat),id*10ULL+4);
    next.stowedWeapon=botWeapon(chooseWeapon(kFfaBotSidearms,&FfaBot::stowedWeapon),id*10ULL+5);

    auto lanes=kBodieApproachLanes;
    std::shuffle(lanes.begin(),lanes.end(),ffaBotRandom_);
    for (const float lane:lanes) {
        if (teammateUses([&](const FfaBot& bot){return bot.bodieLane==lane;})) continue;
        // Keep the previous lane as a fallback if it is the only free one.
        if (!next.bodieLane || previous.bodieLane!=lane) next.bodieLane=lane;
        if (previous.bodieLane!=lane) break;
    }

    int best=(std::numeric_limits<int>::max)();
    for (int attempt=0; attempt<8; ++attempt) {
        const auto candidate=training::randomBotAppearance(ffaBotRandom_);
        int matches=0;
        for (std::size_t i=0; i<bodie::kMaxPlayers; ++i) {
            const auto& current=ffaBots_[i];
            if (!bodieActiveBots_[i] || !current.appearance) continue;
            matches+=training::botAppearanceSimilarity(candidate,*current.appearance);
        }
        if (matches<best) {
            best=matches;
            next.appearance=candidate;
        }
    }
}

void MatchHost::scheduleFfaBotRespawn(std::size_t botIndex,std::chrono::steady_clock::time_point now){
    auto& bot=ffaBots_[botIndex];
    ++bot.deaths;
    bot.killStreak = 0;
    bot.bodieAssistDamage.clear();
    bot.respawnAt=now+kFfaRespawnDelay;
    if(!std::getenv("LITE_CPP_TEST_FFA_DEATH_BOX")||!bot.motion.valid||
       deathBoxes_.size()>=kFfaMaxDeathBoxes)return;

    DeathBox box;
    std::copy_n(bot.motion.location,3,box.position);
    box.position[2]-=kFfaBotCapsuleHalfHeight-kFfaDeathBoxGroundClearance;
    box.expires=now+kFfaDeathBoxLifetime;
    const bool teamMatch = bodie::enabled();
    for (const auto& weapon : {bot.combat, bot.stowedWeapon}) {
        if (!weapon.item) continue;
        box.loot.items.push_back({weapon.item,1,-1.f,weapon.magazine,weapon.fireMode});
        if (!teamMatch)
            box.loot.items.push_back({training::rifle(weapon.item)->ammoId,weapon.capacity});
    }
    for (const auto& [ammoId, quantity] : bot.bodieReserveAmmo)
        if (quantity > 0) box.loot.items.push_back({ammoId,quantity});
    if (bot.throwable) box.loot.items.push_back({bot.throwable,1});
    if (bot.firstAidKits) box.loot.items.push_back({601005,static_cast<int>(bot.firstAidKits)});
    box.loot.items.push_back({bot.bagItem,1});
    if(bot.helmet>0.f)box.loot.items.push_back({bot.helmetItem,1,bot.helmet});
    if(bot.vest>0.f)box.loot.items.push_back({bot.vestItem,1,bot.vest});
    ogbg::log::info("ffa-probe","death box recorded; items="+std::to_string(box.loot.items.size())+
        " bot="+ffaBotName(botIndex));
    deathBoxes_.emplace(nextDeathBox_++,std::move(box));
}

void MatchHost::tickFfaDeathBoxes(std::chrono::steady_clock::time_point now){
    for(auto box=deathBoxes_.begin();box!=deathBoxes_.end();){
        if(now>=box->second.expires)box=deathBoxes_.erase(box);
        else ++box;
    }
    for(auto& named:peers_){
        auto& peer=named.second;
        if(!peer.connection||peer.connection->isClosed()||!peer.login||!peer.login->testFfaWorldReady())continue;
        for(auto visible=peer.deathBoxesVisible.begin();visible!=peer.deathBoxesVisible.end();){
            const auto id=visible->first;
            if(!deathBoxes_.count(id)&&peer.connection->testRemoveFfaDeathBox(id))
                visible=peer.deathBoxesVisible.erase(visible);
            else ++visible;
        }
        for(const auto& [id,box]:deathBoxes_){
            const auto revision=peer.deathBoxesVisible.find(id);
            if(revision!=peer.deathBoxesVisible.end()&&revision->second==box.loot.revision)continue;
            if(peer.connection->testSyncFfaDeathBox(id,box.position,box.loot))
                peer.deathBoxesVisible[id]=box.loot.revision;
            break;
        }
    }
}

void MatchHost::recordFfaDeath(Peer& victim,Peer* attacker,std::vector<ffa::PersonalMedal> medals){
    watch::emit("death",watch::Fields().integer("id",victim.id).integer("attacker",attacker?attacker->id:0).str("source","server_death"));
    ++victim.testDeaths;
    const auto victimStreak=std::exchange(victim.killStreak,0);
    if (victim.bodieTeam) {
        if (!attacker || !attacker->bodieTeam ||
            !bodieScores_.recordKill(*attacker->bodieTeam,*victim.bodieTeam)) {
            victim.bodieAssistDamage.clear();
            return;
        }
        awardBodieAssists(victim.bodieAssistDamage,attacker->id,*attacker->bodieTeam,
                          std::chrono::steady_clock::now());
    }
    if (!attacker || attacker == &victim) return;
    awardFfaKill(*attacker,victimStreak,std::move(medals));
}

void MatchHost::recordBodieAssistDamage(const Peer& attacker, bodie::Team victimTeam,
                                        BodieAssistDamage& damage, float amount) {
    if (attacker.bodieTeam && *attacker.bodieTeam != victimTeam && amount > 0.f)
        damage[attacker.id] = std::chrono::steady_clock::now();
}

void MatchHost::awardBodieAssists(BodieAssistDamage& damage, unsigned killerId, bodie::Team killerTeam,
                                  std::chrono::steady_clock::time_point now) {
    if (damage.empty()) return;
    for (auto& [address, peer] : peers_) {
        if (peer.id == killerId || peer.bodieTeam != killerTeam || !peer.ffaAdmitted()) continue;
        const auto hit = damage.find(peer.id);
        if (hit == damage.end() || now - hit->second > kBodieAssistTimeLimit) continue;
        ++peer.testBodieAssists;
        sendFfaMedals(peer,{ffa::PersonalMedal::Assist});
        ogbg::log::info("bodie","assist credited; player=" + std::to_string(peer.id) +
            " assists=" + std::to_string(peer.testBodieAssists));
    }
    damage.clear();
}

void MatchHost::recordFfaBotDeath(std::size_t botIndex, Peer& attacker,
                                  std::vector<ffa::PersonalMedal> medals) {
    const auto now = std::chrono::steady_clock::now();
    auto& victim = ffaBots_[botIndex];
    const auto victimStreak = victim.killStreak;
    const auto watchVictim=kFirstFfaBotId+unsigned(botIndex);
    recordWatchBotCombat(watchVictim,ffaBotName(botIndex));
    watch::emit("death",watch::Fields().integer("id",watchVictim).integer("attacker",attacker.id)
        .str("victim_name",ffaBotName(botIndex)).boolean("bot",true).str("source","server_bot_combat"));
    if (attacker.bodieTeam && bodieScores_.recordKill(*attacker.bodieTeam,bodie::teamForSeat(botIndex)))
        awardBodieAssists(victim.bodieAssistDamage,attacker.id,*attacker.bodieTeam,now);
    scheduleFfaBotRespawn(botIndex,now);
    awardFfaKill(attacker,victimStreak,std::move(medals));
}

void MatchHost::sendFfaMedals(Peer& peer, const std::vector<ffa::PersonalMedal>& medals) {
    if(medals.empty()||!peer.login||!peer.login->testFfaMedals(medals))return;
    std::string ids;
    for(const auto medal:medals)ids+=" "+std::to_string(static_cast<unsigned>(medal));
    ogbg::log::info("ffa-medal","player="+std::to_string(peer.id)+" medals="+ids);
}

void MatchHost::awardFfaKill(Peer& attacker, unsigned victimStreak,
                            std::vector<ffa::PersonalMedal> medals) {
    using Medal = ffa::PersonalMedal;
    ++attacker.testKills;
    const bool firstKill = !std::exchange(ffaFirstKillTaken_,true);
    if(firstKill)medals.push_back(Medal::FirstKill);
    if(const auto shutdown=ffa::shutdownMedal(victimStreak);shutdown!=Medal::None)medals.push_back(shutdown);
    if(!attacker.testRespawnPending){
        const auto streak=++attacker.killStreak;
        if(streak>=2&&streak<=5)medals.push_back(static_cast<Medal>(5+streak));
        if (attacker.bodieTeam && streak == 1 && !firstKill) medals.push_back(Medal::Kill);
        if (attacker.bodieTeam && streak == 6) medals.push_back(Medal::Murderer);
        if(const auto promotion=ffa::promotionMedal(streak);promotion!=Medal::None)medals.push_back(promotion);
    }
    const bool winningKill=attacker.bodieTeam ?
        bodieScores_.points()[bodie::teamIndex(*attacker.bodieTeam)]==bodie::kRoundRules.killLimit :
        attacker.testKills==ffa::RoundRules{}.killLimit;
    if(std::getenv("LITE_CPP_TEST_FFA_ROUND_END")&&winningKill)
        medals.push_back(Medal::LastKill);
    sendFfaMedals(attacker,medals);
}

ffa::OccupiedPeriverkaSpawns MatchHost::occupiedPeriverkaSpawns(std::chrono::steady_clock::time_point now,
                                                               const Peer* spawning) const {
    ffa::OccupiedPeriverkaSpawns occupied{};
    for (std::size_t index = 0; index < occupied.size(); ++index)
        if (now < arenaSpawnReservedUntil_[index])
            ffa::markPeriverkaSpawnOccupancy(occupied,ffa::kPeriverkaSpawns[index]);
    for (const auto& entry : peers_) {
        const auto& peer = entry.second;
        if (&peer == spawning || !peer.connection || !peer.login || peer.lateJoinAtTables ||
            peer.testRespawnPending || !peer.login->testFfaCombatStarted()) continue;
        float position[3]{};
        if (peer.connection->testRemotePosition(position))
            ffa::markPeriverkaSpawnOccupancy(occupied,{position[0],position[1],position[2]});
    }
    return occupied;
}

std::size_t MatchHost::reservePeriverkaSpawn(const Peer& spawning, std::size_t previous) {
    // The packet handler holds MatchHost::mutex_. Reserve the spot before
    // another client can submit its movement and independently deploy.
    const auto now = std::chrono::steady_clock::now();
    if (spawning.bodieTeam) {
        const auto teamFirst = bodie::teamIndex(*spawning.bodieTeam)*bodie::kPlayersPerTeam;
        const auto first = bodie::physicalSeat(teamFirst,bodieSidesSwapped_);
        const auto preferred = spawning.bodieSeat.value_or(teamFirst) % bodie::kPlayersPerTeam;
        for (std::size_t slot = 0; slot < bodie::kPlayersPerTeam; ++slot) {
            const auto index = first+(preferred+slot)%bodie::kPlayersPerTeam;
            if (now < arenaSpawnReservedUntil_[index]) continue;
            bool occupied = false;
            for (const auto& [address, peer] : peers_) {
                if (&peer==&spawning || !peer.connection || peer.testRespawnPending) continue;
                float position[3]{};
                if (!peer.connection->testRemotePosition(position)) continue;
                const auto& spawn=bodie::kSpawns[index];
                if (std::hypot(position[0]-spawn.x, position[1]-spawn.y)<140.f &&
                    std::abs(position[2]-spawn.z)<160.f) { occupied=true; break; }
            }
            if (occupied) continue;
            const auto& spawn = bodie::kSpawns[index];
            for (const auto& bot : ffaBots_) {
                if (!bot.motion.valid || bot.health <= 0.f) continue;
                const auto& position = bot.motion.location;
                if (std::hypot(position[0] - spawn.x, position[1] - spawn.y) < 140.f &&
                    std::abs(position[2] - spawn.z) < 160.f) { occupied = true; break; }
            }
            if (occupied) continue;
            arenaSpawnReservedUntil_[index]=now+std::chrono::seconds(2);
            return index;
        }
        return ffa::kNoPeriverkaSpawn;
    }
    auto occupied = occupiedPeriverkaSpawns(now,&spawning);
    for (const auto& bot : ffaBots_) {
        if (bot.health > 0.f && bot.spawn != ffa::kNoPeriverkaSpawn)
            ffa::markPeriverkaSpawnOccupancy(occupied,{bot.motion.location[0],bot.motion.location[1],bot.motion.location[2]});
    }
    const auto index = ffa::randomFreePeriverkaSpawn(arenaSpawnRandom_,occupied,previous);
    if (index != ffa::kNoPeriverkaSpawn) arenaSpawnReservedUntil_[index] = now + std::chrono::seconds(5);
    return index;
}

void MatchHost::updateFfaBotFill() {
    const auto humans = static_cast<std::size_t>(std::count_if(peers_.begin(), peers_.end(),
        [](const auto& entry){return entry.second.ffaAdmitted();}));
    const auto vacancies = kFfaBotFillTarget - (std::min)(kFfaBotFillTarget, humans);
    const auto desired = (std::min)(ffaBotFillLimit_, vacancies);
    if (desired == ffaBotCount_) return;
    for (std::size_t i = desired; i < ffaBotCount_; ++i) {
        auto& bot = ffaBots_[i];
        FfaBot idle;
        idle.kills = bot.kills;
        idle.deaths = bot.deaths;
        idle.appearance = bot.appearance;
        bot = std::move(idle);
        ffaBotRetiring_[i] = true;
        ffaBotNoise_.erase(kFirstFfaBotId+static_cast<unsigned>(i));
    }
    ffaBotCount_ = desired;
    if (ffaBotTickOffset_ >= desired) ffaBotTickOffset_ = 0;
    ogbg::log::info("ffa-bot", "Periverka bot fill; humans=" + std::to_string(humans) +
        " bots=" + std::to_string(ffaBotCount_));
}

void MatchHost::updateBodieBotFill() {
    bodie::SeatOccupancy desired{};
    desired.fill(true);
    std::array<unsigned, 2> humans{};
    for (const auto& entry : peers_) {
        const auto& peer = entry.second;
        if (!peer.ffaAdmitted() || !peer.bodieSeat) continue;
        const auto seat = *peer.bodieSeat;
        desired[seat] = false;
        ++humans[bodie::teamIndex(*peer.bodieTeam)];
    }
    if (!humans[0] && !humans[1]) desired.fill(false);
    if (desired == bodieActiveBots_) return;
    for (std::size_t seat = 0; seat < desired.size(); ++seat) {
        if (desired[seat] || !bodieActiveBots_[seat]) continue;
        auto& bot = ffaBots_[seat];
        FfaBot idle;
        idle.kills = bot.kills;
        idle.deaths = bot.deaths;
        idle.appearance = bot.appearance;
        bot = std::move(idle);
        ffaBotRetiring_[seat] = true;
        ffaBotNoise_.erase(kFirstFfaBotId + static_cast<unsigned>(seat));
    }
    bodieActiveBots_ = desired;
    const auto blueBots = std::count(desired.begin(), desired.begin() + bodie::kPlayersPerTeam, true);
    const auto redBots = std::count(desired.begin() + bodie::kPlayersPerTeam, desired.end(), true);
    ogbg::log::info("bodie", "team fill blue: humans=" + std::to_string(humans[0]) +
        " bots=" + std::to_string(blueBots) + "; red: humans=" + std::to_string(humans[1]) +
        " bots=" + std::to_string(redBots));
}

bool MatchHost::retireFfaBotPresentation(unsigned id,std::chrono::steady_clock::time_point now) {
    bool retired = true;
    for (auto& entry : peers_) {
        auto& peer = entry.second;
        if (!peer.login || !peer.sees(id)) continue;
        if (!peer.connection || peer.connection->isClosed()) {
            peer.observed.erase(id);
            continue;
        }
        if (now < peer.nextBotPresentation) {
            retired = false;
            continue;
        }
        peer.nextBotPresentation = now + kFfaBotPresentationInterval;
        if (peer.login->testCloseRemotePawn(id)) peer.observed.erase(id);
        else retired = false;
    }
    return retired;
}

void MatchHost::tickFfaBots(std::chrono::steady_clock::time_point now, bool fighting) {
    const bool bodieTargets = bodie::enabled();
    const bool showBots = bodieTargets ? !testFfaRoundFinished_ &&
        testFfaClockStart_ != std::chrono::steady_clock::time_point{} : fighting;
    for (std::size_t i = 0; i < ffaBotRetiring_.size(); ++i) {
        if (ffaBotRetiring_[i] && retireFfaBotPresentation(kFirstFfaBotId+static_cast<unsigned>(i),now))
            ffaBotRetiring_[i] = false;
    }
    if (ffaBotNavigationBuild_.valid() &&
        ffaBotNavigationBuild_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            auto graph = ffaBotNavigationBuild_.get();
            if (graph.size()) {
                ffaBotNavigation_ = std::move(graph);
                // Node IDs belong to one graph. Any route constructed during
                // precomputation must start from the bot's current position.
                for (auto& bot : ffaBots_) {
                    bot.routeSearch = {};
                    bot.planning = false;
                    bot.route.clear();
                    bot.nextWaypoint = 0;
                    bot.routeDestination.reset();
                }
                ogbg::log::info("ffa-bot", "arena navigation ready; walkable points=" + std::to_string(ffaBotNavigation_.size()));
            }
        } catch (const std::exception& error) {
            ogbg::log::warn("ffa-bot", std::string("arena navigation precomputation failed: ") + error.what());
        }
    }
    if (!ffaBotCount_ && ffaBotProjectiles_.empty()) return;
    const auto world=std::find_if(peers_.begin(),peers_.end(),[&](const auto& entry){
        const auto& peer = entry.second;
        if (bodieTargets) return peer.ffaAdmitted() && peer.login->testFfaSpawnReady();
        return ffaBotFillEnabled_ ? peer.ffaAdmitted() : peer.connection && !peer.connection->isClosed();
    });
    tickFfaBotProjectiles(now, fighting,
        world == peers_.end() ? nullptr : world->second.connection.get());
    if (!ffaBotCount_ || world == peers_.end()) return;
    if (fighting && now >= nextFfaBotNoiseSample_) {
        nextFfaBotNoiseSample_ = now + kFfaBotThinkInterval;
        gatherFfaBotNoise(now);
    }
    auto updatesLeft = kFfaBotUpdatesPerTick;
    const auto first = ffaBotTickOffset_;
    for(std::size_t index=0;index<ffaBotCount_;++index){
        const auto i = (first + index) % ffaBotCount_;
        if (ffaBotRetiring_[i] || (bodieTargets && !bodieActiveBots_[i])) continue;
        auto& bot=ffaBots_[i];
        const bool spreadAcrossFloors = ffaBotFillEnabled_ || ffaBotCount_ >= ffa::kPeriverkaBotCount;
        const unsigned id=kFirstFfaBotId+static_cast<unsigned>(i);
        const bool respawn=bot.health<=0.f&&now>=bot.respawnAt;
        const bool retireCorpse=bot.health<=0.f&&now+kFfaBotCorpseRetireLead>=bot.respawnAt;
        if (!showBots || retireCorpse) {
            const bool retired = retireFfaBotPresentation(id,now);
            if (!showBots || !retired) continue;
        }
        const bool firstSpawn = bot.spawn == ffa::kNoPeriverkaSpawn;
        if (respawn || firstSpawn) {
            if (bodieTargets && firstSpawn && now < nextBodieBotSpawn_) continue;
            std::size_t spawn = ffa::kNoPeriverkaSpawn;
            if (bodieTargets) {
                spawn = bodie::physicalSeat(i,bodieSidesSwapped_);
            } else {
                std::array<std::size_t, ffa::kMaxPeriverkaBotCount> spawns{};
                for (std::size_t j = 0; j < spawns.size(); ++j) spawns[j] = ffaBots_[j].spawn;
                auto occupied=occupiedPeriverkaSpawns(now);
                for(const auto& other:ffaBots_){
                    if(!other.motion.valid||other.health<=0.f)continue;
                    const auto& p=other.motion.location;
                    ffa::markPeriverkaSpawnOccupancy(occupied,{p[0],p[1],p[2]});
                }
                spawn = spreadAcrossFloors
                    ? ffa::randomPeriverkaBotFloorSpawn(ffaBotRandom_, spawns, i, occupied)
                    : ffa::randomPeriverkaBotSpawn(ffaBotRandom_, spawns, i, occupied);
                if (spawn == ffa::kNoPeriverkaSpawn && (ffaBotFillEnabled_ || ffaBotCount_ > ffa::kPeriverkaBotCount))
                    spawn = ffa::randomFreePeriverkaSpawn(ffaBotRandom_, occupied, bot.spawn);
            }
            if (spawn == ffa::kNoPeriverkaSpawn) continue;

            FfaBot next;
            next.kills = bot.kills;
            next.deaths = bot.deaths;
            if (bodieTargets) chooseBodieBotLoadout(next,i,id);
            else {
                int best=(std::numeric_limits<int>::max)();
                for (int attempt=0; attempt<8; ++attempt) {
                    const auto candidate=training::randomBotAppearance(ffaBotRandom_);
                    int similarity=0;
                    for (const auto& other:ffaBots_)
                        if (other.appearance) similarity+=training::botAppearanceSimilarity(candidate,*other.appearance);
                    if (similarity<best) {
                        best=similarity;
                        next.appearance=candidate;
                    }
                }
                next.combat = randomBotWeapon(kFfaBotPrimaryWeapons, bot.combat.item, ffaBotRandom_, id*10ULL+4);
                next.stowedWeapon = randomBotWeapon(kFfaBotSidearms, bot.stowedWeapon.item, ffaBotRandom_, id*10ULL+5);
            }
            next.throwable = std::bernoulli_distribution(.5)(ffaBotRandom_) ? 602004 : 602003;
            next.nextThrowCheck = now + std::chrono::seconds(5);
            const auto outfit = bodieTargets
                ? FfaBotEquipment{bodie::kStartingBackpack, bodie::kStartingHelmet, bodie::kStartingVest}
                : ffaBotEquipment(i,spreadAcrossFloors);
            next.bagItem = outfit.bag;
            next.helmetItem = outfit.helmet;
            next.vestItem = outfit.vest;
            next.helmet = static_cast<float>(training::equipmentMaxDurability(next.helmetItem));
            next.vest = static_cast<float>(training::equipmentMaxDurability(next.vestItem));
            if (bodieTargets) {
                for (const auto item : {next.combat.item, next.stowedWeapon.item}) {
                    const auto ammoId = training::rifle(item)->ammoId;
                    next.bodieReserveAmmo.try_emplace(ammoId,bodie::revivalAmmo(ammoId));
                }
            }
            next.spawn = spawn;
            const auto& point = bodieTargets ? bodie::kSpawns[spawn] : ffa::kPeriverkaSpawns[spawn];
            next.motion.location[0]=point.x;next.motion.location[1]=point.y;next.motion.location[2]=point.z;
            next.motion.valid=true;next.motion.mode=1;
            if (bodieTargets) next.motion.view = bodie::teamForSeat(spawn) == bodie::Team::Red ? 0x80000000u : 0;
            next.nextThink=now+kFfaBotPresentationInterval;
            if (bodieTargets && respawn)
                next.invulnerableUntil = now + std::chrono::seconds(bodie::kRespawnProtection);
            bot = next;
            if (bodieTargets && firstSpawn) nextBodieBotSpawn_ = now + kBodieBotSpawnInterval;
            ogbg::log::info("ffa-bot", std::string(ffaBotName(i)) +
                (respawn ? " respawned at " : " spawned at ") + std::to_string(point.x) +
                "," + std::to_string(point.y) + "," + std::to_string(point.z) +
                (bodieTargets ? " team=" + std::to_string(static_cast<unsigned>(bodie::teamForSeat(i))) : ""));
        }
        if(bot.health<=0.f)continue;
        const auto& position=bot.motion.location;
        ffa::RemoteWeapons weapons;
        for (const auto& weapon : {bot.combat, bot.stowedWeapon})
            if (weapon.item) weapons.emplace(weapon.item / 1000 == 106 ? "SubSlot" : "MainSlot1",
                ffa::RemoteWeapon{weapon.item,weapon.instance,
                    weapon.instance == bot.combat.instance && bot.healAt == std::chrono::steady_clock::time_point{},{}});
        for(auto& entry:peers_){
            auto& peer=entry.second;
            if(!peer.connection||peer.connection->isClosed()||!peer.login||
               !(bodieTargets ? peer.login->testFfaSpawnReady() : peer.login->testFfaCombatStarted())||
               peer.lateJoinAtTables)continue;
            auto& seen=peer.observed[id];
            if(!seen.spawned){
                if(now<peer.nextBotPresentation)continue;
                peer.nextBotPresentation=now+kFfaBotPresentationInterval;
                const net::UeNetConnection::FfaEquipmentSnapshot equipment{
                    {8,{bot.bagItem,id*10ULL+1}},{9,{bot.helmetItem,id*10ULL+2}},{10,{bot.vestItem,id*10ULL+3}}
                };
                const auto team = bodieTargets ? static_cast<unsigned>(bodie::teamForSeat(i)) : 0;
                if(!peer.login->testSpawnRemotePawn(ffaBotName(i),position,id,equipment,false,&*bot.appearance,team))continue;
                seen.spawned=true;
                peer.login->testUpdateRemoteMotion(bot.motion,id,true);
                ogbg::log::info("ffa-bot",std::string(ffaBotName(i))+" replicated to player="+std::to_string(peer.id));
            }
            if (now < bot.invulnerableUntil && seen.bodieProtectionShownUntil != bot.invulnerableUntil) {
                const auto remaining = std::chrono::duration<float>(bot.invulnerableUntil - now).count();
                if (peer.login->publishBodieRespawnProtection(remaining, id))
                    seen.bodieProtectionShownUntil = bot.invulnerableUntil;
            }
            if(seen.weapons!=weapons){
                // Pace initial weapon actors separately from the pawn.
                if(seen.weapons.empty()){
                    if(now<peer.nextBotPresentation)continue;
                    peer.nextBotPresentation=now+kFfaBotPresentationInterval;
                }
                if(!peer.login->testUpdateRemoteWeapons(weapons,1,id))continue;
                seen.weapons=weapons;
            }
            peer.login->syncRemoteBoost(bot.healAt == std::chrono::steady_clock::time_point{} ? -1 : 12,id);
            if((seen.health||bot.health<100.f)&&seen.health!=bot.health&&peer.login->testUpdateRemoteHealth(bot.health,id))
                seen.health=bot.health;
        }
        if(fighting && updatesLeft && now>=bot.nextThink){
            const auto elapsed = bot.nextThink == std::chrono::steady_clock::time_point{}
                ? kFfaBotThinkInterval : now - (bot.nextThink - kFfaBotThinkInterval);
            const auto stepSeconds = (std::min)(.2f, std::chrono::duration<float>(elapsed).count());
            bot.nextThink = now + kFfaBotThinkInterval;
            ffaBotTickOffset_ = (i + 1) % ffaBotCount_;
            --updatesLeft;
            updateFfaBot(i,now,stepSeconds,*world->second.connection);
        }
        bot.combat.firing=now<bot.fireUntil;
        for(auto& entry:peers_){
            auto& observer=entry.second;
            if(observer.connection&&!observer.connection->isClosed()&&observer.login&&observer.seesArmedBot(id)) {
                const auto& weapons = observer.observed.at(id).weapons;
                const auto active = std::find_if(weapons.begin(),weapons.end(),[&](const auto& slot){
                    return slot.second.active && slot.second.instance == bot.combat.instance;
                });
                if(active != weapons.end()) observer.login->testUpdateRemoteCombat(bot.combat,id);
            }
        }
    }
}

void MatchHost::gatherFfaBotNoise(std::chrono::steady_clock::time_point now) {
    for (auto it = ffaBotNoise_.begin(); it != ffaBotNoise_.end();) {
        if (now - it->second.heardAt > kFfaBotNoiseLifetime) it = ffaBotNoise_.erase(it);
        else ++it;
    }
    for (auto& entry : peers_) {
        auto& peer = entry.second;
        if (!peer.connection || !peer.login || peer.lateJoinAtTables || peer.testRespawnPending ||
            !peer.login->testFfaCombatStarted()) continue;
        const auto combat = peer.connection->testRemoteCombat();
        if (!combat || !combat->fireSequence) continue;
        auto& previous = peer.ffaBotObservedFireSequence;
        if (previous == combat->fireSequence) continue;
        previous = combat->fireSequence;
        float point[3]{};
        if (peer.connection->testRemotePosition(point))
            ffaBotNoise_[peer.id] = {{point[0], point[1], point[2]}, now};
    }
}

bool MatchHost::stepFfaBot(FfaBot& bot, float stepSeconds, net::UeNetConnection& world,
                           const ffa::Spawn& waypoint, float speed) {
    auto& position = bot.motion.location;
    const ffa::Spawn here{position[0], position[1], position[2]};
    const float distance = ffa::botHorizontalDistance(here, waypoint);
    if (distance < 1.f || stepSeconds <= 0.f) return false;
    // Sprinting can use several collision-checked steps in one AI update.
    const float stride = (std::min)(distance, speed * stepSeconds);
    const unsigned parts = static_cast<unsigned>(std::ceil(stride / kFfaBotMaxStride));
    float destination[]{position[0],position[1],position[2]};
    unsigned walked = 0;
    for (unsigned part = 1; part <= parts; ++part) {
        const float fraction = (stride * part) / (distance * parts);
        const float x = here.x + (waypoint.x - here.x)*fraction;
        const float y = here.y + (waypoint.y - here.y)*fraction;
        float nextPosition[3]{};
        if (!ffaBotNavigation_.contains(x, y) || !world.movePeriverkaBot(destination,x,y,nextPosition)) break;
        std::copy_n(nextPosition,3,destination);
        ++walked;
    }
    if (!walked) return false;
    const ffa::Spawn next{destination[0], destination[1], destination[2]};
    const bool occupied = std::any_of(ffaBots_.begin(), ffaBots_.end(), [&](const FfaBot& other) {
        if (&other == &bot || other.health <= 0.f || !other.motion.valid) return false;
        const auto& p = other.motion.location;
        const ffa::Spawn nearby{p[0], p[1], p[2]};
        const float separation = ffa::botHorizontalDistance(next, nearby);
        return std::abs(p[2] - next.z) < 120.f && separation < 78.f &&
               separation < ffa::botHorizontalDistance(here, nearby);
    });
    if (occupied) return false;
    for (int axis = 0; axis < 3; ++axis) {
        bot.motion.velocity[axis] = (destination[axis] - position[axis]) / stepSeconds;
        position[axis] = destination[axis];
    }
    bot.movementYaw = std::atan2(next.y - here.y, next.x - here.x);
    return true;
}

bool MatchHost::steerFfaBot(FfaBot& bot, std::chrono::steady_clock::time_point now, float stepSeconds,
                            net::UeNetConnection& world, float heading, float turn) {
    if (now >= bot.nextSteeringTurn) {
        bot.steeringSide = bot.steeringSide ? -bot.steeringSide :
            (std::bernoulli_distribution{}(ffaBotRandom_) ? 1 : -1);
        bot.nextSteeringTurn = now + std::chrono::milliseconds(
            std::uniform_int_distribution<int>(380,1250)(ffaBotRandom_));
    }
    const auto steer = [&](int side) {
        const auto& position = bot.motion.location;
        const float angle = heading + static_cast<float>(side) * turn;
        const ffa::Spawn waypoint{position[0] + 100.f*std::cos(angle),
                                  position[1] + 100.f*std::sin(angle), position[2]};
        return stepFfaBot(bot, stepSeconds, world, waypoint,
                          bot.evadingCrouched ? kFfaBotCrouchSpeed : kFfaBotStrafeSpeed);
    };
    if (steer(bot.steeringSide)) return true;
    if (!steer(-bot.steeringSide)) return false;
    bot.steeringSide = -bot.steeringSide;
    bot.nextSteeringTurn = now + std::chrono::milliseconds(1150);
    return true;
}

bool MatchHost::moveFfaBot(FfaBot& bot, std::chrono::steady_clock::time_point now, float stepSeconds,
                           net::UeNetConnection& world, const ffa::Spawn& goal) {
    const auto& position = bot.motion.location;
    const ffa::Spawn here{position[0], position[1], position[2]};
    const auto step = [&](const ffa::Spawn& from, float x, float y, ffa::Spawn& result) {
        const float fromPosition[]{from.x, from.y, from.z};
        float toPosition[3]{};
        if (!world.movePeriverkaBot(fromPosition, x, y, toPosition)) return false;
        result = {toPosition[0], toPosition[1], toPosition[2]};
        return true;
    };
    const auto move = [&](const ffa::Spawn& waypoint) {
        return stepFfaBot(bot, stepSeconds, world, waypoint,
                          bot.rushing ? kFfaBotSprintSpeed : kFfaBotPursuitSpeed);
    };
    const bool teamMatch = bodie::enabled();
    const auto clearRoute = [&] {
        bot.route.clear();
        bot.nextWaypoint = 0;
        bot.planning = false;
        bot.routeSearch = {};
        bot.routeDestination.reset();
        bot.blockedSince = {};
    };
    if (bot.routeDestination && now >= bot.nextRoute &&
        (ffa::botHorizontalDistance(*bot.routeDestination, goal) > 320.f ||
         std::abs(bot.routeDestination->z - goal.z) > 100.f))
        clearRoute();
    if (!bot.planning && bot.route.empty()) {
        if (std::abs(goal.z - here.z) < 85.f && move(goal)) return true;
        if (now < bot.nextRoute) return false;
        bot.nextRoute = now + std::chrono::seconds(1);
        bot.routeDestination = goal;
        bot.planning = ffaBotNavigation_.begin(bot.routeSearch, here, goal, step);
        if (!bot.planning) {
            bot.patrolDestination.reset();
            return false;
        }
    }
    if (bot.planning) {
        constexpr unsigned uncachedNodesPerUpdate = 3;
        const auto status = ffaBotNavigation_.advance(bot.routeSearch, bot.route, uncachedNodesPerUpdate, step);
        if (status == ffa::PeriverkaBotNavigation::Status::Searching) return false;
        bot.planning = false;
        bot.routeSearch = {};
    }
    while (bot.nextWaypoint < bot.route.size() &&
           ffa::botHorizontalDistance(here, bot.route[bot.nextWaypoint]) < 10.f &&
           std::abs(here.z - bot.route[bot.nextWaypoint].z) < 48.f) ++bot.nextWaypoint;
    if (bot.nextWaypoint == bot.route.size()) {
        clearRoute();
        bot.patrolDestination.reset();
        bot.nextRoute = now + std::chrono::milliseconds(250);
        return false;
    }
    // Follow the farthest reachable point in a short window. Committing to
    // that point avoids braking and changing heading at every grid cell.
    if (teamMatch) {
        constexpr float lookAheadDistance = 190.f;
        const auto last = (std::min)(bot.nextWaypoint + 3, bot.route.size() - 1);
        for (auto index = last; index > bot.nextWaypoint; --index) {
            const auto& waypoint = bot.route[index];
            const float length = ffa::botHorizontalDistance(here, waypoint);
            if (length > lookAheadDistance || length < 10.f) continue;
            const auto samples = static_cast<unsigned>(std::ceil(length / kFfaBotMaxStride));
            auto positionOnSegment = here;
            for (unsigned sample = 1; sample <= samples; ++sample) {
                const float fraction = static_cast<float>(sample) / samples;
                const float x = here.x + (waypoint.x - here.x) * fraction;
                const float y = here.y + (waypoint.y - here.y) * fraction;
                ffa::Spawn next{};
                if (!step(positionOnSegment, x, y, next)) break;
                positionOnSegment = next;
                if (sample == samples && std::abs(next.z - waypoint.z) < 30.f) {
                    bot.nextWaypoint = index;
                    break;
                }
            }
        }
    }
    if (move(bot.route[bot.nextWaypoint])) {
        bot.blockedSince = {};
        return true;
    }
    if (bot.blockedSince == std::chrono::steady_clock::time_point{}) bot.blockedSince = now;
    if (now - bot.blockedSince >= std::chrono::milliseconds(750)) {
        clearRoute();
        bot.nextRoute = now + std::chrono::milliseconds(250);
    }
    return false;
}

void MatchHost::observeFfaBotDifficulty(Peer& peer, std::chrono::steady_clock::time_point now,
                                        bool fighting) {
    if (!peer.connection) return;
    auto& connection = *peer.connection;
    const bool combatReady = battleRoyale_ ? fighting :
        peer.login && peer.login->testFfaCombatStarted() && !peer.lateJoinAtTables &&
        !peer.testRespawnPending && !peer.testRespawnWeaponsPending && !peer.hasRespawnProtection(now);
    const bool shouldSampleView = now >= peer.nextBotDifficultySample;
    if (!fighting) peer.botDifficulty.observeView(now,false,0);
    if (fighting && shouldSampleView) {
        peer.nextBotDifficultySample = now + std::chrono::milliseconds(85);
        std::optional<ffa::RemoteMotion> motion;
        float eye[3]{};
        {
            std::lock_guard<std::recursive_mutex> lock(connection.mutex_);
            if (combatReady &&
                connection.remoteMotion_.valid && connection.remoteMotionReceived_ <= now &&
                now - connection.remoteMotionReceived_ <= std::chrono::milliseconds(120) &&
                connection.testRemotePosition(eye))
                motion = connection.remoteMotion_;
        }

        unsigned visibleBot = 0;
        float alignment = 0.f;
        if (motion) {
            eye[2] += motion->pose() == 1 || motion->pose() == 4 ? 36.f :
                motion->pose() == 2 || motion->pose() == 5 ? 14.f : 60.f;
            constexpr double radians = 6.283185307179586 / 65536.;
            const auto yaw = (motion->view >> 16)*radians;
            const auto pitch = (motion->view & 0xffffu)*radians;
            const double forward[]{std::cos(pitch)*std::cos(yaw),std::cos(pitch)*std::sin(yaw),std::sin(pitch)};
            constexpr float inForwardView = .9063078f; // 25 degrees
            constexpr float withinAim = .9862856f; // 9.5 degrees
            const auto consider = [&](unsigned id, const float (&chest)[3]) {
                const float dx = chest[0]-eye[0], dy = chest[1]-eye[1], dz = chest[2]-eye[2];
                const auto range = std::hypot(dx,dy,dz);
                if (range < 150.f || range > 4500.f) return true;
                const auto facing = static_cast<float>((forward[0]*dx + forward[1]*dy + forward[2]*dz)/range);
                if (facing < inForwardView) return true;
                const bool visible = battleRoyale_ ?
                    battleRoyaleBots_.visible(battleRoyaleMap_,{eye[0],eye[1],eye[2]},{chest[0],chest[1],chest[2]}) :
                    connection.ffaPointVisible(eye,chest);
                if (!visible) return true;
                // With two visible opponents the first-shot target is ambiguous.
                if (visibleBot) { visibleBot = 0; return false; }
                visibleBot = id;
                alignment = facing;
                return true;
            };
            if (battleRoyale_) {
                for (const auto& [id, seen] : peer.observed) {
                    if (!seen.spawned || !erangel::BotPopulation::isBotId(id)) continue;
                    const auto* bot = battleRoyale_->player(id);
                    if (!bot || bot->phase != BattleRoyaleRound::PlayerPhase::Landed) continue;
                    const auto& p = bot->position;
                    const float chest[]{p.x,p.y,p.z+30.f};
                    if (!consider(id,chest)) break;
                }
            } else for (std::size_t i = 0; i < ffaBotCount_; ++i) {
                const auto& bot = ffaBots_[i];
                const auto id = kFirstFfaBotId + static_cast<unsigned>(i);
                if (bot.health <= 0.f || !bot.motion.valid || !peer.seesArmedBot(id)) continue;
                if (peer.bodieTeam && *peer.bodieTeam == bodie::teamForSeat(i)) continue;
                const auto& p = bot.motion.location;
                const float chest[]{p[0],p[1],p[2]+(bot.evadingCrouched?2.f:30.f)};
                if (!consider(id,chest)) break;
            }
            peer.botDifficulty.observeView(now,true,visibleBot,alignment >= withinAim);
        } else {
            peer.botDifficulty.observeView(now,false,0);
        }
    }
    bool arenaEntered;
    {
        std::lock_guard<std::recursive_mutex> lock(connection.mutex_);
        arenaEntered = battleRoyale_ ? fighting :
            fighting && !peer.lateJoinAtTables && connection.periverkaInitialFightSpawnSent_;
        for (const auto& fire : connection.periverkaObservedFires_) {
            if (!fire.acceptedWhileFiring || fire.when <= peer.botDifficultyFireThrough || fire.when > now) continue;
            const bool sampled = peer.botDifficulty.observeFire(fire.when,fire.weaponInstance,fire.id);
            if (std::getenv("LITE_CPP_TEST_FFA_HIT_TRACE"))
                ogbg::log::info("ffa-bot-difficulty","accepted attack="+std::to_string(fire.id)+
                    " player="+std::to_string(peer.id)+" eligible="+std::to_string(sampled));
        }
    }
    peer.botDifficultyFireThrough = now;
    ffa::PeriverkaBotDifficulty::Measurements evidence;
    if (peer.botDifficulty.updateArcade(now,arenaEntered,evidence)) {
        ogbg::log::info("ffa-bot-difficulty","player="+std::to_string(peer.id)+
            " level="+std::to_string(peer.botDifficulty.level())+" eligibleShots="+std::to_string(evidence.shots)+
            " hitFraction="+std::to_string(evidence.accuracy)+" reactionSamples="+std::to_string(evidence.reactions)+
            " medianReactionMs="+std::to_string(evidence.medianReaction.count()));
    }
}

void MatchHost::startFfaBotReload(FfaBot& bot, std::chrono::steady_clock::time_point now, bool teamMatch) {
    if (bot.combat.reloading || bot.combat.magazine == bot.combat.capacity) return;
    auto rounds = bot.combat.capacity - bot.combat.magazine;
    if (teamMatch) {
        const auto ammoId = training::rifle(bot.combat.item)->ammoId;
        rounds = (std::min)(rounds,bot.bodieReserveAmmo.at(ammoId));
        if (rounds == 0) return;
    }
    bot.combat.reloading = true;
    bot.combat.ammoToReload = rounds;
    ++bot.combat.reloadSequence;
    bot.roundsInBurst = 0;
    const float seconds = training::weaponReloadDuration(bot.combat.item, bot.combat.magazine != 0);
    bot.reloadAt = now + std::chrono::milliseconds(static_cast<int>(1000.f * (std::max)(.5f,seconds)));
}

bool MatchHost::updateFfaBotAid(FfaBot& bot, std::chrono::steady_clock::time_point now, bool seesEnemy) {
    using Time = std::chrono::steady_clock::time_point;
    constexpr auto duration = std::chrono::seconds(6);
    constexpr auto quiet = std::chrono::seconds(2);
    if (seesEnemy) bot.lastEnemy = now;
    if (bot.healAt != Time{}) {
        if (seesEnemy || bot.lastDamage >= bot.healAt - duration) bot.healAt = {};
        else if (now >= bot.healAt) {
            bot.health = (std::max)(bot.health,75.f);
            --bot.firstAidKits;
            bot.healAt = {};
        }
        if (bot.healAt == Time{}) {
            bot.nextShot = (std::max)(bot.nextShot,now + std::chrono::milliseconds(450));
            return false;
        }
        return true;
    }
    if (!bot.firstAidKits || bot.health <= 0.f || bot.health > 55.f || bot.combat.reloading ||
        now - (std::max)(bot.lastDamage,bot.lastEnemy) < quiet) return false;
    bot.healAt = now + duration;
    return true;
}

bool MatchHost::throwFfaBotProjectile(std::size_t botIndex, const ffa::ReportedImpact& impact,
                                    std::chrono::steady_clock::time_point now, net::UeNetConnection& world) {
    auto& bot = ffaBots_[botIndex];
    bot.nextThrowCheck = now + std::chrono::seconds(4);
    if (impact.distance < 850.f || impact.distance > 2600.f || std::abs(impact.point[2]-impact.origin[2]) > 230.f ||
        !std::bernoulli_distribution(.35)(ffaBotRandom_)) return false;
    auto& projectile = ffaBotProjectiles_.emplace_back();
    auto& event = projectile.event;
    projectile.bot = botIndex;
    projectile.simulatedAt = now;
    projectile.fuseAt = now + std::chrono::seconds(bot.throwable == 602004 ? 3 : 4);
    event.sourceActor = ++ffaBotProjectileSerial_;
    event.item = bot.throwable;
    constexpr float flightTime = .8f;
    for (int axis = 0; axis < 3; ++axis) {
        event.position[axis] = impact.origin[axis] + 40.f * impact.direction[axis];
        event.velocity[axis] = (impact.point[axis]-event.position[axis]) / flightTime;
    }
    event.velocity[2] += .5f * 980.f * flightTime;
    if (!world.ffaPointVisible(impact.origin,event.position)) {
        ffaBotProjectiles_.pop_back();
        return false;
    }
    projectile.motion.position = {event.position[0],event.position[1],event.position[2]};
    projectile.motion.velocity = {event.velocity[0],event.velocity[1],event.velocity[2]};
    const auto id = kFirstFfaBotId + static_cast<unsigned>(botIndex);
    for (auto& [address, peer] : peers_)
        if (peer.connection && peer.sees(id)) peer.connection->receiveFfaProjectileEvent(event,id);
    ogbg::log::info("ffa-bot",std::string(ffaBotName(botIndex))+" threw item="+std::to_string(event.item));
    bot.throwable = 0;
    bot.roundsInBurst = 0;
    bot.nextShot = now + std::chrono::milliseconds(850);
    return true;
}

void MatchHost::tickFfaBotProjectiles(std::chrono::steady_clock::time_point now, bool fighting,
                                     net::UeNetConnection* world) {
    using Connection = net::UeNetConnection;
    using Event = Connection::FfaProjectileEvent;
    using namespace training::collision;
    constexpr ProjectileMotionConfig motionConfig{{0,0,-980},4,.4f,.7f,2.5f,.01f,.01f,50};
    const bool teamMatch = bodie::enabled();
    for (auto it = ffaBotProjectiles_.begin(); it != ffaBotProjectiles_.end();) {
        auto& projectile = *it;
        auto& event = projectile.event;
        const auto botIndex = projectile.bot;
        const auto id = kFirstFfaBotId + static_cast<unsigned>(botIndex);
        const auto team = bodie::teamForSeat(botIndex);
        const auto publish = [&](Event::Stage stage) {
            event.stage = stage;
            for (auto& [address, peer] : peers_)
                if (peer.connection) peer.connection->receiveFfaProjectileEvent(event,id);
        };
        bool valid = world && fighting;
        if (valid && event.stage == Event::Launch) {
            const auto sweep = [&](Vec3 a, Vec3 b, float radius) {
                return world->sweepFfaProjectile(a,b,radius);
            };
            const float step = (std::min)(.15f,std::chrono::duration<float>(now-projectile.simulatedAt).count());
            auto config = motionConfig;
            config.stopOnImpact = event.item == 602003;
            valid = advanceProjectile(projectile.motion,config,step,sweep);
            projectile.simulatedAt = now;
            if (valid && config.stopOnImpact && projectile.motion.stopped) projectile.fuseAt = now;
            if (valid && now >= projectile.fuseAt) {
                // A Molotov needs actual level contact before it creates fire.
                valid = !config.stopOnImpact || projectile.motion.stopped;
                if (valid) {
                    const auto& p = projectile.motion.position;
                    event.position[0]=p.x;event.position[1]=p.y;event.position[2]=p.z;
                    projectile.retireAt = now + std::chrono::seconds(event.item == 602003 ? 10 : 1);
                    projectile.nextBurn = now;
                    publish(Event::Explode);
                }
            }
        }
        if (!valid || (event.stage == Event::Explode && now >= projectile.retireAt)) {
            publish(Event::Retire);
            it = ffaBotProjectiles_.erase(it);
            continue;
        }
        if (event.stage != Event::Explode || now < projectile.nextBurn) {
            ++it;
            continue;
        }
        const bool fire = event.item == 602003;
        projectile.nextBurn = fire ? now + std::chrono::seconds(1) : projectile.retireAt;
        const Connection::FfaBlast blast{event.sourceActor,event.item,event.position[0],event.position[1],event.position[2]};
        const auto damageAt = [&](const float (&position)[3],float radius,float halfHeight) {
            if (!fire) return world->ffaBlastDamageAt(blast,position,radius,halfHeight).value_or(0.f);
            return std::hypot(position[0]-blast.x,position[1]-blast.y,position[2]-blast.z) <= 500.f &&
                world->ffaEffectVisibleAt(event.position,position,radius,halfHeight) ? training::kMolotovBurnDamage : 0.f;
        };
        const auto announceDeath = [&](const char* victim, unsigned victimId, float damage) {
            auto& source = ffaBots_[botIndex];
            ++source.kills;
            if (teamMatch && source.health > 0.f) ++source.killStreak;
            ffaFirstKillTaken_ = true;
            for (auto& [address, observer] : peers_) {
                if (!observer.login) continue;
                if (observer.id != victimId && observer.sees(victimId)) {
                    const auto sourceId = observer.sees(id) ? id : 0;
                    if (fire) observer.login->testRemoteFatalDamage(damage,false,18,victimId,sourceId);
                    else observer.login->testRemoteRadialDeath(damage,blast,sourceId,victimId);
                }
                if (std::getenv("LITE_CPP_TEST_FFA_KILLFEED"))
                    observer.login->testFfaKillfeed(ffaBotName(botIndex),victim,event.item,false,source.kills);
            }
        };
        for (auto& [address, victim] : peers_) {
            if (!victim.connection || !victim.login || !victim.sees(id) || victim.lateJoinAtTables ||
                victim.testRespawnPending || victim.hasRespawnProtection(now) || (teamMatch && victim.bodieTeam == team))
                continue;
            float position[3]{}, radius=0.f, halfHeight=0.f, health=0.f;
            if (!victim.connection->testRemotePosition(position)) continue;
            victim.connection->ffaCapsule(radius,halfHeight);
            const auto damage = damageAt(position,radius,halfHeight);
            if (damage <= 0.f || !victim.connection->applyFfaBlastDamage(damage,health,fire ? nullptr : &blast,id,fire ? 18 : 0))
                continue;
            if (fire) victim.connection->sendFfaBurnVisual();
            if (health > 0.f) continue;
            recordDeathBox(victim);
            syncRemoteDeathPosition(victim);
            if (teamMatch && victim.bodieTeam && bodieScores_.recordKill(team,*victim.bodieTeam))
                awardBodieAssists(victim.bodieAssistDamage,id,team,now);
            recordFfaDeath(victim,nullptr);
            victim.testRespawnPending = true;
            victim.testRespawnAt = now + kFfaRespawnDelay;
            announceDeath(victim.login->playerName().c_str(),victim.id,damage);
        }
        for (std::size_t i = 0; i < ffaBotCount_; ++i) {
            auto& victim = ffaBots_[i];
            if (!victim.motion.valid || victim.health <= 0.f || i == botIndex || now < victim.invulnerableUntil ||
                (teamMatch && bodie::teamForSeat(i) == team)) continue;
            const auto damage = damageAt(victim.motion.location,40.f,kFfaBotCapsuleHalfHeight);
            if (damage <= 0.f) continue;
            victim.lastDamage = now;
            victim.health = (std::max)(0.f,victim.health-damage);
            if (victim.health > 0.f) continue;
            if (teamMatch && bodieScores_.recordKill(team,bodie::teamForSeat(i)))
                awardBodieAssists(victim.bodieAssistDamage,id,team,now);
            scheduleFfaBotRespawn(i,now);
            announceDeath(ffaBotName(i),kFirstFfaBotId+static_cast<unsigned>(i),damage);
        }
        ++it;
    }
}

void MatchHost::updateFfaBot(std::size_t botIndex,std::chrono::steady_clock::time_point now,float stepSeconds,
                            net::UeNetConnection& world){
    auto& bot=ffaBots_[botIndex];
    const unsigned id=kFirstFfaBotId+static_cast<unsigned>(botIndex);
    auto& position=bot.motion.location;
    const bool teamMatch = bodie::enabled();
    const auto botTeam = bodie::teamForSeat(botIndex);
    const float muzzleHeight = bot.evadingCrouched ? -6.f : 40.f;
    const float muzzle[]{position[0],position[1],position[2]+muzzleHeight};
    const auto lastFlags = bot.motion.flags;
    const auto lastPeek = bot.motion.peek;
    const bool wasSprinting = bot.motion.sprinting;
    const auto visible = [&](const float (&from)[3],const float (&to)[3]) {
        return world.ffaPointVisible(from,to);
    };
    std::int8_t peek = 0;
    const std::array<float,3> lastVelocity{bot.motion.velocity[0],bot.motion.velocity[1],bot.motion.velocity[2]};
    const auto lastView = bot.motion.view;
    Peer* humanTarget=nullptr;
    FfaBot* botTarget=nullptr;
    unsigned targetId=0;
    ffa::Spawn targetPoint{};
    ffa::ReportedImpact impact;
    float best=kFfaBotSightRange;
    const char* targetBone = "spine_03";
    const auto consider = [&](unsigned candidate, const float (&center)[3], float halfHeight) {
        const float dx = center[0] - muzzle[0];
        const float dy = center[1] - muzzle[1];
        const float horizontalSquared = dx*dx + dy*dy;
        if (horizontalSquared >= kFfaBotSightRange*kFfaBotSightRange) return false;
        // Keep torso shots as the default. An exposed head can be aimed at
        // over low cover, with the same visibility test on the actual shot.
        const std::array<std::pair<const char*,float>,2> aimPoints{{
            {"spine_03", (std::min)(30.f, halfHeight - 12.f)},
            {"Head", (std::min)(66.f, halfHeight - 8.f)}
        }};
        for (const auto& [bone, offset] : aimPoints) {
            const float point[]{center[0], center[1], center[2] + offset};
            const float dz = point[2] - muzzle[2];
            const float range = std::sqrt(horizontalSquared + dz*dz);
            const float score = range - (candidate == bot.target ? 120.f : 0.f);
            if (range < 40.f || range >= kFfaBotSightRange || score >= best) continue;
            const auto origin = bot::aimOrigin(muzzle,point,visible);
            if (!origin) continue;
            peek = origin->peek;
            best = score;
            targetId = candidate;
            targetPoint = {center[0], center[1], center[2]};
            targetBone = bone;
            impact.distance = std::hypot(point[0]-origin->point[0],point[1]-origin->point[1],point[2]-origin->point[2]);
            for (int axis = 0; axis < 3; ++axis) {
                impact.origin[axis] = origin->point[axis];
                impact.location[axis] = impact.point[axis] = point[axis];
                impact.direction[axis] = (point[axis] - origin->point[axis]) / impact.distance;
                impact.normal[axis] = -impact.direction[axis];
            }
            return true;
        }
        return false;
    };
    const auto considerHuman = [&](Peer& peer) {
        if ((teamMatch && peer.bodieTeam == botTeam) || !peer.login || !peer.connection ||
            !peer.seesArmedBot(id) || peer.lateJoinAtTables ||
            peer.testRespawnPending || peer.testRespawnWeaponsPending || peer.hasRespawnProtection(now)) return;
        const auto health = peer.connection->testFfaHealthSnapshot();
        float point[3]{};
        if (!health || *health <= 0.f || !peer.connection->testRemotePosition(point)) return;
        float radius = 0.f, halfHeight = 0.f;
        peer.connection->ffaCapsule(radius, halfHeight);
        if (consider(peer.id, point, halfHeight)) {
            humanTarget = &peer;
            botTarget = nullptr;
        }
    };
    const auto considerBot = [&](std::size_t i) {
        auto& other = ffaBots_[i];
        if (i == botIndex || (teamMatch && bodie::teamForSeat(i) == botTeam) ||
            other.health <= 0.f || !other.motion.valid || now < other.invulnerableUntil) return;
        const auto& location = other.motion.location;
        const float center[]{location[0],location[1],location[2]-(other.evadingCrouched?28.f:0.f)};
        if (consider(kFirstFfaBotId + static_cast<unsigned>(i), center, other.evadingCrouched?60.f:88.f)) {
            botTarget = &other;
            humanTarget = nullptr;
        }
    };
    // Neighbor scans are less frequent than aiming. Track the current
    // target every update and recheck its line of sight before using it.
    const bool scanning = now >= bot.nextTargetScan;
    if (scanning) {
        for (auto& entry : peers_) considerHuman(entry.second);
        for (std::size_t i = 0; i < ffaBotCount_; ++i) considerBot(i);
        bot.nextTargetScan = now + kFfaBotTargetScanInterval;
    } else if (bot.target >= kFirstFfaBotId && bot.target - kFirstFfaBotId < ffaBotCount_) {
        considerBot(bot.target - kFirstFfaBotId);
    } else if (bot.target) {
        const auto match = std::find_if(peers_.begin(), peers_.end(), [&](const auto& entry) {
            return entry.second.id == bot.target;
        });
        if (match != peers_.end()) considerHuman(match->second);
    }
    if (bot.combat.reloading && now >= bot.reloadAt) {
        if (teamMatch) {
            const auto ammoId = training::rifle(bot.combat.item)->ammoId;
            bot.bodieReserveAmmo.at(ammoId) -= bot.combat.ammoToReload;
        }
        bot.combat.magazine += bot.combat.ammoToReload;
        bot.combat.ammoToReload = 0;
        bot.combat.reloading = false;
    }
    if (updateFfaBotAid(bot,now,targetId != 0)) {
        const bool changed = bot.target || bot.motion.peek || bot.motion.sprinting ||
            std::any_of(bot.motion.velocity,bot.motion.velocity+3,[](float speed){return speed != 0.f;});
        std::fill_n(bot.motion.velocity,3,0.f);
        bot.motion.peek = 0;
        bot.motion.sprinting = false;
        bot.target = 0;
        bot.roundsInBurst = 0;
        if (changed) for (auto& entry : peers_)
            if (entry.second.login && entry.second.sees(id))
                entry.second.login->testUpdateRemoteMotion(bot.motion,id);
        return;
    }

    constexpr float pi=3.141592653589793f;
    const auto packed=[pi](float radians){
        return static_cast<std::uint32_t>(std::lround(radians*(65536.f/(2.f*pi))))&0xffffu;
    };
    const ffa::Spawn here{position[0], position[1], position[2]};
    const auto arrived = [&](const ffa::Spawn& point) {
        return std::abs(here.z - point.z) < 80.f && ffa::botHorizontalDistance(here, point) < 105.f;
    };
    if (targetId) {
        // Record what the bot actually saw. After occlusion, the hidden pawn
        // no longer supplies live coordinates to steering or firing.
        bot.interest = targetPoint;
        bot.interestUntil = now + kFfaBotInterestTime;
    } else {
        if (bot.interest && (now >= bot.interestUntil || arrived(*bot.interest))) bot.interest.reset();
        if (!bot.interest && scanning) {
            const FfaBotNoise* sound = nullptr;
            float bestScore = 2400.f;
            for (const auto& [source, noise] : ffaBotNoise_) {
                if (source == id || noise.heardAt <= bot.lastHeard || arrived(noise.source)) continue;
                if (teamMatch) {
                    if (source >= kFirstFfaBotId && bodie::teamForSeat(source - kFirstFfaBotId) == botTeam) continue;
                    const auto owner = std::find_if(peers_.begin(),peers_.end(),
                        [source](const auto& entry){return entry.second.id == source;});
                    if (owner != peers_.end() && owner->second.bodieTeam == botTeam) continue;
                }
                const float range = std::hypot(ffa::botHorizontalDistance(here, noise.source),
                                               2.f * (here.z - noise.source.z));
                if (range >= bestScore) continue;
                bestScore = range;
                sound = &noise;
            }
            if (sound) {
                bot.lastHeard = sound->heardAt;
                bot.interest = sound->source;
                bot.interestUntil = now + kFfaBotInterestTime;
            }
        }
    }
    if (!bot.interest && (!bot.patrolDestination || arrived(*bot.patrolDestination))) {
        if (teamMatch) {
            const auto first = botTeam == bodie::Team::Blue ? bodie::kPlayersPerTeam : 0;
            const auto enemySeat = first + botIndex % bodie::kPlayersPerTeam;
            const auto& enemyBase = bodie::kSpawns[bodie::physicalSeat(enemySeat,bodieSidesSwapped_)];
            if (ffa::botHorizontalDistance(here,enemyBase) > 850.f) {
                if (bot.bodieLane)
                    bot.patrolDestination = ffaBotNavigation_.bodiePatrolGoal(here,enemyBase,*bot.bodieLane,ffaBotRandom_);
                if (!bot.patrolDestination) bot.patrolDestination=enemyBase;
            } else bot.patrolDestination = ffaBotNavigation_.patrolGoal(here, ffaBotRandom_);
        } else {
            // Reserve different patrol destinations when several bots leave an
            // area together. Keep the existing collision-aware path planning.
            float bestSeparation=-1.f;
            for (int attempt=0; attempt<3; ++attempt) {
                const auto point=ffaBotNavigation_.patrolGoal(here,ffaBotRandom_);
                if (!point) continue;
                float separation=650.f;
                for (const auto& other:ffaBots_) {
                    if (&other==&bot || other.health<=0.f || !other.patrolDestination) continue;
                    const auto& destination=*other.patrolDestination;
                    separation=(std::min)(separation,std::hypot(ffa::botHorizontalDistance(*point,destination),
                                                               point->z-destination.z));
                }
                if (separation>bestSeparation) {
                    bot.patrolDestination=*point;
                    bestSeparation=separation;
                }
                if (separation>=650.f) break;
            }
        }
        if (!bot.patrolDestination) {
            const float yaw = std::uniform_real_distribution<float>(-pi, pi)(ffaBotRandom_);
            const float distance = std::uniform_real_distribution<float>(420.f, 1350.f)(ffaBotRandom_);
            bot.patrolDestination = ffa::Spawn{here.x + distance*std::cos(yaw), here.y + distance*std::sin(yaw), here.z};
        }
    }
    std::fill(bot.motion.velocity,bot.motion.velocity+3,0.f);
    const bool firingSoon=targetId&&now>=bot.nextShot&&now>=bot.fireUntil;
    const auto goal = bot.interest ? *bot.interest : *bot.patrolDestination;
    const float goalRange = ffa::botHorizontalDistance(here, goal);
    const float goalHeading = std::atan2(goal.y - here.y, goal.x - here.x);
    const bool strafe = targetId && goalRange <= kFfaBotStrafeRange && std::abs(goal.z - here.z) <= 120.f;
    if (now >= bot.nextEvasionChoice) {
        bot.evadingCrouched = strafe && std::bernoulli_distribution(.23)(ffaBotRandom_);
        if (!teamMatch)
            bot.rushing = !targetId && goalRange > 600.f && std::bernoulli_distribution(.66)(ffaBotRandom_);
        bot.nextEvasionChoice = now + std::chrono::milliseconds(
            std::uniform_int_distribution<int>(620,1350)(ffaBotRandom_));
    }
    if (teamMatch && !targetId && goalRange > 800.f) bot.rushing = true;
    if (targetId || goalRange <= 400.f) bot.rushing = false;
    if (!strafe) bot.evadingCrouched = false;
    bool moved = false;
    // Peek from cover while the muzzle has a clear shot.
    if (!peek) {
        if (strafe) {
            const float toward = std::clamp((goalRange - 500.f)/500.f, -.65f, .52f);
            moved = steerFfaBot(bot, now, stepSeconds, world, goalHeading, pi/2.f - toward);
        } else {
            moved = moveFfaBot(bot, now, stepSeconds, world, goal);
            if (!moved && !teamMatch && goalRange >= 10.f)
                moved = steerFfaBot(bot, now, stepSeconds, world, goalHeading, pi*0.39f);
        }
    }
    bool shotAvailable = true;
    if (targetId && (moved || bot.evadingCrouched != (lastFlags == 0x40))) {
        const float newMuzzle[]{position[0], position[1], position[2]+(bot.evadingCrouched?-6.f:40.f)};
        const auto origin = bot::aimOrigin(newMuzzle,impact.point,visible);
        peek = origin ? origin->peek : 0;
        shotAvailable = origin.has_value();
        if (origin) {
            const float delta[]{impact.point[0]-origin->point[0],impact.point[1]-origin->point[1],
                                impact.point[2]-origin->point[2]};
            impact.distance = std::hypot(delta[0],delta[1],delta[2]);
            for (int axis = 0; axis < 3; ++axis) {
                impact.origin[axis] = origin->point[axis];
                impact.direction[axis] = delta[axis]/(std::max)(1.f,impact.distance);
                impact.normal[axis] = -impact.direction[axis];
            }
            shotAvailable = impact.distance >= 40.f && impact.distance < kFfaBotSightRange;
        }
    }
    if (teamMatch && moved && !bot.hasMoved) {
        bot.hasMoved = true;
        ogbg::log::info("bodie-bot",std::string(ffaBotName(botIndex))+" advanced from base");
    }
    bot.motion.peek = peek;
    bot.motion.flags = bot.evadingCrouched ? 0x40 : 0;
    bot.motion.sprinting = moved && bot.rushing;
    auto targetYaw = targetId ? std::atan2(impact.direction[1],impact.direction[0]) : bot.movementYaw;
    const auto* difficulty = humanTarget && ffaBotAdaptiveDifficulty_ ? &humanTarget->botDifficulty.settings() : nullptr;
    const bool prepareShot = shotAvailable && bot.target == targetId && firingSoon && bot.combat.magazine > 0;
    const bool missed = prepareShot && difficulty && difficulty->hitChance < 1.f &&
        !std::bernoulli_distribution(difficulty->hitChanceAt(impact.distance))(ffaBotAimRandom_);
    if (missed) {
        float radius = 0.f, halfHeight = 0.f;
        humanTarget->connection->ffaCapsule(radius,halfHeight);
        const auto horizontal = std::hypot(impact.point[0]-impact.origin[0],impact.point[1]-impact.origin[1]);
        targetYaw += ffa::PeriverkaBotDifficulty::missYaw(horizontal,radius,
            std::uniform_real_distribution<float>(-1.f,1.f)(ffaBotAimRandom_));
    }
    const float pitch = targetId ? std::atan2(impact.direction[2],std::hypot(impact.direction[0],impact.direction[1])) : 0.f;
    bot.motion.view=(packed(targetYaw)<<16)|packed(pitch);
    bot.motion.aimOffsets = ffa::remoteAimOffsets(bot.motion.view);
    bot.combat.view=bot.motion.view;
    const bool poseChanged = lastView != bot.motion.view || moved || lastPeek != bot.motion.peek ||
        lastFlags != bot.motion.flags || wasSprinting != bot.motion.sprinting ||
        !std::equal(lastVelocity.begin(), lastVelocity.end(), bot.motion.velocity);
    if (prepareShot || poseChanged || now >= bot.nextMotionRefresh) {
        bool sent = true;
        auto presentation = bot.motion;
        if (bot.evadingCrouched) presentation.location[2] -= 28.f;
        for (auto& entry : peers_) {
            auto& observer = entry.second;
            if (observer.login && observer.sees(id) &&
                !observer.login->testUpdateRemoteMotion(presentation,id,prepareShot)) sent = false;
        }
        if (sent) bot.nextMotionRefresh = now + kFfaBotMotionRefresh;
        if (prepareShot && !sent) return;
    }
    if(bot.target!=targetId){
        bot.target=targetId;
        bot.roundsInBurst=0;
        bot.nextShot=now+std::chrono::milliseconds(650+100*botIndex);
        if (difficulty) bot.nextShot += difficulty->reactionDelay;
        return;
    }
    const auto hasReserveAmmo = [&](const ffa::RemoteCombat& weapon) {
        return bot.bodieReserveAmmo.at(training::rifle(weapon.item)->ammoId) > 0;
    };
    if (!targetId && bot.combat.item / 1000 == 106 && !bot.combat.reloading &&
        now - bot.lastEnemy >= std::chrono::seconds(2) &&
        (!teamMatch || bot.stowedWeapon.magazine || hasReserveAmmo(bot.stowedWeapon))) {
        std::swap(bot.combat,bot.stowedWeapon);
        startFfaBotReload(bot,now,teamMatch);
        return;
    }
    if (bot.combat.reloading) return;
    if (firingSoon && shotAvailable && now >= bot.fireUntil && bot.stowedWeapon.magazine) {
        const bool switchToPistol = bot.combat.item / 1000 == 104 && impact.distance > 2200.f;
        const bool switchToShotgun = bot.stowedWeapon.item / 1000 == 104 && impact.distance < 1400.f;
        if (switchToPistol || switchToShotgun) {
            std::swap(bot.combat,bot.stowedWeapon);
            bot.roundsInBurst = 0;
            bot.nextShot = now + std::chrono::milliseconds(500);
            return;
        }
    }
    if (prepareShot && bot.throwable && now >= bot.nextThrowCheck &&
        throwFfaBotProjectile(botIndex,impact,now,world)) return;
    if(!firingSoon||!shotAvailable)return;
    if(!bot.combat.magazine){
        const bool activeWeaponDepleted = teamMatch && !hasReserveAmmo(bot.combat);
        if ((bot.combat.item / 1000 != 106 && bot.stowedWeapon.magazine && impact.distance < 3200.f) ||
            (activeWeaponDepleted && (bot.stowedWeapon.magazine || hasReserveAmmo(bot.stowedWeapon)))) {
            std::swap(bot.combat,bot.stowedWeapon);
            bot.roundsInBurst=0;
            bot.nextShot=now+std::chrono::milliseconds(500);
        } else startFfaBotReload(bot,now,teamMatch);
        return;
    }
    const auto weapon = bot.combat.item;
    const auto bone = targetBone;
    const auto attackId=0x40000000u+static_cast<std::uint32_t>(botIndex<<16)+
                        static_cast<std::uint32_t>(bot.combat.fireSequence+1);
    float health=0.f,damage=0.f;
    const char* victimName=nullptr;
    if(humanTarget && !missed){
        if(!humanTarget->connection->applyFfaDamageProbe(weapon,bone,impact.distance,health,&damage,
                                                        &impact,attackId,nullptr,id))return;
        victimName=humanTarget->login->playerName().c_str();
        if(health<=0.f){
            recordDeathBox(*humanTarget);
            syncRemoteDeathPosition(*humanTarget);
            if (teamMatch && humanTarget->bodieTeam && bodieScores_.recordKill(botTeam,*humanTarget->bodieTeam))
                awardBodieAssists(humanTarget->bodieAssistDamage,id,botTeam,now);
            recordFfaDeath(*humanTarget,nullptr);
            humanTarget->testRespawnPending=true;
            humanTarget->testRespawnAt=now+std::chrono::seconds(5);
        }
    }else if(botTarget){
        const bool head = std::strcmp(bone, "Head") == 0;
        auto& armor = head ? botTarget->helmet : botTarget->vest;
        const auto hit = ffa::weaponDamage(weapon, bone, impact.distance,
                                           head ? botTarget->helmetItem : botTarget->vestItem, armor);
        if (!hit) return;
        armor = hit->durabilityAfter;
        damage=hit->healthDamage;
        botTarget->health=(std::max)(0.f,botTarget->health-damage);
        if (damage > 0.f) botTarget->lastDamage = now;
        health=botTarget->health;
        victimName=ffaBotName(targetId-kFirstFfaBotId);
        if(health<=0.f) {
            const auto targetIndex = targetId - kFirstFfaBotId;
            if (teamMatch && bodieScores_.recordKill(botTeam,bodie::teamForSeat(targetIndex)))
                awardBodieAssists(botTarget->bodieAssistDamage,id,botTeam,now);
            scheduleFfaBotRespawn(targetIndex,now);
        }
    }
    ++bot.combat.fireSequence;
    ffaBotNoise_[id] = {{position[0], position[1], position[2]}, now};
    if (!bot.roundsInBurst)
        bot.roundsInBurst = bot.combat.fireMode == 4 ?
            (std::min)(bot.combat.magazine, std::uniform_int_distribution<int>(5,8)(ffaBotRandom_)) : 1;
    --bot.roundsInBurst;
    --bot.combat.magazine;
    bot.fireUntil=now+std::chrono::milliseconds(115);
    if(humanTarget){
        recordWatchBotCombat(id,ffaBotName(botIndex));
        watch::emit("fire",watch::Fields().integer("id",id).integer("target",targetId).integer("attack",attackId)
            .num("weapon",weapon).boolean("bot",true).boolean("missed",missed).vec("position",position)
            .vec("origin",impact.origin).vec("point",impact.point).str("source","server_bot_shot"));
    }
    const int interval = static_cast<int>(1000.f*training::weaponShotInterval(weapon));
    const auto shotDelay=bot.roundsInBurst ? interval :
        (std::max)(interval,std::uniform_int_distribution<int>(500,1100)(ffaBotRandom_));
    bot.nextShot=now+std::chrono::milliseconds(shotDelay);
    if (missed) {
        ogbg::log::info("ffa-bot",std::string(ffaBotName(botIndex))+" missed player="+std::to_string(targetId));
        return;
    }
    if (health <= 0.f) {
        ++bot.kills;
        if (teamMatch) ++bot.killStreak;
        ffaFirstKillTaken_ = true;
    }
    for(auto& entry:peers_){
        auto& observer=entry.second;
        if(!observer.login)continue;
        if(&observer!=humanTarget&&observer.sees(targetId)&&
           observer.login->testRemotePointDamage(damage,weapon,bone,attackId,impact,health,targetId,id))
            observer.observed.at(targetId).health=health;
        if(health<=0.f&&std::getenv("LITE_CPP_TEST_FFA_KILLFEED"))
            observer.login->testFfaKillfeed(ffaBotName(botIndex), victimName, weapon,
                                               std::strcmp(bone, "Head") == 0, bot.kills);
    }
    ogbg::log::info("ffa-bot",std::string(ffaBotName(botIndex))+" fired at "+(humanTarget?"player=":"bot=")+
                    std::to_string(targetId)+" remainingHealth="+std::to_string(health)+
                    " rangeMeters="+std::to_string(impact.distance/100.f));
}


void MatchHost::applyFfaBotHits(const std::string& address, Peer& attacker,
                                      const std::vector<net::UeNetConnection::FfaHitProbe>& hits) {
    if(ffaBotCount_==0||!attacker.login||attacker.testRespawnPending||!attacker.login->testFfaCombatStarted())return;
    const auto health=attacker.connection->testFfaHealthSnapshot();
    if(!health||*health<=0.f)return;
    float origin[3]{};
    if(!attacker.connection->testRemotePosition(origin))return;
    const auto now = std::chrono::steady_clock::now();
    for(const auto& hit:hits){
        if(hit.victimId<kFirstFfaBotId||!attacker.sees(hit.victimId)||!hit.impact)continue;
        const auto i=hit.victimId-kFirstFfaBotId;
        if(i>=ffaBotCount_)continue;
        if(attacker.bodieTeam == bodie::teamForSeat(i)) continue;
        auto& bot=ffaBots_[i];
        if(bot.health<=0.f||bot.spawn==ffa::kNoPeriverkaSpawn)continue;
        const auto key=std::make_tuple(address,ffaBotName(i),hit.weaponInstance,hit.attackId,hit.pelletId);
        if(ffaProbeAppliedHits_.count(key))continue;
        if (now < bot.invulnerableUntil) {
            ffaProbeAppliedHits_.insert(key);
            continue;
        }
        const auto& target=bot.motion.location;
        const float distance=std::hypot(origin[0]-target[0],origin[1]-target[1],origin[2]-target[2]);
        const bool head=hit.bone=="Head"||hit.bone=="neck_01";
        const bool torso=hit.bone=="spine_02"||hit.bone=="spine_03"||hit.bone=="clavicle_r"||hit.bone=="clavicle_l";
        const auto armor = head ? bot.helmetItem : torso ? bot.vestItem : 0;
        const auto damage=ffa::weaponDamage(hit.weaponId,hit.bone,distance,armor,head?bot.helmet:torso?bot.vest:0.f);
        if(!damage)continue;
        ffaProbeAppliedHits_.insert(key);
        if (ffaBotAdaptiveDifficulty_ && damage->healthDamage > 0.f)
            attacker.botDifficulty.observeHit(hit.weaponInstance,hit.attackId,hit.victimId);
        const bool armorBroken=armor&&(head?bot.helmet:bot.vest)>0.f&&damage->durabilityAfter<=0.f;
        if(head)bot.helmet=damage->durabilityAfter;
        if(torso)bot.vest=damage->durabilityAfter;
        bot.health=(std::max)(0.f,bot.health-damage->healthDamage);
        recordWatchBotCombat(hit.victimId,ffaBotName(i));
        watch::emit("damage",watch::Fields().integer("id",hit.victimId).integer("attacker",attacker.id)
            .integer("attack",hit.attackId).num("weapon",hit.weaponId).str("bone",hit.bone)
            .num("amount",damage->healthDamage).num("after",bot.health).boolean("bot",true)
            .vec("position",target).vec("origin",hit.impact->origin).vec("point",hit.impact->point)
            .str("source","server_bot_damage"));
        if (damage->healthDamage > 0.f) bot.lastDamage = std::chrono::steady_clock::now();
        const bool killed=bot.health<=0.f;
        if (attacker.bodieTeam)
            recordBodieAssistDamage(attacker,bodie::teamForSeat(i),bot.bodieAssistDamage,damage->healthDamage);
        if(killed)recordFfaBotDeath(i,attacker,hitMedals(head,armorBroken,true));
        else if(armorBroken)sendFfaMedals(attacker,hitMedals(head,true,false));
        for(auto& entry:peers_){
            auto& peer=entry.second;
            if(!peer.login)continue;
            if(peer.sees(hit.victimId)){
                const unsigned source=&peer==&attacker?0:attacker.id;
                if(peer.login->testRemotePointDamage(damage->healthDamage,hit.weaponId,hit.bone,hit.attackId,*hit.impact,bot.health,hit.victimId,source))
                    peer.observed.at(hit.victimId).health=bot.health;
            }
            if(killed&&std::getenv("LITE_CPP_TEST_FFA_KILLFEED"))
                peer.login->testFfaKillfeed(attacker.login->playerName(),ffaBotName(i),hit.weaponId,head,attacker.testKills);
        }
        ogbg::log::info("ffa-bot",std::string(ffaBotName(i))+" remainingHealth="+std::to_string(bot.health));
    }
}

void MatchHost::applyFfaBotBlast(Peer& attacker, const net::UeNetConnection::FfaBlast& blast) {
    if(attacker.lateJoinAtTables || !attacker.login->testFfaCombatStarted())return;
    constexpr float capsuleRadius = 40.f;
    constexpr float capsuleHalfHeight = 88.f;
    const auto now = std::chrono::steady_clock::now();
    for(std::size_t i=0;i<ffaBotCount_;++i){
        auto& bot=ffaBots_[i];
        if(attacker.bodieTeam == bodie::teamForSeat(i)||bot.health<=0.f||bot.spawn==ffa::kNoPeriverkaSpawn||
            now < bot.invulnerableUntil)continue;
        const auto& position=bot.motion.location;
        const auto damage=attacker.connection->ffaBlastDamageAt(blast,position,capsuleRadius,capsuleHalfHeight);
        if(!damage||*damage<=0.f)continue;
        bot.health=(std::max)(0.f,bot.health-*damage);
        bot.lastDamage = std::chrono::steady_clock::now();
        const bool killed=bot.health<=0.f;
        if (attacker.bodieTeam)
            recordBodieAssistDamage(attacker,bodie::teamForSeat(i),bot.bodieAssistDamage,*damage);
        if(killed)recordFfaBotDeath(i,attacker,{ffa::PersonalMedal::BombDeath});
        const unsigned botId=kFirstFfaBotId+static_cast<unsigned>(i);
        for(auto& entry:peers_){
            auto& observer=entry.second;
            if(!observer.login)continue;
            if(observer.sees(botId)){
                const unsigned sourceId=&observer==&attacker?0:attacker.id;
                const bool updated=killed
                    ? observer.login->testRemoteRadialDeath(*damage,blast,sourceId,botId)
                    : observer.login->testUpdateRemoteHealth(bot.health,botId);
                if(updated)observer.observed.at(botId).health=bot.health;
            }
            if(killed&&std::getenv("LITE_CPP_TEST_FFA_KILLFEED"))
                observer.login->testFfaKillfeed(attacker.login->playerName(),ffaBotName(i),blast.item,false,attacker.testKills);
        }
        ogbg::log::info("ffa-bot",std::string(ffaBotName(i))+
                        " frag damage="+std::to_string(*damage)+" remainingHealth="+std::to_string(bot.health));
    }
}

bool MatchHost::applySharedAreaDamage(Peer& attacker,Peer& victim,int item,float amount,const net::UeNetConnection::FfaBlast* blast){
    if(!attacker.login||!victim.login||!victim.connection||victim.testRespawnPending||
       attacker.lateJoinAtTables||victim.lateJoinAtTables)return false;
    if (attacker.bodieTeam && &attacker!=&victim && attacker.bodieTeam==victim.bodieTeam) return false;
    const int nativeDamageType=item==602003?18:0;
    float health=0;
    if(!victim.connection->applyFfaBlastDamage(amount,health,blast,&attacker==&victim?0:attacker.id,nativeDamageType))return false;
    if (victim.bodieTeam)
        recordBodieAssistDamage(attacker,*victim.bodieTeam,victim.bodieAssistDamage,amount);
    if(health<=0){
        recordDeathBox(victim);
        syncRemoteDeathPosition(victim);
        std::vector<ffa::PersonalMedal> medals;
        if(item==602004)medals.push_back(ffa::PersonalMedal::BombDeath);
        recordFfaDeath(victim,&attacker,std::move(medals));
        victim.sharedBurn={};victim.sharedBurnOwner.clear();
        for(auto& observer:peers_)if(observer.second.login){
            if(&observer.second!=&victim&&observer.second.sees(victim.id)){
                const unsigned sourceId=&observer.second==&attacker?0:attacker.id;
                if(blast)observer.second.login->testRemoteRadialDeath(amount,*blast,sourceId,victim.id);
                else observer.second.login->testRemoteFatalDamage(amount,false,nativeDamageType,victim.id,sourceId);
            }
            if(std::getenv("LITE_CPP_TEST_FFA_KILLFEED")){
                if(&attacker==&victim)observer.second.login->testFfaEnvironmentNotice(victim.login->playerName(),item==602003?18:17,item);
                else observer.second.login->testFfaKillfeed(attacker.login->playerName(),victim.login->playerName(),item,false,attacker.testKills);
            }
        }
        victim.testRespawnPending=true;
        victim.testRespawnAt=std::chrono::steady_clock::now()+
            (victim.bodieTeam?std::chrono::seconds(bodie::kRespawnDelay):kFfaRespawnDelay);
    }
    ogbg::log::info("ffa-probe","shared area damage item="+std::to_string(item)+" amount="+std::to_string(amount)+" health="+std::to_string(health));
    return true;
}

void MatchHost::processFfaMelee(){
    const auto now=std::chrono::steady_clock::now();
    constexpr double angleScale=6.283185307179586/65536.;
    constexpr double cosineHalfAngle=.793353340291235; // Original 75-degree strike fan.
    struct Contact { float distance; bool head; };
    for (auto& [address, attacker] : peers_) {
        if (!attacker.connection || !attacker.login) continue;
        if (const auto* presentation=attacker.connection->takeFfaMeleePresentation())
            for (auto& [observerAddress, observer] : peers_)
                if (observerAddress!=address && observer.login && observer.sees(attacker.id))
                    observer.login->testRemoteMelee(*presentation,attacker.id);
        float origin[3]{};
        std::uint32_t view=0;
        const auto* attack=attacker.connection->takeFfaMeleeStrike(origin,view);
        if (!attack || attacker.lateJoinAtTables) continue;
        const double yaw=(view>>16)*angleScale,pitch=(view&0xffffu)*angleScale;
        const auto contact = [&](const float* position, float radius, float halfHeight) -> std::optional<Contact> {
            const double dx=position[0]-origin[0],dy=position[1]-origin[1];
            const double distance=std::hypot(dx,dy);
            if (!std::isfinite(distance) || distance<=0. || distance>attack->reach ||
                dx*std::cos(yaw)+dy*std::sin(yaw)<distance*cosineHalfAngle) return {};
            const double aimZ=origin[2]+attack->originHeight+distance*std::tan(pitch);
            if (!std::isfinite(aimZ) || std::cos(pitch)<=0. || std::abs(aimZ-position[2])>halfHeight) return {};
            float sweepStart[]{origin[0],origin[1],origin[2]+attack->originHeight};
            if (!attacker.connection->ffaEffectVisibleAt(sweepStart,position,radius,halfHeight)) return {};
            return Contact{static_cast<float>(distance),aimZ>position[2]+halfHeight-25.f};
        };
        Peer* closestPeer=nullptr;
        auto closest=Contact{attack->reach,false};
        for (auto& [victimAddress, victim] : peers_) {
            if (victimAddress==address || !victim.connection || !victim.login ||
                victim.testRespawnPending || victim.lateJoinAtTables || victim.hasRespawnProtection(now)) continue;
            if (attacker.bodieTeam && attacker.bodieTeam==victim.bodieTeam) continue;
            float position[3]{},radius=0.f,halfHeight=0.f;
            if (!victim.connection->testRemotePosition(position)) continue;
            victim.connection->ffaCapsule(radius,halfHeight);
            const auto hit=contact(position,radius,halfHeight);
            if (!hit) continue;
            if (!attacker.bodieTeam) applyFfaMeleeToPeer(attacker,victim,*attack,hit->distance,hit->head,now);
            else if (hit->distance<=closest.distance) {
                closest=*hit;
                closestPeer=&victim;
            }
        }
        if (!attacker.bodieTeam) continue;
        std::optional<std::size_t> closestBot;
        for (std::size_t i=0; i<ffaBotCount_; ++i) {
            const auto& bot=ffaBots_[i];
            if (attacker.bodieTeam==bodie::teamForSeat(i) || bot.health<=0.f || !bot.motion.valid ||
                bot.spawn==ffa::kNoPeriverkaSpawn || !attacker.sees(kFirstFfaBotId+static_cast<unsigned>(i))) continue;
            constexpr float capsuleRadius=40.f;
            const auto hit=contact(bot.motion.location,capsuleRadius,kFfaBotCapsuleHalfHeight);
            if (!hit || hit->distance>closest.distance) continue;
            closest=*hit;
            closestBot=i;
        }
        if (closestBot) {
            if (now >= ffaBots_[*closestBot].invulnerableUntil)
                applyBodieMeleeToBot(attacker,*closestBot,*attack,closest.head);
        }
        else if (closestPeer) applyFfaMeleeToPeer(attacker,*closestPeer,*attack,closest.distance,closest.head,now);
    }
}

void MatchHost::applyFfaMeleeToPeer(Peer& attacker, Peer& victim, const ffa::MeleeAttack& attack,
                                    float distance, bool head, std::chrono::steady_clock::time_point now) {
    float health=0.f,damage=0.f;
    bool armorBroken=false;
    if (!victim.connection->applyFfaDamageProbe(attack.item,head?"Head":"spine_03",distance,health,&damage,
                                              nullptr,0,&attack,0,&armorBroken)) return;
    if (victim.bodieTeam)
        recordBodieAssistDamage(attacker,*victim.bodieTeam,victim.bodieAssistDamage,damage);
    const auto source=attack.item?"held melee hit; item="+std::to_string(attack.item)+" ":std::string("unarmed hit; ");
    ogbg::log::info("ffa-probe",source+"damage="+std::to_string(damage)+" health="+std::to_string(health));
    if (health>0.f) {
        if (armorBroken) sendFfaMedals(attacker,hitMedals(head,true,false));
        return;
    }
    recordDeathBox(victim);
    syncRemoteDeathPosition(victim);
    auto medals=hitMedals(head,armorBroken,true);
    if (attack.item) medals.push_back(ffa::PersonalMedal::KillWithMeleeWeapon);
    recordFfaDeath(victim,&attacker,std::move(medals));
    for (auto& [address, observer] : peers_)
        if (observer.login && observer.sees(victim.id)) observer.login->testRemoteFatalDamage(damage,head,16,victim.id);
    for (auto& [address, observer] : peers_)
        if (observer.login) observer.login->testFfaKillfeed(attacker.login->playerName(),victim.login->playerName(),
                                                          attack.item,head,attacker.testKills);
    victim.testRespawnPending=true;
    victim.testRespawnAt=now+kFfaRespawnDelay;
}

void MatchHost::applyBodieMeleeToBot(Peer& attacker, std::size_t i, const ffa::MeleeAttack& attack, bool head) {
    auto& bot=ffaBots_[i];
    auto& armor=head?bot.helmet:bot.vest;
    const auto hit=ffa::meleeDamage(attack.damage,head,head?bot.helmetItem:bot.vestItem,armor);
    if (!hit) return;
    const bool armorBroken=armor>0.f && hit->durabilityAfter<=0.f;
    armor=hit->durabilityAfter;
    bot.health=(std::max)(0.f,bot.health-hit->healthDamage);
    recordBodieAssistDamage(attacker,bodie::teamForSeat(i),bot.bodieAssistDamage,hit->healthDamage);
    const bool killed=bot.health<=0.f;
    auto medals=hitMedals(head,armorBroken,killed);
    if (killed) {
        if (attack.item) medals.push_back(ffa::PersonalMedal::KillWithMeleeWeapon);
        recordFfaBotDeath(i,attacker,std::move(medals));
    } else sendFfaMedals(attacker,medals);

    const auto id=kFirstFfaBotId+static_cast<unsigned>(i);
    for (auto& [address, observer] : peers_) {
        if (!observer.login) continue;
        if (observer.sees(id)) {
            const unsigned source=&observer==&attacker?0:attacker.id;
            const bool updated=killed ? observer.login->testRemoteFatalDamage(hit->healthDamage,head,16,id,source)
                                      : observer.login->testUpdateRemoteHealth(bot.health,id);
            if (updated) observer.observed.at(id).health=bot.health;
        }
        if (killed && std::getenv("LITE_CPP_TEST_FFA_KILLFEED"))
            observer.login->testFfaKillfeed(attacker.login->playerName(),ffaBotName(i),attack.item,head,attacker.testKills);
    }
    ogbg::log::info("ffa-bot",std::string(ffaBotName(i))+" melee item="+std::to_string(attack.item)+
                    " remainingHealth="+std::to_string(bot.health));
}

void MatchHost::testTrainingLook(float pitch,float yaw){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto&peer:peers_)if(peer.second.connection&&!peer.second.erangelObserver){
        peer.second.connection->testTrainingLook(pitch,yaw);
        peer.second.connection->flush();
    }
}

void MatchHost::testTrainingDamage(float amount){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto& peer:peers_)if(peer.second.connection)peer.second.connection->testTrainingDamage(amount);
}

void MatchHost::testFfaDamageFixture(const std::string& name,int weapon,const std::string& bone,float distance){
    if(!std::getenv("LITE_CPP_TEST_FFA_DAMAGE_FIXTURE"))return;
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto& peer:peers_)if(peer.second.login&&peer.second.connection&&peer.second.login->playerName()==name){
        float health=0.f,damage=0.f;
        if(peer.second.connection->applyFfaDamageProbe(weapon,bone,distance,health,&damage)){
            ogbg::log::info("ffa-probe","damage fixture applied; no client hit claimed; health="+std::to_string(health));
            if(health<=0.f&&std::getenv("LITE_CPP_TEST_FFA_DEATH_MULTICAST")){
                syncRemoteDeathPosition(peer.second);
                for(auto& observer:peers_)if(observer.first!=peer.first&&observer.second.sees(peer.second.id)&&observer.second.login){
                    if(observer.second.login->testRemoteFatalDamage(damage,bone=="Head"||bone=="neck_01",0,peer.second.id))ogbg::log::info("ffa-probe","fixture remote fatal notification sent");
                    else ogbg::log::warn("ffa-probe","fixture remote fatal notification failed");
                }
            }
        }else ogbg::log::warn("ffa-probe","damage fixture rejected");
    }
}

void MatchHost::testTrainingCapsule(float radius,float halfHeight){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto& peer:peers_)if(peer.second.connection)peer.second.connection->testTrainingCapsule(radius,halfHeight);
}

void MatchHost::testTrainingEquipmentPickup(int itemId){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto& peer:peers_)if(peer.second.connection)peer.second.connection->testTrainingEquipmentPickup(itemId);
}

void MatchHost::testTrainingEquipmentRestore(int itemId){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto& peer:peers_)if(peer.second.connection)peer.second.connection->testTrainingEquipmentRestore(itemId);
}

void MatchHost::testTrainingAttachmentEquip(int itemId){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto& peer:peers_)if(peer.second.connection)peer.second.connection->testTrainingAttachmentEquip(itemId);
}

void MatchHost::testTrainingOpticRemove(){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto&peer:peers_)if(peer.second.connection)peer.second.connection->testTrainingOpticRemove();
}
void MatchHost::testTrainingItemDrop(int itemId, int count){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto& peer:peers_)if(peer.second.connection)peer.second.connection->testTrainingItemDrop(itemId,count);
}
void MatchHost::testTrainingAmmoDrop(int quantity){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto&peer:peers_)if(peer.second.connection)peer.second.connection->testTrainingAmmoDrop(quantity);
}
void MatchHost::testTrainingAmmoPickup(int quantity){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto&peer:peers_)if(peer.second.connection)peer.second.connection->testTrainingAmmoPickup(quantity);
}
void MatchHost::testTrainingWeaponDrop(){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto&peer:peers_)if(peer.second.connection)peer.second.connection->testTrainingWeaponDrop();
}
void MatchHost::testTrainingWeaponPickup(){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto&peer:peers_)if(peer.second.connection)peer.second.connection->testTrainingWeaponPickup();
}
void MatchHost::testTrainingInventoryFixture(int itemId,int quantity){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto& peer:peers_)if(peer.second.connection)peer.second.connection->testTrainingInventoryFixture(itemId,quantity);
}
void MatchHost::testFfaNoticeFixture(int item,float seconds){
    if(!std::getenv("LITE_CPP_TEST_FFA_ROOF_REWARDS")||!std::getenv("LITE_CPP_TEST_FFA_NOTICE_FIXTURE"))return;
    std::lock_guard<std::mutex> lock(mutex_);
    if(testFfaClockStart_==std::chrono::steady_clock::time_point{})return;
    const auto elapsed=std::chrono::duration<float>(std::chrono::steady_clock::now()-testFfaClockStart_).count();
    const float now=ffaClockOrigin_+(std::max)(0.f,elapsed-NativeTrainingStartup::testFfaWarmupSeconds());
    ffa::ItemNotices notices;notices.ready={item,now+seconds+ffa::kDisplaySecondGuard,true};
    for(auto& peer:peers_)if(peer.second.login)peer.second.login->testFfaItemNotices(notices);
}
void MatchHost::testPlaceBattleRoyaleBot(unsigned id, BattleRoyaleRound::Position position) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!battleRoyale_ || peers_.empty() || !std::getenv("LITE_CPP_TEST_PRIVATE_BR_BOT_PLACEMENT")) return;
    for (const auto& peer : peers_)
        if (peer.first.rfind("127.0.0.1:", 0) != 0) return;
    const auto placed = battleRoyaleBots_.placeVehicleTestBot(*battleRoyale_, id, position);
    ogbg::log::info("vehicle-test", "placed bot=" + std::to_string(placed) +
        " at=" + std::to_string(position.x) + "," + std::to_string(position.y) + "," + std::to_string(position.z));
}

void MatchHost::testMovePeer(const std::string& name,float dx,float dy,float dz){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto& peer:peers_)if(peer.second.login&&peer.second.connection&&peer.second.login->playerName()==name){
        const bool queued=peer.second.connection->testSchedulePeerMove(dx,dy,dz);
        ogbg::log::info("ffa-probe",std::string("peer movement fixture ")+(queued?"scheduled":"rejected"));
    }
}
void MatchHost::testApproachFfaAmmo(const std::string& name,std::size_t spawner){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto& peer:peers_)if(peer.second.login&&peer.second.connection&&peer.second.login->playerName()==name){
        const bool ok=peer.second.connection->testApproachFfaItem(spawner);
        ogbg::log::info("ffa-loot-probe","approach spawner="+std::to_string(spawner)+" scheduled="+std::to_string(ok));
    }
}
void MatchHost::testFfaAmmoPickup(const std::string& name,std::size_t spawner,int count){
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto& peer:peers_)if(peer.second.login&&peer.second.connection&&(!name.empty()&&name[0]=='!'?peer.second.login->playerName()!=name.substr(1):peer.second.login->playerName()==name)){
        const bool ok=peer.second.connection->testFfaItemPickup(spawner,count);
        const auto state=testFfaLoot_?testFfaLoot_->current(spawner):std::nullopt;
        ogbg::log::info("ffa-loot-probe","fixture spawner="+std::to_string(spawner)+" count="+std::to_string(count)+" accepted="+std::to_string(ok)+" item="+std::to_string(state?state->itemId:0)+" remaining="+std::to_string(state?state->quantity:0));
    }
}

void MatchHost::removeInactiveFfaPeers(std::chrono::steady_clock::time_point now){
    for (auto it = disconnectedFfaPlayers_.begin(); it != disconnectedFfaPlayers_.end();) {
        if (it->second.expires <= now) it = disconnectedFfaPlayers_.erase(it);
        else ++it;
    }
    for(auto it=peers_.begin();it!=peers_.end();){
        auto& peer=it->second;
        if(!peer.connection->isClosed()&&now-peer.lastPacket<kFfaPeerTimeout){
            ++it;
            continue;
        }
        it = retireFfaPeer(it, now);
    }
    if(peers_.empty()&&disconnectedFfaPlayers_.empty()&&
       testFfaClockStart_!=std::chrono::steady_clock::time_point{})resetFfaRound({});
}

MatchHost::PeerMap::iterator MatchHost::retireFfaPeer(PeerMap::iterator it,
                                                    std::chrono::steady_clock::time_point now) {
    auto& peer = it->second;
    for (auto& observer : peers_) {
        if (observer.second.login && observer.second.sees(peer.id) &&
            observer.second.login->testCloseRemotePawn(peer.id)) {
            observer.second.observed.erase(peer.id);
        }
    }
    handshake_.forget(it->first);
    loggedPeerAddresses_.erase(it->first);
    if (!peer.rejoinIdentity.empty() && !testFfaRoundFinished_ &&
        testFfaClockStart_ != std::chrono::steady_clock::time_point{} &&
        now - testFfaClockStart_ >= std::chrono::seconds(NativeTrainingStartup::testFfaWarmupSeconds()) &&
        peer.connection->ffaReadyLoadout_) {
        if (disconnectedFfaPlayers_.size() >= kMaxFfaRejoinRecords) {
            const auto oldest = std::min_element(disconnectedFfaPlayers_.begin(), disconnectedFfaPlayers_.end(),
                [](const auto& a, const auto& b) { return a.second.expires < b.second.expires; });
            disconnectedFfaPlayers_.erase(oldest);
        }
        disconnectedFfaPlayers_.insert_or_assign(peer.rejoinIdentity,
            FfaDisconnectedPlayer{peer.id, peer.testKills, peer.testDeaths, now + kFfaRejoinWindow,
                                  std::move(peer.connection->ffaReadyLoadout_), peer.bodieSeat, peer.testBodieAssists});
    }
    ogbg::log::info("ffa", "test seat released; player=" + std::to_string(peer.id));
    return peers_.erase(it);
}

bool MatchHost::acceptFfaIdentity(Peer& peer, const std::string& identity) {
    const auto now = std::chrono::steady_clock::now();
    std::optional<std::size_t> previousBodieSeat;
    if (!identity.empty()) {
        const auto old = std::find_if(peers_.begin(), peers_.end(), [&](const auto& entry) {
            return &entry.second != &peer && entry.second.rejoinIdentity == identity;
        });
        if (old != peers_.end()) {
            if (!old->second.connection->isClosed() && now - old->second.lastPacket < kFfaRejoinHandoff)
                return false;
            previousBodieSeat = old->second.bodieSeat;
            retireFfaPeer(old, now);
        }
    }
    if (peer.rejoinOnly && peers_.size() > static_cast<std::size_t>(maxPlayers_))
        return false;
    peer.rejoinOnly = false;
    peer.rejoinIdentity = identity;
    const auto saved = disconnectedFfaPlayers_.find(identity);
    const bool canRestore = saved != disconnectedFfaPlayers_.end() && saved->second.expires > now &&
        !testFfaRoundFinished_;
    if (bodie::enabled()) {
        bodie::SeatOccupancy humans{};
        for (const auto& entry : peers_) {
            const auto& other = entry.second;
            if (&other != &peer && other.ffaAdmitted() && other.bodieSeat) humans[*other.bodieSeat] = true;
        }
        if (!previousBodieSeat && canRestore) previousBodieSeat = saved->second.bodieSeat;
        peer.bodieSeat = bodie::openSeat(humans, previousBodieSeat);
        if (!peer.bodieSeat) return false;
        peer.bodieTeam = bodie::teamForSeat(*peer.bodieSeat);
        peer.login->setBodieSeat(*peer.bodieSeat,bodieSidesSwapped_);
    }
    if (peer.bodieSeat) {
        ogbg::log::info("bodie", "assigned player=" + std::to_string(canRestore ? saved->second.id : peer.id) +
            " team=" + std::to_string(static_cast<unsigned>(*peer.bodieTeam)) +
            " slot=" + std::to_string(*peer.bodieSeat));
    }
    if (!canRestore || (!peer.lateJoinAtTables && !peer.bodieSeat)) return true;
    peer.id = saved->second.id;
    peer.testKills = saved->second.kills;
    peer.testDeaths = saved->second.deaths;
    peer.testBodieAssists = saved->second.bodieAssists;
    peer.connection->ffaReadyLoadout_ = std::move(saved->second.loadout);
    disconnectedFfaPlayers_.erase(saved);
    ogbg::log::info("ffa", "reconnected player=" + std::to_string(peer.id) +
                              " kills=" + std::to_string(peer.testKills) +
                              " deaths=" + std::to_string(peer.testDeaths));
    return true;
}

std::vector<FfaScoreProbeRow> MatchHost::ffaScoreRows(bool& ready) const {
    std::vector<FfaScoreProbeRow> rows;
    for (const auto& entry : peers_) {
        const auto& peer = entry.second;
        if (ffaBotFillEnabled_ ? !peer.ffaAdmitted() :
            !peer.login || !peer.login->testFfaWorldReady() || peer.login->playerName().empty()) {
            if (continuousFfa_) continue;
            ready = false;
            break;
        }
        if (!continuousFfa_) for (const auto& other : peers_)
            if (other.second.id != peer.id && !peer.sees(other.second.id)) ready = false;
        const auto& name = peer.login->playerName();
        rows.push_back({static_cast<int>(peer.id),peer.testKills,peer.testDeaths,
                        name.empty() ? "Player "+std::to_string(peer.id) : name,
                        FfaScoreResult::None, peer.bodieTeam?static_cast<unsigned>(*peer.bodieTeam):0,
                        peer.testBodieAssists});
    }
    const bool bodieMatch = bodie::enabled();
    for (std::size_t i = 0; i < ffaBotCount_; ++i) {
        const auto& bot = ffaBots_[i];
        if (bodieMatch && bot.spawn == ffa::kNoPeriverkaSpawn) continue;
        rows.push_back({static_cast<int>(kFirstFfaBotId+i),bot.kills,bot.deaths,ffaBotName(i),
            FfaScoreResult::None,bodieMatch?static_cast<unsigned>(bodie::teamForSeat(i)):0u});
    }
    std::sort(rows.begin(),rows.end(),[](const auto& a,const auto& b){return a.id<b.id;});
    return rows;
}

std::size_t MatchHost::readyFfaPlayers() {
    std::size_t ready=0;
    for(auto& named:peers_){
        auto& peer=named.second;
        if(peer.dmRoundTravelPending||!peer.login||!peer.login->testFfaSpawnReady()||!peer.connection||
           peer.connection->isClosed()||peer.testRespawnPending||peer.testRespawnWeaponsPending){
            peer.ffaPreparationReady=false;
            continue;
        }
        // A valid location confirms the initial spawn. Subsequent unresolved
        // movement bases at the tables must not restart the countdown.
        if(!peer.ffaPreparationReady){
            float position[3]{};
            peer.ffaPreparationReady=peer.connection->testRemotePosition(position);
        }
        if(peer.ffaPreparationReady)++ready;
    }
    return ready;
}

void MatchHost::sendFfaWaitingClock(std::chrono::steady_clock::time_point now){
    // A stock client extrapolates local world time between clock samples.
    // Keep it near the round origin even if a player waits several minutes.
    const auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    const auto pulse=static_cast<unsigned>((elapsed/100)%100);
    const int revision=-2-static_cast<int>(pulse);
    for(auto& named:peers_){
        auto& peer=named.second;
        peer.ffaJoinedSharedPreparation=false;
        if(peer.ffaCountdownSoundPending&&peer.connection&&peer.connection->stopFfaCountdownSound())
            peer.ffaCountdownSoundPending=false;
        if(peer.login&&peer.login->testFfaWorldReady()&&peer.testFfaClockSecond!=revision&&
           peer.login->testFfaSharedClock(0,false,pulse,true,ffaClockOrigin_)){
            peer.testFfaClockSecond=revision;
        }
    }
}

void MatchHost::resetArenaMatchIdentity() {
    matchId_ = ogbg::log::newMatchId();
    ogbg::log::beginMatchLog(matchId_,mapLabel_,modeLabel_,port_);
    for (auto& [address,peer] : peers_)
        if (peer.login) peer.login->setMatchId(matchId_);
}

void MatchHost::resetFfaRound(std::chrono::steady_clock::time_point restartAt){
    resetArenaMatchIdentity();
    disconnectedFfaPlayers_.clear();
    testFfaClockStart_={};
    testFfaRoundFinished_=false;
    finalFfaScores_.clear();
    ffaFirstKillTaken_=false;
    bodieScores_={};
    testFfaFinishAt_={};
    testFfaLoot_.reset();
    testFfaLootStart_={};
    testFfaDrops_.reset();
    deathBoxes_.clear();
    ffaProbeAppliedHits_.clear();
    tickFfaBotProjectiles(restartAt,false,nullptr);
    ffaBots_={};
    nextBodieBotSpawn_={};
    ffaBotNoise_.clear();
    arenaSpawnReservedUntil_={};
    for(auto& named:peers_){
        auto& peer=named.second;
        peer.testKills=0;
        peer.testDeaths=0;
        peer.killStreak=0;
        peer.testFfaClockSecond=-1;
        peer.publishedBodieScoreRevision=-1;
        peer.bodieResultParticipant=false;
        if (peer.connection && bodie::enabled()) peer.connection->resetBodieResultDelivery();
        peer.testBodieAssists=0;
        peer.bodieAssistDamage.clear();
        peer.testFfaLateReadySeconds=0;
        peer.ffaPreparationReady=false;
        peer.ffaJoinedSharedPreparation=false;
        peer.ffaCountdownSoundPending=false;
        peer.restartFfaDashboardPending=false;
        peer.lateJoinAtTables=false;
        peer.lateJoinReadyAt={};
        peer.testFfaFinishedSentAt={};
        peer.testFfaResultSent=false;
        peer.testFfaResultRepeated=false;
        peer.dmWinnerBadgeSent=false;
        peer.sharedFires.clear();
        peer.sharedBurn={};
        peer.sharedBurnOwner.clear();
        if(!peer.login||!peer.connection||!peer.login->testFfaWorldReady())continue;
        if(continuousFfa_ && !bodie::enabled() && restartAt!=std::chrono::steady_clock::time_point{}){
            if(!peer.dmRoundTravelPending){
                peer.dmRoundTravelPending=peer.login->restartDmMap();
                if(!peer.dmRoundTravelPending)peer.connection->close("could not send DM round restart");
                else ogbg::log::info("ffa","same-map round travel sent; player="+std::to_string(peer.id));
            }
            peer.testRespawnPending=false;
            peer.testRespawnWeaponsPending=false;
            continue;
        }
        for(auto item=peer.testFfaItemVisible.begin();item!=peer.testFfaItemVisible.end();){
            if(peer.connection->testRemoveFfaItem(item->first))item=peer.testFfaItemVisible.erase(item);
            else ++item;
        }
        if(peer.login->testFfaItemNotices({})){
            peer.itemNotices={};
            peer.itemNoticesSent=false;
        }
        peer.login->prepareFfaRound(bodieSidesSwapped_);
        peer.testRespawnPending=true;
        peer.testRespawnAt=restartAt;
        peer.restartAtTables=true;
    }
    if(!peers_.empty())ogbg::log::info("ffa",bodie::enabled()?"next Bodie round started on existing connections":
        "next Periverka round started on the same worker");
}

void MatchHost::syncBattleRoyaleLoot(Peer& peer, const BattleRoyaleRound::Position& origin) {
    for (const auto& [id, box] : deathBoxes_) {
        const auto& p = origin;
        if (std::hypot(box.position[0] - p.x, box.position[1] - p.y, box.position[2] - p.z) > 7500.f) continue;
        const auto seen = peer.deathBoxesVisible.find(id);
        if (seen != peer.deathBoxesVisible.end() && seen->second == box.loot.revision) continue;
        if (peer.connection->testSyncFfaDeathBox(id, box.position, box.loot))
            peer.deathBoxesVisible[id] = box.loot.revision;
        break;
    }
    const auto& items = battleRoyale_->loot();
    const auto priority = [&](const auto& item) {
        const auto& position = item.position;
        // A nearby item on the player's floor should win over loot across a ceiling.
        const float height = position.z - (origin.z - kFfaBotCapsuleHalfHeight);
        return std::hypot(position.x - origin.x, position.y - origin.y, height * 4.f);
    };
    auto& visible = peer.testFfaItemVisible;
    const auto sync = [&](const BattleRoyaleRound::Loot& loot) {
        const auto& p = loot.position;
        return peer.connection->testSyncFfaItem(loot.instance, 1, loot.item, loot.quantity,
            p.x, p.y, p.z, loot.durability, loot.magazine, loot.fireMode, loot.yaw);
    };

    constexpr std::size_t visibleLimit = 84;
    std::vector<std::pair<float, const BattleRoyaleRound::Loot*>> nearby;
    for (const auto& [id, loot] : items) {
        const float score = priority(loot);
        const bool alreadyVisible = visible.count(id) != 0;
        if (score <= (alreadyVisible ? 5500.f : 5000.f)) {
            const bool reachable = !peer.erangelObserver && BattleRoyaleRound::withinPickupReach(origin, loot.position);
            nearby.emplace_back(score - (alreadyVisible ? 250.f : 0.f) - (reachable ? 10000.f : 0.f), &loot);
        }
    }
    const auto count = (std::min)(nearby.size(), visibleLimit);
    std::partial_sort(nearby.begin(), nearby.begin() + count, nearby.end(), [](const auto& a, const auto& b) {
        return std::make_pair(a.first, a.second->instance) < std::make_pair(b.first, b.second->instance);
    });
    std::set<std::uint32_t> selected;
    for (std::size_t index = 0; index < count; ++index) selected.insert(nearby[index].second->instance);
    for (auto it = visible.begin(); it != visible.end();) {
        if (selected.count(static_cast<std::uint32_t>(it->first))) {
            sync(items.at(static_cast<std::uint32_t>(it->first)));
            ++it;
        } else if (peer.connection->testRemoveFfaItem(it->first)) {
            it = visible.erase(it);
        } else {
            ++it;
        }
    }
    constexpr std::size_t maxNewActors = 16;
    if (!peer.erangelObserver) {
        auto& pending = peer.pendingLootOpens;
        pending.clear();
        for (std::size_t index = 0; index < count && pending.size() < maxNewActors; ++index) {
            const auto instance = nearby[index].second->instance;
            if (!visible.count(instance)) pending.push_back(instance);
        }
        return;
    }
    std::size_t opened = 0;
    for (std::size_t index = 0; index < count && visible.size() < visibleLimit && opened < maxNewActors; ++index) {
        const auto& loot = *nearby[index].second;
        if (!visible.count(loot.instance) && sync(loot)) {
            visible.emplace(loot.instance, 1);
            ++opened;
        }
    }
}

void MatchHost::sendPendingBattleRoyaleLoot(Peer& peer, const BattleRoyaleRound::Position& origin,
                                           std::chrono::steady_clock::time_point now) {
    auto& pending = peer.pendingLootOpens;
    if (pending.empty() || now < peer.nextLootBatch) return;
    const auto& items = battleRoyale_->loot();
    auto& visible = peer.testFfaItemVisible;
    unsigned opened = 0;
    // Keep only IDs between ticks. Another player may have taken the stack since selection.
    for (auto it = pending.begin(); it != pending.end();) {
        const auto found = items.find(*it);
        if (found == items.end() || visible.count(*it)) {
            it = pending.erase(it);
            continue;
        }
        const auto& loot = found->second;
        const auto& p = loot.position;
        const float dz = p.z - (origin.z - kFfaBotCapsuleHalfHeight);
        if (std::hypot(p.x - origin.x, p.y - origin.y, dz * 4.f) > 5000.f) {
            it = pending.erase(it);
            continue;
        }
        if (visible.size() >= 84) break;
        const bool reachable = BattleRoyaleRound::withinPickupReach(origin, p);
        if (opened >= 4 && !reachable) { ++it; continue; }
        if (!peer.connection->testSyncFfaItem(loot.instance, 1, loot.item, loot.quantity,
                p.x, p.y, p.z, loot.durability, loot.magazine, loot.fireMode, loot.yaw)) {
            ++it;
            continue;
        }
        visible.emplace(loot.instance, 1);
        it = pending.erase(it);
        ++opened;
        if (traceLocalLootAndVehicles_) {
            ogbg::log::info("loot-stream", "open id=" + std::to_string(loot.instance) +
                " item=" + std::to_string(loot.item) + " at=" + std::to_string(p.x) + "," +
                std::to_string(p.y) + "," + std::to_string(p.z) + " reachable=" + std::to_string(reachable));
        }
    }
    peer.nextLootBatch = now + std::chrono::milliseconds(250);
}

void MatchHost::syncBattleRoyalePeers(bool sendMovement, std::chrono::steady_clock::time_point now) {
    using Phase = BattleRoyaleRound::Phase;
    using PlayerPhase = BattleRoyaleRound::PlayerPhase;
    const bool preparation = battleRoyale_->phase() == Phase::Waiting;
    constexpr auto followedMotionInterval = std::chrono::milliseconds(55);
    for (auto& [name, observer] : peers_) {
        if (observer.erangelObserverEnding || !observer.login->testFfaSpawnReady()) continue;
        const auto origin = sendMovement && !observer.erangelObserver
            ? observer.connection->testRemoteMotion() : std::nullopt;
        const auto* local = battleRoyale_->player(observer.erangelObserver ? observer.observerTarget : observer.id);
        BattleRoyaleRound::Player freeView;
        if (observer.erangelObserver) {
            if (const auto at = observer.connection->freeObserverLocation()) {
                freeView.phase = PlayerPhase::Landed;
                freeView.position = {(*at)[0], (*at)[1], (*at)[2]};
                local = &freeView;
            }
        }
        if (!local || (preparation && sendMovement && !origin && !observer.erangelObserver)) continue;
        for (auto& [otherName, other] : peers_) {
            if (name == otherName) continue;
            const auto* player = battleRoyale_->player(other.id);
            if (!player) continue;
            if (observer.erangelObserver && !other.connection->observerPlayerConnected()) {
                if (observer.sees(other.id) && observer.login->testCloseRemotePawn(other.id))
                    observer.observed.erase(other.id);
                continue;
            }
            const bool following = observer.erangelObserver && other.id == observer.observerTarget &&
                observer.connection->observerCameraMode() != net::UeNetConnection::ObserverCameraMode::Free;
            if (!sendMovement) {
                // Firing and reload transitions can finish between movement snapshots.
                if (observer.sees(other.id) && (preparation || (local->phase==PlayerPhase::Landed &&
                    player->phase==PlayerPhase::Landed))) {
                    auto& seen = observer.observed.at(other.id);
                    if (following && now >= seen.nextMotion && !other.connection->battleRoyaleRidingPosition()) {
                        if (auto motion = other.connection->testRemoteMotion()) {
                            if(!preparation)*motion=erangel::worldMotion(*motion,player->position);
                            motion->aimOffsets.reset();
                            motion->allowGroundPrediction = false;
                            if (observer.login->testUpdateRemoteMotion(*motion, other.id))
                                seen.nextMotion = now + followedMotionInterval;
                        }
                    }
                    if (const auto combat=other.connection->testRemoteCombat(observer.erangelObserver))
                        observer.login->testUpdateRemoteCombat(*combat,other.id);
                }
                continue;
            }
            auto motion = other.connection->testRemoteMotion();
            if(!preparation)motion=erangel::peerWorldMotion(motion,player->phase,player->position);
            if (!motion) continue;
            // The observer receives the owner's aim with the combat snapshot.
            if (observer.erangelObserver) {
                motion->aimOffsets.reset();
                motion->allowGroundPrediction = false;
            }
            const auto& observerPos = preparation && origin
                ? BattleRoyaleRound::Position{origin->location[0], origin->location[1], origin->location[2]}
                : local->position;
            const auto& otherPos = preparation
                ? BattleRoyaleRound::Position{motion->location[0], motion->location[1], motion->location[2]}
                : player->position;
            const float distance = std::hypot(otherPos.x - observerPos.x,
                                              otherPos.y - observerPos.y,
                                              otherPos.z - observerPos.z);
            const bool existing = observer.sees(other.id);
            const bool relevant = erangel::peerRelevant(preparation,observer.erangelObserver,
                local->phase,player->phase,existing,distance);
            if (!relevant) {
                if (existing && observer.login->testCloseRemotePawn(other.id))
                    observer.observed.erase(other.id);
                continue;
            }
            auto& seen = observer.observed[other.id];
            if (!seen.spawned) {
                const float spawnLocation[3]{otherPos.x, otherPos.y, otherPos.z};
                seen.spawned = observer.login->testSpawnRemotePawn(other.login->playerName(), spawnLocation, other.id,
                    {}, true, other.login->matchAppearance(), 0, observer.erangelObserver);
            }
            if (!seen.spawned || player->phase == PlayerPhase::Eliminated) continue;
            if(!preparation&&!observer.login->publishRemoteBattleRoyalePlayer(player->phase,*motion,other.id))continue;
            if (preparation || !other.connection->battleRoyaleRidingPosition()) {
                if (observer.login->testUpdateRemoteMotion(*motion, other.id) && following)
                    seen.nextMotion = now + followedMotionInterval;
            }
            if(!preparation&&erangel::airbornePeer(player->phase))continue;
            const auto weapons = other.connection->testRemoteWeapons();
            const auto equipment = other.connection->testFfaEquipmentSnapshot();
            const auto bag = equipment.find(8);
            const int bagLevel = bag == equipment.end() ? 0 : bag->second.first % 1000;
            if ((seen.weapons != weapons || seen.weaponBagLevel != bagLevel) &&
                observer.login->testUpdateRemoteWeapons(weapons, bagLevel, other.id)) {
                seen.weapons = weapons;
                seen.weaponBagLevel = bagLevel;
            }
            if (seen.equipment != equipment && observer.login->testUpdateRemoteEquipment(equipment, seen.equipment, other.id))
                seen.equipment = equipment;
            if (const auto combat = other.connection->testRemoteCombat(observer.erangelObserver))
                observer.login->testUpdateRemoteCombat(*combat, other.id);
        }
    }
}

void MatchHost::publishBattleRoyaleEliminations(std::chrono::steady_clock::time_point now) {
    for (const auto& death : battleRoyale_->takeEliminations()) {
        std::string victim;
        if (const auto* bot = battleRoyaleBots_.bot(death.id)) {
            if (death.byZone) ++battleRoyaleBotZoneDeaths_;
            const auto* player = battleRoyale_->player(death.id);
            if (!player) continue;
            DeathBox box;
            box.position[0] = player->position.x;
            box.position[1] = player->position.y;
            box.position[2] = player->position.z - kFfaBotCapsuleHalfHeight + kFfaDeathBoxGroundClearance;
            box.expires = (std::chrono::steady_clock::time_point::max)();
            box.loot = erangel::BotPopulation::deathBoxInventory(*bot);
            victim = erangel::BotPopulation::name(death.id);
            box.loot.ownerName = victim;
            deathBoxes_.emplace(nextDeathBox_++, std::move(box));
            for (auto& [address, peer] : peers_) {
                if (!peer.sees(death.id)) continue;
                // Allow the stock pawn to finish its death reaction before closing its channel.
                peer.observed.at(death.id).corpseUntil = now + std::chrono::seconds(8);
                if (death.byZone && (death.finalDamage <= 0.f || !peer.login->testRemoteFatalDamage(
                        death.finalDamage,false,ffa::damageType(ffa::FatalDamageType::BlueZone),death.id)))
                    peer.login->testUpdateRemoteHealth(0.f, death.id);
            }
        } else if (death.byZone) {
            const auto peer = std::find_if(peers_.begin(), peers_.end(), [&](const auto& entry) {
                return entry.second.id == death.id;
            });
            if (peer != peers_.end()) {
                victim = peer->second.login->playerName();
                ogbg::log::info("battle-royale", "Erangel environmental death; player=" +
                    std::to_string(death.id) + " cause=blue_zone damage=" + std::to_string(death.finalDamage));
                syncRemoteDeathPosition(peer->second);
                for (auto& [address, observer] : peers_) {
                    if (observer.id == death.id || !observer.sees(death.id)) continue;
                    if (death.finalDamage <= 0.f || !observer.login->testRemoteFatalDamage(
                            death.finalDamage, false, ffa::damageType(ffa::FatalDamageType::BlueZone), death.id))
                        observer.login->testUpdateRemoteHealth(0.f, death.id);
                }
            }
        }
        if (death.byZone && !victim.empty()) {
            const ffa::FatalNotice notice{"",victim,ffa::damageType(ffa::FatalDamageType::BlueZone),0,0,false,false};
            for (auto& entry : peers_)
                if (entry.second.login->testFfaWorldReady()) entry.second.login->sendFfaFatalNotice(notice);
        }
    }
}

void MatchHost::syncBattleRoyaleBots() {
    using PlayerPhase = BattleRoyaleRound::PlayerPhase;
    const bool preparing = battleRoyale_->phase() == BattleRoyaleRound::Phase::Waiting;
    const auto now = std::chrono::steady_clock::now();
    for (auto& [address, observer] : peers_) {
        if (observer.erangelObserverEnding) continue;
        const auto* local = battleRoyale_->player(observer.erangelObserver ? observer.observerTarget : observer.id);
        BattleRoyaleRound::Player freeView;
        if (observer.erangelObserver) {
            if (const auto at = observer.connection->freeObserverLocation()) {
                freeView.phase = PlayerPhase::Landed;
                freeView.position = {(*at)[0], (*at)[1], (*at)[2]};
                local = &freeView;
            }
        }
        if (!local || !observer.login->testFfaSpawnReady()) continue;
        const auto visible = [&](unsigned id){ return observer.sees(id); };
        std::vector<BattleRoyaleRound::PlayerId> relevant;
        if (observer.erangelObserver && !preparing) {
            // The stock PC map discovers icons from replicated characters. An observer
            // needs every living character, including participants outside player relevance.
            for (const auto& [id,player] : battleRoyale_->players())
                if (erangel::BotPopulation::isBotId(id) && player.phase != PlayerPhase::Eliminated &&
                    player.phase != PlayerPhase::WaitingForReinforcement) relevant.push_back(id);
        } else if (preparing) {
            auto origin = erangel::preparationSpawn(observer.id);
            if (const auto motion = observer.connection->testRemoteMotion())
                origin = {motion->location[0],motion->location[1],motion->location[2]};
            relevant = battleRoyaleBots_.nearbyDuringPreparation(origin,visible);
        } else if (erangel::airborneObserverPhase(local->phase)) {
            relevant = battleRoyaleBots_.nearby(*battleRoyale_,*local,visible);
        }
        if (observer.erangelObserver && erangel::BotPopulation::isBotId(observer.observerTarget) &&
            std::find(relevant.begin(), relevant.end(), observer.observerTarget) == relevant.end())
            relevant.insert(relevant.begin(), observer.observerTarget);
        for (auto it = observer.observed.begin(); it != observer.observed.end();) {
            if (now < it->second.corpseUntil || !erangel::BotPopulation::isBotId(it->first) ||
                std::find(relevant.begin(),relevant.end(),it->first) != relevant.end()) {
                ++it;
                continue;
            }
            if (!it->second.spawned) {
                it = observer.observed.erase(it);
            } else if (now >= observer.nextBotPresentation && observer.login->testCloseRemotePawn(it->first)) {
                observer.nextBotPresentation = now + kFfaBotPresentationInterval;
                it = observer.observed.erase(it);
            } else ++it;
        }
        for (const auto id : relevant) {
            const auto& bot = *battleRoyaleBots_.bot(id);
            const auto* player = battleRoyale_->player(id);
            const auto* warmup = preparing && bot.preparation ? &*bot.preparation : nullptr;
            if (!warmup && !player) continue;
            const auto& p = warmup ? warmup->position : player->position;
            const auto& velocity = warmup ? warmup->velocity : bot.velocity;
            ffa::RemoteMotion motion;
            motion.location[0]=p.x;motion.location[1]=p.y;motion.location[2]=p.z;
            motion.velocity[0]=velocity.x;motion.velocity[1]=velocity.y;motion.velocity[2]=velocity.z;
            motion.valid = true;
            motion.mode = bot.swimming ? erangel::kSwimmingMovement : erangel::kWalkingMovement;
            // Erangel bot positions are already grounded on the server, including on slopes.
            motion.allowGroundPrediction = false;
            motion.sprinting = std::hypot(velocity.x,velocity.y) > 300.f;
            motion.peek = bot.peek;
            const auto angle = [](float radians) {
                return static_cast<std::uint32_t>(std::lround(radians * (65536.f / 6.28318530718f))) & 0xffffu;
            };
            motion.view = (angle(warmup ? warmup->yaw : bot.yaw) << 16) | angle(bot.pitch);
            motion.aimOffsets = ffa::remoteAimOffsets(motion.view);
            if (!preparing) motion = *erangel::peerWorldMotion(motion, player->phase, p);
            auto& seen = observer.observed[id];
            if (!seen.spawned) {
                if (now < observer.nextBotPresentation) continue;
                observer.nextBotPresentation = now + kFfaBotPresentationInterval;
                // The stock death UI resolves the damage instigator's player state.
                seen.spawned = observer.login->testSpawnRemotePawn(erangel::BotPopulation::name(id),motion.location,id,
                    {},true,bot.appearance ? &*bot.appearance : nullptr,0,/*namedPlayerState=*/true);
                if (!seen.spawned) continue;
                if (!preparing) observer.login->publishRemoteBattleRoyalePlayer(player->phase, motion, id);
                if (observer.login->testUpdateRemoteMotion(motion,id,true) && warmup)
                    seen.preparationMotion = motion;
            } else if (warmup) {
                const auto& last = seen.preparationMotion;
                const bool changed = !last || motion.view != last->view || motion.peek != last->peek ||
                    !std::equal(motion.location,motion.location+3,last->location) ||
                    !std::equal(motion.velocity,motion.velocity+3,last->velocity);
                if ((changed || now >= seen.nextMotion) && observer.login->testUpdateRemoteMotion(motion,id)) {
                    seen.nextMotion = now + kFfaBotMotionRefresh;
                    seen.preparationMotion = motion;
                }
            } else {
                observer.login->publishRemoteBattleRoyalePlayer(player->phase, motion, id);
                observer.login->testUpdateRemoteMotion(motion,id);
            }
            if (!preparing && seen.spawned) {
                if (erangel::airbornePeer(player->phase)) continue;
            }
            if (player && seen.health != player->health && observer.login->testUpdateRemoteHealth(player->health,id))
                seen.health = player->health;
            net::UeNetConnection::FfaEquipmentSnapshot equipment;
            const auto base = static_cast<std::uint64_t>(id) * 10;
            for (int index=0;index<3;++index) {
                const auto item = bot.loadout.gear[index].item;
                if (item) equipment.emplace(8+index,std::make_pair(item,base+4+index));
            }
            if (seen.equipment != equipment && observer.login->testUpdateRemoteEquipment(equipment,seen.equipment,id))
                seen.equipment = equipment;
            const auto& gun = bot.loadout.held();
            const auto* weapon = training::rifle(gun.item);
            if (!weapon) continue;
            const std::uint64_t instance = base + 1 + bot.loadout.active;
            const bool healing = bot.healAt > 0.f;
            ffa::RemoteWeapons weapons;
            constexpr const char* slots[]{"MainSlot1","MainSlot2","SubSlot"};
            for (int index=0;index<3;++index) {
                const auto item = bot.loadout.guns[index].item;
                if (item) weapons.emplace(slots[index],ffa::RemoteWeapon{
                    item,base+1+index,!healing && index == bot.loadout.active,{}});
            }
            const int bagLevel = bot.loadout.gear[0].item % 1000;
            if (seen.weapons != weapons || seen.weaponBagLevel != bagLevel) {
                if (seen.weapons.empty()) {
                    if (now < observer.nextBotPresentation) continue;
                    observer.nextBotPresentation = now + kFfaBotPresentationInterval;
                }
                if (!observer.login->testUpdateRemoteWeapons(weapons,bagLevel,id)) continue;
                seen.weapons = weapons;
                seen.weaponBagLevel = bagLevel;
            }
            observer.login->syncRemoteBoost(healing ? 12 : -1,id);
            if (healing) continue;
            ffa::RemoteCombat combat;
            combat.instance=instance;combat.item=gun.item;combat.magazine=gun.magazine;
            combat.capacity=weapon->capacity;combat.fireMode=gun.mode;combat.view=motion.view;
            const auto combatTime = warmup ? battleRoyaleBots_.preparationElapsed() : battleRoyaleBots_.elapsed();
            combat.firing=combatTime<bot.visibleFireUntil;
            combat.fireSequence=bot.fireSequence;
            combat.reloading=bot.reloadAt>0.f;combat.reloadSequence=bot.reloadSequence;
            combat.ammoToReload=(std::min)(bot.loadout.reserveFor(weapon->ammoId),weapon->capacity-gun.magazine);
            observer.login->testUpdateRemoteCombat(combat,id);
        }
    }
}

void MatchHost::presentBattleRoyalePreparationShots() {
    for (const auto& shot : battleRoyaleBots_.takePreparationShots()) {
        for (auto& [address, observer] : peers_) {
            if (!observer.seesArmedBot(shot.shooter)) continue;
            const bool heard = observer.connection->sendBattleRoyalePreparationShot(shot.weapon, shot.shooter);
            const bool ownPawn = observer.id == shot.target;
            const bool shown = (ownPawn || observer.sees(shot.target)) &&
                observer.login->showBattleRoyalePreparationImpact(shot.weapon,shot.attack,shot.impact,
                    ownPawn ? 0 : shot.target,shot.shooter);
            if (heard && !shown) observer.connection->flush();
        }
    }
}

void MatchHost::processBattleRoyaleBotShots() {
    using PlayerPhase = BattleRoyaleRound::PlayerPhase;
    for (const auto& shot : battleRoyaleBots_.takeShots()) {
        const auto* source = battleRoyale_->player(shot.shooter);
        if (!source) continue;
        float damage = shot.damage, health = shot.health;
        std::string victimName;
        unsigned kills = 0;
        if (const auto* botVictim = battleRoyaleBots_.bot(shot.target)) {
            if (damage <= 0.f) continue;
            victimName = erangel::BotPopulation::name(botVictim->id);
            if (health == 0.f) {
                const auto* killer = battleRoyaleBots_.bot(shot.shooter);
                kills = killer ? killer->kills : 0;
            }
        } else {
            const auto target = std::find_if(peers_.begin(),peers_.end(),[&](const auto& entry){
                return entry.second.id == shot.target;
            });
            const auto* player = battleRoyale_->player(shot.target);
            if (!player || target == peers_.end() || !target->second.login || player->phase != PlayerPhase::Landed ||
                source->phase != PlayerPhase::Landed) continue;
            auto& victim = target->second;
            recordWatchBotCombat(shot.shooter,erangel::BotPopulation::name(shot.shooter));
            watch::emit("fire",watch::Fields().integer("id",shot.shooter).integer("target",shot.target)
                .integer("attack",shot.attack).num("weapon",shot.weapon).boolean("bot",true)
                .vec("origin",shot.impact.origin).vec("point",shot.impact.point)
                .raw("position","["+watch::number(source->position.x)+","+watch::number(source->position.y)+","+watch::number(source->position.z)+"]")
                .str("source","server_bot_shot"));
            if (!victim.seesArmedBot(shot.shooter) ||
                !victim.connection->applyFfaDamageProbe(shot.weapon,"spine_03",shot.impact.distance,health,
                    &damage,&shot.impact,shot.attack,nullptr,shot.shooter)) continue;
            battleRoyale_->syncPawnHealth(victim.id,health);
            victim.playerHealth=health;
            victim.login->testUpdatePlayerHealth(health);
            if (health == 0.f) {
                recordDeathBox(victim);
                kills = battleRoyaleBots_.recordKill(shot.shooter);
            }
            victimName = victim.login->playerName();
        }
        for (auto& [address, observer] : peers_) {
            if (observer.sees(shot.target)) {
                const auto attackerId = observer.sees(shot.shooter) ? shot.shooter : 0;
                observer.login->testRemotePointDamage(damage,shot.weapon,"spine_03",shot.attack,
                    shot.impact,health,shot.target,attackerId);
            }
            if (health == 0.f && observer.login->testFfaWorldReady())
                observer.login->testFfaKillfeed(erangel::BotPopulation::name(shot.shooter),victimName,
                    shot.weapon,false,static_cast<int>((std::max)(1u,kills)));
        }
    }
}

void MatchHost::syncBattleRoyaleVehicles(Peer& peer, const BattleRoyaleRound::Position& origin, float extraRange) {
    auto& visible = peer.battleRoyaleVisibleVehicles;
    const auto* player = battleRoyale_ ? battleRoyale_->player(peer.id) : nullptr;
    const bool descending = player && (player->phase == BattleRoyaleRound::PlayerPhase::Falling ||
                                       player->phase == BattleRoyaleRound::PlayerPhase::Parachuting);
    const float entryRange = descending ? 50000.f : 25000.f;
    int newActors = 0;
    for (auto& [channel, vehicle] : battleRoyaleVehicles_) {
        const auto& position = vehicle.spot.location;
        const float distance = std::hypot(position.x - origin.x, position.y - origin.y);
        const bool alreadyVisible = visible.count(channel) != 0;
        // A small buffer keeps a vehicle stationary at the edge from repeatedly
        // entering and leaving relevance as its observer moves.
        const bool inRange = distance <= entryRange + (alreadyVisible ? 1000.f : 0.f) + extraRange;
        if (!alreadyVisible && (!inRange || newActors >= 2)) continue;
        if (peer.connection->syncBattleRoyaleVehicle(channel, vehicle, peer.id, inRange) && !alreadyVisible) {
            visible.insert(channel);
            ++newActors;
            if (battleRoyale_ && traceLocalLootAndVehicles_) {
                if (const auto* player = battleRoyale_->player(peer.id))
                    ogbg::log::info("vehicle-stream", "open channel=" + std::to_string(channel) +
                        " phase=" + std::to_string(static_cast<int>(player->phase)) +
                        " horizontalCm=" + std::to_string(distance) +
                        " heightAboveVehicleCm=" + std::to_string(origin.z - position.z) +
                        " rangeCm=" + std::to_string(entryRange + extraRange) + " at=" +
                        std::to_string(position.x) + "," + std::to_string(position.y) + "," + std::to_string(position.z));
            }
        }
    }
}

void MatchHost::syncBattleRoyaleDoors(Peer& peer, const BattleRoyaleRound::Position& p) {
    for (const auto& [key, door] : battleRoyaleDoors_) {
        if (!door.revision ||
            std::hypot(p.x - door.location.x, p.y - door.location.y, p.z - door.location.z) > 10000.f) continue;
        const auto current = peer.battleRoyaleDoorRevisions.find(key);
        if (current != peer.battleRoyaleDoorRevisions.end() && current->second == door.revision) continue;
        if (peer.connection->syncBattleRoyaleDoor(key, door))
            peer.battleRoyaleDoorRevisions[key] = door.revision;
    }
}

void MatchHost::relayBattleRoyaleProjectiles(std::chrono::steady_clock::time_point now) {
    using Event = net::UeNetConnection::FfaProjectileEvent;
    const bool combatActive = battleRoyale_->phase() != BattleRoyaleRound::Phase::Waiting &&
        battleRoyale_->phase() != BattleRoyaleRound::Phase::Finished;
    for (auto& [address, source] : peers_) {
        for (const auto& event : source.connection->takeFfaProjectileEvents()) {
            if (event.item < 602001 || event.item > 602004) continue;
            if (event.stage == Event::Launch) source.battleRoyaleProjectiles[event.sourceActor] = event.item;
            if (event.stage == Event::Retire) source.battleRoyaleProjectiles.erase(event.sourceActor);
            const auto* player = battleRoyale_->player(source.id);
            if (event.stage == Event::Explode && event.item == 602003 && player && combatActive) {
                registerBattleRoyaleFire(source.id, event.sourceActor,
                    {event.position[0], event.position[1], event.position[2]}, now);
            }
            for (auto& [otherAddress, observer] : peers_) {
                if (address == otherAddress || !observer.login->testFfaWorldReady()) continue;
                // A launched projectile can outlive visibility of its thrower.
                if (event.stage != Event::Launch || observer.sees(source.id)) {
                    if (!observer.connection->receiveFfaProjectileEvent(event, source.id))
                        ogbg::log::warn("battle-royale", "could not replicate throwable projectile to observer");
                }
                if (event.stage == Event::Explode && event.item == 602001 && combatActive &&
                    !observer.connection->receiveFfaFlashExposure(event.position)) {
                    ogbg::log::warn("battle-royale", "could not replicate stun exposure to observer");
                }
            }
        }
    }
}

void MatchHost::publishBattleRoyaleKill(const Peer& killer, const std::string& victim, int item, bool headshot,unsigned victimId,const watch::ShotLink* link) {
    auto evidence=watch::Fields().integer("attacker",killer.id).str("victim_name",victim).num("weapon",item)
        .boolean("headshot",headshot).str("source","server_killfeed");
    if(victimId)evidence.integer("victim",victimId);
    if(link)evidence.link(*link);
    watch::emit("kill",evidence);
    for (auto& [address, peer] : peers_) {
        if (peer.login && peer.login->testFfaWorldReady())
            peer.login->testFfaKillfeed(killer.login->playerName(), victim, item, headshot, killer.testKills,
                ffa::killfeedRelationship(killer.id, peer.id));
    }
}

void MatchHost::broadcastBattleRoyaleFatalNotice(ffa::FatalNotice notice, unsigned killer) {
    for (auto& [address, peer] : peers_) {
        if (!peer.login || !peer.login->testFfaWorldReady()) continue;
        notice.relationship = ffa::killfeedRelationship(killer, peer.id);
        peer.login->sendFfaFatalNotice(notice);
    }
}

void MatchHost::processBattleRoyaleBlasts() {
    using Phase = BattleRoyaleRound::Phase;
    using PlayerPhase = BattleRoyaleRound::PlayerPhase;
    const bool combatActive = battleRoyale_->phase() != Phase::Waiting &&
        battleRoyale_->phase() != Phase::Finished;
    for (auto& [address, attacker] : peers_) {
        const auto blasts = attacker.connection->takeFfaBlasts();
        if (!combatActive || !attacker.login || blasts.empty()) continue;
        for (const auto& blast : blasts) {
            if (blast.item != 602004) continue;
            for (auto& [key, door] : battleRoyaleDoors_) {
                if (door.broken(false) || std::hypot(door.location.x-blast.x, door.location.y-blast.y,
                        door.location.z-blast.z) > 1100.f) continue;
                const float position[]{door.location.x, door.location.y, door.location.z + 90.f};
                const auto damage = attacker.connection->ffaBlastDamageAt(blast, position, 35.f, 75.f);
                if (damage && door.damage(false, *damage))
                    ogbg::log::info("battle-royale", "door broken by grenade; " + key.second);
            }
            for (const auto& bot : battleRoyaleBots_.bots()) {
                const auto* target = battleRoyale_->player(bot.id);
                if (!target || target->phase != PlayerPhase::Landed) continue;
                const float pos[3]{target->position.x, target->position.y, target->position.z};
                const auto damage = attacker.connection->ffaBlastDamageAt(blast, pos, 40.f, kFfaBotCapsuleHalfHeight);
                if (!damage || *damage <= 0.f) continue;
                const auto result = battleRoyaleBots_.damageBotHealth(*battleRoyale_, bot.id, *damage, attacker.id);
                if (!result) continue;
                for (auto& [observerAddress, observer] : peers_) {
                    if (!observer.login || !observer.sees(bot.id)) continue;
                    const unsigned sourceId = observerAddress == address ? 0 : attacker.id;
                    if (result->second == 0.f)
                        observer.login->testRemoteRadialDeath(result->first, blast, sourceId, bot.id);
                    else
                        observer.login->testUpdateRemoteHealth(result->second, bot.id);
                }
                if (result->second == 0.f) {
                    ++attacker.testKills;
                    attacker.login->publishBattleRoyaleScore(attacker.testKills, 0);
                    publishBattleRoyaleKill(attacker, erangel::BotPopulation::name(bot.id), blast.item, false);
                }
            }
            for (auto& [victimAddress, victim] : peers_) {
                if (victimAddress == address || !victim.connection || !victim.login) continue;
                const auto* target = battleRoyale_->player(victim.id);
                if (!target || target->phase != PlayerPhase::Landed) continue;
                const float pos[3]{target->position.x, target->position.y, target->position.z};
                float radius = 40.f, halfHeight = 88.f;
                victim.connection->ffaCapsule(radius, halfHeight);
                const auto damage = attacker.connection->ffaBlastDamageAt(blast, pos, radius, halfHeight);
                if (!damage || *damage <= 0.f) continue;
                float health = 0.f;
                if (!victim.connection->applyBattleRoyaleBlastDamage(*damage, health, &blast, attacker.id)) continue;
                battleRoyale_->syncPawnHealth(victim.id, health);
                victim.playerHealth = health;
                victim.login->testUpdatePlayerHealth(health);
                if (health == 0.f) {
                    recordDeathBox(victim);
                    syncRemoteDeathPosition(victim);
                }
                for (auto& [observerAddress, observer] : peers_) {
                    if (!observer.login || observer.id == victim.id || !observer.sees(victim.id)) continue;
                    const unsigned sourceId = observerAddress == address ? 0 : attacker.id;
                    if (health == 0.f)
                        observer.login->testRemoteRadialDeath(*damage, blast, sourceId, victim.id);
                    else
                        observer.login->testUpdateRemoteHealth(health, victim.id);
                }
                if (health == 0.f) {
                    ++attacker.testKills;
                    attacker.login->publishBattleRoyaleScore(attacker.testKills, 0);
                    publishBattleRoyaleKill(attacker, victim.login->playerName(), blast.item, false);
                }
            }
        }
    }
}

erangel::HumanHitValidation::Pose MatchHost::battleRoyaleHitPose(
        const Peer& peer, BattleRoyaleRound::Position position) const {
    erangel::HumanHitValidation::Pose pose;
    pose.position = position;
    peer.connection->ffaCapsule(pose.radius,pose.halfHeight);
    if (const auto motion = peer.connection->testRemoteMotion()) {
        pose.yaw = float(motion->view >> 16) * (6.283185307179586f / 65536.f);
        pose.peek = motion->peek;
        pose.prone = (motion->flags & 0x70) == 0x10;
    }
    pose.riding = peer.connection->battleRoyaleRidingPosition().has_value();
    return pose;
}

void MatchHost::processBattleRoyaleHits() {
    using PlayerPhase = BattleRoyaleRound::PlayerPhase;
    for (auto& [address, attacker] : peers_) {
        const auto hits = attacker.connection->takeFfaHitProbes();
        const auto* source = battleRoyale_->player(attacker.id);
        const auto note=[&](const net::UeNetConnection::FfaHitProbe& hit,const char* reason){
            if(attacker.connection->weaponBehaviorEnabled())watch::emit("hit_disposition",watch::Fields().integer("id",attacker.id)
                .integer("target",hit.victimId).integer("attack",hit.attackId).integer("pellet",hit.pelletId)
                .link(hit.watchLink).str("decision","not_applied").str("reason",reason));
        };
        if (!source || source->phase != PlayerPhase::Landed) {for(const auto& hit:hits)note(hit,"source_not_landed");continue;}
        for (const auto& hit : hits) {
            if (!hit.impact || !attacker.sees(hit.victimId)) {note(hit,hit.impact?"target_not_replicated_to_source":"missing_impact_context");continue;}
            if (battleRoyaleBots_.bot(hit.victimId)) {
                const auto* target = battleRoyale_->player(hit.victimId);
                if (!target || target->phase != PlayerPhase::Landed) {note(hit,"target_not_landed");continue;}
                const auto& p = target->position;
                const auto& point = hit.impact->point;
                auto eyes = source->position;
                eyes.z += 58.f;
                const auto now = std::chrono::steady_clock::now();
                const auto accepted = battleRoyaleBotHitHistory_.match(hit.victimId,
                    {point[0],point[1],point[2]},p,hit.receivedAt,hit.rewindWindow,now);
                const bool visible = accepted && battleRoyaleBots_.weaponVisible(battleRoyaleMap_,eyes,
                    {point[0],point[1],point[2]});
                if (!visible) {
                    recordWatchBotCombat(hit.victimId,erangel::BotPopulation::name(hit.victimId));
                    watch::emit("bot_hit_rejected",watch::Fields().integer("id",attacker.id)
                        .integer("target",hit.victimId).integer("attack",hit.attackId).boolean("bot",true)
                        .num("weapon",hit.weaponId).str("bone",hit.bone).vec("point",point)
                        .num("current_offset",std::hypot(point[0]-p.x,point[1]-p.y,point[2]-p.z))
                        .integer("rewind_limit_ms",hit.rewindWindow.count())
                        .str("reason",accepted ? "server_geometry_blocked" : "outside_recent_server_positions").link(hit.watchLink));
                    continue;
                }
                const auto key = std::make_tuple(address,erangel::BotPopulation::name(hit.victimId),
                    hit.weaponInstance,hit.attackId,hit.pelletId);
                if (ffaProbeAppliedHits_.count(key)) {note(hit,"duplicate_applied_attack_pellet");continue;}
                const auto& validated = accepted->position;
                const auto distance = std::hypot(eyes.x-validated.x,eyes.y-validated.y,eyes.z-validated.z);
                const auto damage = battleRoyaleBots_.damageBot(*battleRoyale_,hit.victimId,hit.weaponId,hit.bone,distance,attacker.id);
                if (!damage) {note(hit,"server_damage_not_applicable");continue;}
                recordWatchBotCombat(hit.victimId,erangel::BotPopulation::name(hit.victimId));
                watch::emit("damage",watch::Fields().integer("id",hit.victimId).integer("attacker",attacker.id)
                    .integer("attack",hit.attackId).num("weapon",hit.weaponId).str("bone",hit.bone)
                    .num("amount",damage->first).num("after",damage->second).boolean("bot",true)
                    .num("rewind_ms",accepted->rewindMs).num("distance",distance)
                    .raw("position","["+watch::number(p.x)+","+watch::number(p.y)+","+watch::number(p.z)+"]")
                    .vec("origin",hit.impact->origin).vec("point",hit.impact->point).str("source","server_bot_damage").link(hit.watchLink));
                ffaProbeAppliedHits_.insert(key);
                if (damage->first > 0.f)
                    attacker.botDifficulty.observeHit(hit.weaponInstance,hit.attackId,hit.victimId);
                for (auto& [observerAddress,observer] : peers_)
                    if (observer.sees(hit.victimId))
                        observer.login->testRemotePointDamage(damage->first,hit.weaponId,hit.bone,hit.attackId,*hit.impact,
                            damage->second,hit.victimId,observerAddress == address ? 0 : attacker.id);
                if (damage->second == 0.f) {
                    ++attacker.testKills;
                    attacker.login->publishBattleRoyaleScore(attacker.testKills,0);
                    publishBattleRoyaleKill(attacker, erangel::BotPopulation::name(hit.victimId), hit.weaponId,
                        hit.bone == "Head" || hit.bone == "neck_01",hit.victimId,&hit.watchLink);
                }
                continue;
            }
            const auto found = std::find_if(peers_.begin(), peers_.end(), [&](const auto& entry) {
                return entry.second.id == hit.victimId;
            });
            if (found == peers_.end() || found->first == address) {note(hit,"target_missing_or_self");continue;}
            auto& victim = found->second;
            const auto* target = battleRoyale_->player(victim.id);
            if (!target || target->phase != PlayerPhase::Landed) {note(hit,"target_not_landed");continue;}
            const auto key = std::make_tuple(address, found->first, hit.weaponInstance, hit.attackId, hit.pelletId);
            if (ffaProbeAppliedHits_.count(key)) {note(hit,"duplicate_applied_attack_pellet");continue;}
            const auto& impact = *hit.impact;
            const auto validated = battleRoyaleHumanHits_.validate(attacker.id,
                battleRoyaleHitPose(attacker,source->position),victim.id,
                battleRoyaleHitPose(victim,target->position),
                {impact.origin[0],impact.origin[1],impact.origin[2]},
                {impact.point[0],impact.point[1],impact.point[2]},hit.bone,
                hit.receivedAt,hit.rewindWindow,std::chrono::steady_clock::now(),
                [this](auto from,auto to) { return battleRoyaleBots_.weaponVisible(battleRoyaleMap_,from,to); });
            if (!validated) {
                watch::emit("human_hit_rejected",watch::Fields().integer("id",attacker.id)
                    .integer("target",victim.id).integer("attack",hit.attackId)
                    .num("weapon",hit.weaponId).str("bone",hit.bone)
                    .vec("origin",impact.origin).vec("point",impact.point)
                    .num("current_offset",std::hypot(impact.point[0]-target->position.x,
                        impact.point[1]-target->position.y,impact.point[2]-target->position.z))
                    .integer("rewind_limit_ms",hit.rewindWindow.count())
                    .str("reason",erangel::HumanHitValidation::label(validated.reason)).link(hit.watchLink));
                continue;
            }
            const auto distance = validated.distance;
            auto watchEyes=source->position;watchEyes.z+=58.f;
            watch::emit("hit_context",watch::Fields().integer("id",attacker.id).integer("target",victim.id)
                .integer("attack",hit.attackId).num("distance",distance)
                .raw("attacker_position","["+watch::number(source->position.x)+","+watch::number(source->position.y)+","+watch::number(source->position.z)+"]")
                .raw("target_position","["+watch::number(target->position.x)+","+watch::number(target->position.y)+","+watch::number(target->position.z)+"]")
                .boolean("server_geometry_visible",battleRoyaleBots_.weaponVisible(battleRoyaleMap_,watchEyes,{hit.impact->point[0],hit.impact->point[1],hit.impact->point[2]}))
                .boolean("server_pose_validated",true).num("rewind_ms",validated.rewindMs)
                .num("validated_offset",validated.offset)
                .raw("validated_target","["+watch::number(validated.target.x)+","+
                    watch::number(validated.target.y)+","+watch::number(validated.target.z)+"]")
                .str("visibility_note","bounded server-pose history and collision; not a cheating verdict").link(hit.watchLink));
            float health = 0.f, damage = 0.f;
            if (!victim.connection->applyFfaDamageProbe(hit.weaponId, hit.bone, distance, health, &damage,
                    &*hit.impact, hit.attackId, nullptr, attacker.id,nullptr,&hit.watchLink)) {note(hit,"damage_application_or_replication_failed");continue;}
            ffaProbeAppliedHits_.insert(key);
            battleRoyale_->syncPawnHealth(victim.id, health);
            victim.playerHealth = health;
            victim.login->testUpdatePlayerHealth(health);
            for (auto& [observerAddress, observer] : peers_) {
                if (observer.sees(victim.id))
                    observer.login->testRemotePointDamage(damage, hit.weaponId, hit.bone, hit.attackId, *hit.impact,
                        health, victim.id, observerAddress == address ? 0 : attacker.id);
            }
            if (health > 0.f) continue;
            recordDeathBox(victim);
            ++attacker.testKills;
            attacker.login->publishBattleRoyaleScore(attacker.testKills, 0);
            const bool headshot = hit.bone == "Head" || hit.bone == "neck_01";
            publishBattleRoyaleKill(attacker, victim.login->playerName(), hit.weaponId, headshot,victim.id,&hit.watchLink);
            ogbg::log::info("battle-royale", "player=" + std::to_string(victim.id) +
                " eliminated by player=" + std::to_string(attacker.id));
        }
    }
}

void MatchHost::processBattleRoyaleVehicleImpacts(std::chrono::steady_clock::time_point now) {
    using PlayerPhase = BattleRoyaleRound::PlayerPhase;
    for (auto& entry : battleRoyaleVehicles_) {
        auto& vehicle = entry.second;
        for (const auto& travel : vehicle.travel) {
            if(travel.recordedAt!=std::chrono::steady_clock::time_point{} &&
                (now<travel.recordedAt || now-travel.recordedAt>std::chrono::milliseconds(500))) continue;
            const auto attacker = std::find_if(peers_.begin(), peers_.end(), [&](const auto& peer) {
                return peer.second.id == travel.driver;
            });
            if (attacker == peers_.end()) continue;
            auto& driver = attacker->second;
            for (const auto& bot : battleRoyaleBots_.bots()) {
                const auto* target = battleRoyale_->player(bot.id);
                if (!target || target->phase != PlayerPhase::Landed || bot.swimming) continue;
                const auto damage = erangel::vehicleBodyImpactDamage(
                    vehicle.type,travel,target->position,40.f,88.f,bot.id,now);
                if (damage <= 0.f) {
                    // A walking-speed contact still makes a bot yield, without
                    // inventing health damage or stopping the driver's chassis.
                    if (travel.speed<650.f) {
                        if(const auto* contact=erangel::recentVehiclePawnContact(travel,bot.id,now))
                            battleRoyaleBots_.reactToVehicleContact(bot.id,travel.from,travel.to,
                                contact->position,travel.speed);
                    }
                    continue;
                }
                const auto previous = vehicle.lastImpact.find(bot.id);
                if (previous != vehicle.lastImpact.end() && now - previous->second < std::chrono::seconds(1)) continue;
                const auto* contact=erangel::recentVehiclePawnContact(travel,bot.id,now);
                const auto impactPosition=contact ? contact->position : target->position;
                auto bumper = travel.to;
                bumper.z += 75.f;
                if (!battleRoyaleBots_.visible(battleRoyaleMap_, bumper, impactPosition)) continue;
                const auto impact = battleRoyaleBots_.damageBotHealth(*battleRoyale_, bot.id, damage, driver.id);
                if (!impact) continue;
                vehicle.lastImpact[bot.id] = now;
                ogbg::log::info("vehicle", "Erangel impact; driver=" + std::to_string(driver.id) +
                    " bot=" + std::to_string(bot.id) + " speed=" + std::to_string(travel.speed * .036f) +
                    " health=" + std::to_string(impact->second) +
                    " contact=" + std::to_string(impactPosition.x) + "," + std::to_string(impactPosition.y) + "," + std::to_string(impactPosition.z) +
                    " chassis=" + std::to_string((contact ? contact->vehiclePose : travel.toPose).location.x) + "," +
                    std::to_string((contact ? contact->vehiclePose : travel.toPose).location.y));
                for (auto& peer : peers_) {
                    if (!peer.second.sees(bot.id)) continue;
                    const auto driverId = driver.id == peer.second.id ? 0u : driver.id;
                    if (impact->second > 0.f || !peer.second.login->testRemoteFatalDamage(
                            impact->first,false,ffa::damageType(ffa::FatalDamageType::VehicleImpact),bot.id,driverId))
                        peer.second.login->testUpdateRemoteHealth(impact->second, bot.id);
                }
                if (impact->second > 0.f) {
                    battleRoyaleBots_.reactToVehicleContact(bot.id, travel.from, travel.to, impactPosition, travel.speed);
                    continue;
                }
                ++driver.testKills;
                driver.login->publishBattleRoyaleScore(driver.testKills, 0);
                const ffa::FatalNotice notice{driver.login->playerName(), erangel::BotPopulation::name(bot.id),
                    ffa::damageType(ffa::FatalDamageType::VehicleImpact), erangel::vehicleKillfeedItem(vehicle.type),
                    driver.testKills, false, true};
                broadcastBattleRoyaleFatalNotice(notice, driver.id);
            }
            for (auto& [victimAddress, victim] : peers_) {
                if (victim.id == driver.id || !victim.connection || !victim.login) continue;
                const auto* target = battleRoyale_->player(victim.id);
                if (!target || target->phase != PlayerPhase::Landed || victim.connection->battleRoyaleRidingPosition()) continue;
                const auto victimMotion = victim.connection->testRemoteMotion();
                if (victimMotion && victimMotion->mode == erangel::kSwimmingMovement) continue;
                float radius=40.f,halfHeight=88.f;
                victim.connection->ffaCapsule(radius,halfHeight);
                const auto damage = erangel::vehicleBodyImpactDamage(
                    vehicle.type,travel,target->position,radius,halfHeight,victim.id,now);
                if (damage <= 0.f) continue;
                const auto previous = vehicle.lastImpact.find(victim.id);
                if (previous != vehicle.lastImpact.end() && now - previous->second < std::chrono::seconds(1)) continue;
                const auto* contact=erangel::recentVehiclePawnContact(travel,victim.id,now);
                const auto impactPosition=contact ? contact->position : target->position;
                auto bumper = travel.to;
                bumper.z += 75.f;
                if (!battleRoyaleBots_.visible(battleRoyaleMap_, bumper, impactPosition)) continue;
                float health = 0.f;
                if (!victim.connection->applyBattleRoyaleVehicleImpactDamage(damage, health, driver.id)) continue;
                vehicle.lastImpact[victim.id] = now;
                battleRoyale_->syncPawnHealth(victim.id, health);
                victim.playerHealth = health;
                victim.login->testUpdatePlayerHealth(health);
                ogbg::log::info("vehicle", "Erangel impact; driver=" + std::to_string(driver.id) +
                    " player=" + std::to_string(victim.id) + " speed=" + std::to_string(travel.speed * .036f) +
                    " health=" + std::to_string(health));
                if (health == 0.f) {
                    recordDeathBox(victim);
                    syncRemoteDeathPosition(victim);
                }
                for (auto& peer : peers_) {
                    if (peer.second.id == victim.id || !peer.second.sees(victim.id)) continue;
                    const auto driverId = driver.id == peer.second.id ? 0u : driver.id;
                    if (health > 0.f || !peer.second.login->testRemoteFatalDamage(
                            damage,false,ffa::damageType(ffa::FatalDamageType::VehicleImpact),victim.id,driverId))
                        peer.second.login->testUpdateRemoteHealth(health, victim.id);
                }
                if (health > 0.f) continue;
                ++driver.testKills;
                driver.login->publishBattleRoyaleScore(driver.testKills, 0);
                const ffa::FatalNotice notice{driver.login->playerName(), victim.login->playerName(),
                    ffa::damageType(ffa::FatalDamageType::VehicleImpact), erangel::vehicleKillfeedItem(vehicle.type),
                    driver.testKills, false, true};
                broadcastBattleRoyaleFatalNotice(notice, driver.id);
            }
            for (auto& otherEntry : battleRoyaleVehicles_) {
                auto& other = otherEntry.second;
                if (&other == &vehicle || other.damage.body <= 0.f) continue;
                const auto p = other.spot.location;
                if (std::abs(p.z - travel.to.z) > 200.f) continue;
                const float tdx = travel.to.x - travel.from.x;
                const float tdy = travel.to.y - travel.from.y;
                const float segSq = tdx * tdx + tdy * tdy;
                if (segSq < 1.f) continue;
                const float progress = std::clamp(((p.x - travel.from.x) * tdx + (p.y - travel.from.y) * tdy) / segSq, 0.f, 1.f);
                const float dist = std::hypot(p.x - (travel.from.x + progress * tdx), p.y - (travel.from.y + progress * tdy));
                const float hitRadius = (erangel::isSingleTrack(vehicle.type) ||
                                         erangel::isSingleTrack(other.type)) ? 240.f : 320.f;
                if (dist > hitRadius) continue;
                const float segLen = std::sqrt(segSq);
                const float vx = (tdx / segLen) * travel.speed;
                const float vy = (tdy / segLen) * travel.speed;
                const float relSpeed = std::hypot(vx - other.velocity.x, vy - other.velocity.y);
                if (relSpeed < 950.f) continue;
                constexpr auto crashCooldown = std::chrono::milliseconds(700);
                if (other.lastCrash == std::chrono::steady_clock::time_point{} || now - other.lastCrash >= crashCooldown) {
                    if (const auto hit = erangel::computeVehicleCollisionDamage(other.type, relSpeed, relSpeed * 0.85f, travel.driver)) {
                        other.lastCrash = now;
                        if (other.crashes.size() < 4) other.crashes.push_back(*hit);
                    }
                }
                if (vehicle.lastCrash == std::chrono::steady_clock::time_point{} || now - vehicle.lastCrash >= crashCooldown) {
                    if (const auto selfHit = erangel::computeVehicleCollisionDamage(vehicle.type, relSpeed, relSpeed * 0.85f, travel.driver)) {
                        vehicle.lastCrash = now;
                        if (vehicle.crashes.size() < 4) vehicle.crashes.push_back(*selfHit);
                    }
                }
            }
        }
        vehicle.travel.clear();
    }

    for (auto& entry : battleRoyaleVehicles_) {
        const int channel = entry.first;
        auto& vehicle = entry.second;
        if (vehicle.crashes.empty()) continue;
        auto crashes = std::move(vehicle.crashes);
        vehicle.crashes.clear();
        for (const auto& crash : crashes) {
            if (vehicle.damage.body <= 0.f) break;
            vehicle.damage.body = (std::max)(0.f, vehicle.damage.body - crash.vehicleDamage);
            ++vehicle.revision;
            const bool exploded = vehicle.damage.body <= 0.f;
            if (exploded) {
                vehicle.velocity = {};
                vehicle.coast = {};
                vehicle.velocityHistory.clear();
            }
            ogbg::log::info("vehicle", "Erangel collision; channel=" + std::to_string(channel) +
                " speed=" + std::to_string(crash.impactSpeed * .036f) +
                " vehicleDmg=" + std::to_string(crash.vehicleDamage) +
                " riderDmg=" + std::to_string(exploded ? 100.f : crash.riderDamage) +
                " hp=" + std::to_string(vehicle.damage.body) +
                " exploded=" + std::to_string(exploded));

            Peer* driverPeer = nullptr;
            if (crash.driver) {
                const auto found = std::find_if(peers_.begin(), peers_.end(), [&](const auto& peer) {
                    return peer.second.id == crash.driver;
                });
                if (found != peers_.end()) driverPeer = &found->second;
            }
            if (exploded) {
                erangel::queueVehicleExplosion(vehicle, crash.driver, erangel::VehicleExplosionEvent::Cause::Impact);
                continue; // The single radial event also covers these riders.
            }
            const auto riders = vehicle.riders;
            for (const unsigned riderId : riders) {
                if (!riderId) continue;
                const auto found = std::find_if(peers_.begin(), peers_.end(), [&](const auto& peer) {
                    return peer.second.id == riderId;
                });
                if (found == peers_.end()) continue;
                auto& victim = found->second;
                if (!victim.connection || !victim.login) continue;
                const auto* target = battleRoyale_->player(victim.id);
                if (!target || target->phase != PlayerPhase::Landed) continue;
                const float appliedDamage = exploded ? 100.f : crash.riderDamage;
                const unsigned instigatorId = (crash.driver && crash.driver != victim.id) ? crash.driver : 0u;
                float health = 0.f;
                if (!victim.connection->applyBattleRoyaleVehicleImpactDamage(appliedDamage, health, instigatorId)) continue;
                battleRoyale_->syncPawnHealth(victim.id, health);
                victim.playerHealth = health;
                victim.login->testUpdatePlayerHealth(health);
                if (health == 0.f) {
                    victim.connection->releaseBattleRoyaleVehicle();
                    recordDeathBox(victim);
                    syncRemoteDeathPosition(victim);
                }
                for (auto& peer : peers_) {
                    if (peer.second.id == victim.id || !peer.second.sees(victim.id)) continue;
                    const unsigned observerInstigator = instigatorId && instigatorId != peer.second.id ? instigatorId : 0u;
                    if (health > 0.f || !peer.second.login->testRemoteFatalDamage(
                            appliedDamage, false, ffa::damageType(ffa::FatalDamageType::VehicleImpact), victim.id, observerInstigator))
                        peer.second.login->testUpdateRemoteHealth(health, victim.id);
                }
                if (health > 0.f) continue;
                const bool externalKiller = driverPeer && driverPeer->id != victim.id && driverPeer->login;
                int killerKills = 0;
                if (externalKiller) {
                    ++driverPeer->testKills;
                    killerKills = driverPeer->testKills;
                    driverPeer->login->publishBattleRoyaleScore(driverPeer->testKills, 0);
                }
                const ffa::FatalNotice notice{
                    externalKiller ? driverPeer->login->playerName() : victim.login->playerName(),
                    victim.login->playerName(),
                    ffa::damageType(ffa::FatalDamageType::VehicleImpact),
                    erangel::vehicleKillfeedItem(vehicle.type),
                    killerKills, false, externalKiller};
                broadcastBattleRoyaleFatalNotice(notice, externalKiller ? driverPeer->id : 0u);
            }
        }
    }
}


void MatchHost::processBattleRoyaleVehicleExplosions() {
    using Phase = BattleRoyaleRound::Phase;
    using PlayerPhase = BattleRoyaleRound::PlayerPhase;
    if (!battleRoyale_ || battleRoyale_->phase() == Phase::Waiting ||
        battleRoyale_->phase() == Phase::Finished) return;
    // Apply every pending blast from this tick before deciding the winner.
    // A second vehicle must not leave its casualty marked as the survivor.
    auto simultaneous = battleRoyale_->simultaneousDamage();
    for (auto& [channel, vehicle] : battleRoyaleVehicles_) {
        if (!vehicle.pendingExplosion) continue;
        const auto event = *vehicle.pendingExplosion;
        vehicle.pendingExplosion.reset();
        const auto profile = vehicle.type == erangel::VehicleType::Boat
            ? erangel::kBoatVehicleExplosion : erangel::kLandVehicleExplosion;
        Peer* attacker = nullptr;
        for (auto& [address, peer] : peers_)
            if (peer.id == event.instigator && !peer.erangelObserver && peer.login) attacker = &peer;
        const auto damageAt = [&](BattleRoyaleRound::Position position, float radius, float halfHeight) {
            const auto distance = erangel::pointToVehicleBlastCapsule(position.x-event.origin.x,
                position.y-event.origin.y, position.z-event.origin.z, radius, halfHeight);
            const auto amount = erangel::vehicleExplosionDamageAtDistance(profile, distance);
            if (amount <= 0.f || !training::collision::anyCapsuleAxisVisible(
                    event.origin, position, radius, halfHeight,
                    [&](auto from, auto to) {
                        return !battleRoyaleThrowableTerrain_.weaponVisible(battleRoyaleMap_, from, to);
                    })) return 0.f;
            return amount;
        };
        const auto fatal = [&](const std::string& victimName, unsigned victim) {
            const bool external = attacker && attacker->id != victim;
            int kills = 0;
            if (external) {
                kills = ++attacker->testKills;
                attacker->login->publishBattleRoyaleScore(kills, 0);
            }
            const ffa::FatalNotice notice{external ? attacker->login->playerName() : "",
                victimName, ffa::damageType(ffa::FatalDamageType::VehicleExplosion),
                erangel::vehicleKillfeedItem(vehicle.type), kills, false, external};
            broadcastBattleRoyaleFatalNotice(notice, external ? attacker->id : 0u);
        };
        for (const auto& bot : battleRoyaleBots_.bots()) {
            const auto* target = battleRoyale_->player(bot.id);
            if (!target || target->phase != PlayerPhase::Landed) continue;
            const auto damage = damageAt(erangel::vehicleBlastVictimPosition(event,vehicle.type,bot.id,
                target->position),40.f,kFfaBotCapsuleHalfHeight);
            if (damage <= 0.f) continue;
            const auto applied = battleRoyaleBots_.damageBotHealth(*battleRoyale_, bot.id, damage, event.instigator);
            if (!applied) continue;
            recordWatchBotCombat(bot.id, erangel::BotPopulation::name(bot.id));
            watch::emit("damage", watch::Fields().integer("id",bot.id).integer("attacker",event.instigator)
                .num("amount",damage).num("after",applied->second).boolean("bot",true)
                .integer("vehicle",channel).str("source","vehicle_explosion"));
            for (auto& [address, observer] : peers_) {
                if (!observer.login || !observer.sees(bot.id)) continue;
                const unsigned causer = event.instigator != observer.id ? event.instigator : 0u;
                if (applied->second == 0.f)
                    observer.login->testRemoteFatalDamage(damage,false,
                        ffa::damageType(ffa::FatalDamageType::VehicleExplosion),bot.id,causer);
                else observer.login->testUpdateRemoteHealth(applied->second,bot.id);
            }
            if (applied->second == 0.f) fatal(erangel::BotPopulation::name(bot.id),bot.id);
        }
        for (auto& [address, victim] : peers_) {
            if (!victim.connection || !victim.login || victim.erangelObserver) continue;
            const auto* target = battleRoyale_->player(victim.id);
            if (!target || target->phase != PlayerPhase::Landed) continue;
            float radius = 40.f, halfHeight = 88.f;
            victim.connection->ffaCapsule(radius,halfHeight);
            const auto damage = damageAt(erangel::vehicleBlastVictimPosition(event,vehicle.type,victim.id,
                target->position),radius,halfHeight);
            if (damage <= 0.f) continue;
            float after = 0.f;
            const unsigned causer = event.instigator != victim.id ? event.instigator : 0u;
            if (!victim.connection->applyBattleRoyaleVehicleExplosionDamage(damage,after,causer)) continue;
            battleRoyale_->syncPawnHealth(victim.id,after);
            victim.playerHealth = after;
            victim.login->testUpdatePlayerHealth(after);
            watch::emit("damage", watch::Fields().integer("id",victim.id).integer("attacker",event.instigator)
                .num("amount",damage).num("after",after).integer("vehicle",channel)
                .str("source","vehicle_explosion"));
            if (after == 0.f) {
                victim.connection->releaseBattleRoyaleVehicle();
                recordDeathBox(victim);
                syncRemoteDeathPosition(victim);
            }
            for (auto& [otherAddress, observer] : peers_) {
                if (!observer.login || observer.id == victim.id || !observer.sees(victim.id)) continue;
                const unsigned source = event.instigator != observer.id ? event.instigator : 0u;
                if (after == 0.f)
                    observer.login->testRemoteFatalDamage(damage,false,
                        ffa::damageType(ffa::FatalDamageType::VehicleExplosion),victim.id,source);
                else observer.login->testUpdateRemoteHealth(after,victim.id);
            }
            if (after == 0.f) fatal(victim.login->playerName(),victim.id);
        }
        ogbg::log::info("vehicle", "Erangel authoritative explosion; channel="+std::to_string(channel)+
            " instigator="+std::to_string(event.instigator)+
            " cause="+(event.cause==erangel::VehicleExplosionEvent::Cause::Impact ? "impact" : "weapon")+
            " riders="+std::to_string(event.riders[0])+","+std::to_string(event.riders[1])+","+
                std::to_string(event.riders[2])+","+std::to_string(event.riders[3]));
    }
}

void MatchHost::registerBattleRoyaleFire(unsigned source, unsigned actor, BattleRoyaleRound::Position position,
                                        std::chrono::steady_clock::time_point now) {
    using Phase = BattleRoyaleRound::Phase;
    if (!battleRoyale_ || (battleRoyale_->phase() != Phase::Flight && battleRoyale_->phase() != Phase::Playing) ||
        !battleRoyale_->player(source) || !erangel::withinWorld(position)) return;
    if (battleRoyaleFires_.add(source, actor, position, now))
        ogbg::log::info("battle-royale", "Molotov fire registered; source=" + std::to_string(source) +
            " actor=" + std::to_string(actor));
}

void MatchHost::tickBattleRoyaleFires(std::chrono::steady_clock::time_point now) {
    using PlayerPhase = BattleRoyaleRound::PlayerPhase;
    if (!battleRoyale_ || !battleRoyaleFires_.active()) return;
    auto& round = *battleRoyale_;
    const auto landed = [&](unsigned id) {
        const auto* player = round.player(id);
        return player && player->phase == PlayerPhase::Landed;
    };
    battleRoyaleFires_.prune(now, landed);

    constexpr int molotov = 602003;
    constexpr int burning = ffa::damageType(ffa::FatalDamageType::Burning);
    const auto tickVictim = [&](unsigned id, Peer* human) {
        if (!landed(id) || round.phase() == BattleRoyaleRound::Phase::Finished) return;
        float radius = 40.f, halfHeight = kFfaBotCapsuleHalfHeight;
        if (human) human->connection->ffaCapsule(radius, halfHeight);
        const auto burn = battleRoyaleFires_.update(id, round.player(id)->position, radius, halfHeight, now,
                                                     battleRoyaleMap_, battleRoyaleThrowableTerrain_);
        const auto apply = [&](unsigned source, float damage) {
            if (!landed(id) || round.phase() == BattleRoyaleRound::Phase::Finished) return false;
            float health = 0.f;
            if (human) {
                if (!human->connection->applyBattleRoyaleBurnDamage(damage, health, source == id ? 0 : source))
                    return false;
                round.syncPawnHealth(id, health);
                human->playerHealth = health;
                human->login->testUpdatePlayerHealth(health);
                if (health == 0.f) recordDeathBox(*human);
            } else {
                const auto hit = battleRoyaleBots_.damageBotHealth(round, id, damage, source);
                if (!hit) return false;
                health = hit->second;
                // Bot inventory and corpse lifetime are published by the round's elimination path.
            }
            ogbg::log::info("battle-royale", "Molotov burn; source=" + std::to_string(source) +
                " victim=" + std::to_string(id) + " health=" + std::to_string(health));
            for (auto& [address, observer] : peers_) {
                if (!observer.login || observer.id == id || !observer.sees(id)) continue;
                if (health > 0.f || !observer.login->testRemoteFatalDamage(
                        damage, false, burning, id, source == observer.id ? 0 : source))
                    observer.login->testUpdateRemoteHealth(health, id);
            }
            if (health > 0.f) return true;

            ffa::FatalNotice notice{"", human ? human->login->playerName() : erangel::BotPopulation::name(id),
                                   burning, molotov};
            if (source != id) {
                const auto killer = std::find_if(peers_.begin(), peers_.end(), [&](const auto& entry) {
                    return entry.second.id == source && entry.second.login;
                });
                if (killer != peers_.end()) {
                    auto& peer = killer->second;
                    notice.causer = peer.login->playerName();
                    notice.kills = ++peer.testKills;
                    peer.login->publishBattleRoyaleScore(peer.testKills, 0);
                } else if (battleRoyaleBots_.bot(source)) {
                    notice.causer = erangel::BotPopulation::name(source);
                    notice.kills = static_cast<int>(battleRoyaleBots_.recordKill(source));
                }
                notice.awardKill = notice.kills > 0;
            }
            for (auto& [address, observer] : peers_)
                if (observer.login && observer.login->testFfaWorldReady()) observer.login->sendFfaFatalNotice(notice);
            return false;
        };
        if (burn.due && !apply(burn.source, burn.due * training::kMolotovBurnDamage)) return;
        if (burn.ignite && !apply(burn.enteredSource, training::kMolotovBurnDamage)) return;
        if (human && burn.enteredSource) human->connection->sendFfaBurnVisual();
    };
    for (auto& [address, peer] : peers_)
        if (peer.connection && peer.login) tickVictim(peer.id, &peer);
    for (const auto& bot : battleRoyaleBots_.bots()) tickVictim(bot.id, nullptr);
}

bool MatchHost::resetBattleRoyaleRound() {
    std::mt19937 random{std::random_device{}()};
    std::uniform_real_distribution<double> heading(0., erangel::kFullTurn);
    std::uniform_real_distribution<double> offset(-160000., 160000.);
    std::mt19937 zoneRandom{std::random_device{}()};
    const auto terrain = [this](float x, float y) { return battleRoyaleMap_.botGroundHeight(x, y); };
    auto rules = erangel::soloRules(battleRoyaleMinimumPlayers_, heading(random), offset(random), terrain, zoneRandom);
    if (!rules) rules = erangel::soloRules(battleRoyaleMinimumPlayers_, 0., 0., terrain, zoneRandom);
    if (!rules) {
        ogbg::log::warn("battle-royale", "Erangel terrain has no valid flight and safe-zone layout");
        return false;
    }
    battleRoyaleRules_ = std::move(*rules);
    battleRoyaleRules_.lateJoinThroughWave = battleRoyaleLateJoinWave_;
    battleRoyaleRules_.reinforcementInterval = battleRoyaleFlightInterval_;
    if (battleRoyale_)
        ogbg::log::info("battle-royale", "Erangel round reset; humanPeak=" + std::to_string(battleRoyaleHumanPeak_));
    battleRoyaleHumanPeak_ = 0;
    battleRoyaleAccounts_.clear();
    battleRoyaleScheduledRound_ = false;
    battleRoyaleLastHumanAt_ = {};
    // Stop passive geometry before changing the recording generation. Its jobs
    // contain immutable poses and only read the immutable map/triangle assets.
    watchAimGeometry_.reset();++watchAimGeneration_;
    for(auto& entry:peers_)if(entry.second.connection)entry.second.connection->finishWeaponBehavior("match_boundary");
    battleRoyale_.emplace(battleRoyaleRules_);
    matchId_ = battleRoyale_->battleId();
    ogbg::log::beginMatchLog(matchId_,mapLabel_,modeLabel_,port_);
    battleRoyaleBots_.clear();
    battleRoyaleBotHitHistory_.clear();
    battleRoyaleHumanHits_.clear();
    battleRoyaleVehicleHits_.clear();
    battleRoyaleSupplies_ = {};
    battleRoyaleReportedBotWave_ = 0;
    battleRoyaleBotZoneDeaths_ = 0;
    battleRoyaleBots_.useWalkableStructures(battleRoyaleThrowableTerrain_);
    battleRoyaleVehicles_.clear();
    battleRoyaleFires_ = {};
    deathBoxes_.clear();
    nextDeathBox_ = 1;
    for (auto& [key, door] : battleRoyaleDoors_) door.reset();
    nextBattleRoyaleDrop_ = 1u << 24;
    ffaProbeAppliedHits_.clear();
    battleRoyaleCountdown_ = battleRoyaleLastTick_ = battleRoyaleNextWorldUpdate_ = battleRoyaleNextMotionUpdate_ = {};
    battleRoyaleNextPeerMotionUpdate_ = battleRoyaleNextDamageUpdate_ = {};
    const auto id = erangel::populateGroundLoot(*battleRoyale_, battleRoyaleMap_,
        battleRoyaleThrowableTerrain_, battleRoyaleGroundLoot_, random);
    int channel = 5000;
    std::uniform_int_distribution<int> vehicleType(0, 3);
    std::bernoulli_distribution spawnVehicle(.55);
    for (auto spot : battleRoyaleMap_.vehicles) {
        if (!spawnVehicle(random)) continue;
        auto type = spot.location.z < -150.f ? erangel::VehicleType::Boat :
            static_cast<erangel::VehicleType>(vehicleType(random));
        auto parked = erangel::parkedVehicleSpawn(type, spot, battleRoyaleMap_, battleRoyaleThrowableTerrain_);
        // A narrow motorcycle can use a slope where a four-wheel chassis would hang.
        if (!parked && type != erangel::VehicleType::Motorbike) {
            type = erangel::VehicleType::Motorbike;
            parked = erangel::parkedVehicleSpawn(type, spot, battleRoyaleMap_, battleRoyaleThrowableTerrain_);
        }
        if (!parked) continue;
        const auto spec = erangel::vehicleSpec(type);
        battleRoyaleVehicles_.emplace(channel++, erangel::VehicleState{type, *parked, spec.fuel, {spec.health}});
    }
    ogbg::log::info("battle-royale", "Erangel map placements loaded; loot=" + std::to_string(id) +
        " vehicles=" + std::to_string(battleRoyaleVehicles_.size()));
    ogbg::log::info("battle-royale", "Erangel solo rules initialized; bots=" +
        std::to_string(erangel::BotPopulation::configuredCount()) +
        " human minimum=" + std::to_string(battleRoyaleMinimumPlayers_));
    return true;
}

const char* MatchHost::erangelAdmissionStatus(const std::string& account, bool reserve) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!battleRoyale_ || battleRoyaleEntryKey_.empty()) return "closed";
    const auto& round = *battleRoyale_;
    if (std::any_of(peers_.begin(), peers_.end(), [&](const auto& entry) {
        return entry.second.rejoinIdentity == account && !entry.second.connection->isClosed();
    })) return "connected";
    const auto now = std::chrono::steady_clock::now();
    std::size_t reservedForOthers = 0;
    for (auto it = battleRoyaleReservedEntries_.begin(); it != battleRoyaleReservedEntries_.end();) {
        if (it->second <= now) it = battleRoyaleReservedEntries_.erase(it);
        else {
            if (it->first != account) ++reservedForOthers;
            ++it;
        }
    }
    if (erangelPlayerConnections() + reservedForOthers >= static_cast<std::size_t>(maxPlayers_)) return "closed";
    const auto available = [&](const char* status) {
        // Cover the lobby's 90-second travel ticket, including transfer and clock rounding.
        if (reserve) battleRoyaleReservedEntries_.insert_or_assign(account, now + std::chrono::seconds(92));
        return status;
    };
    if (round.phase() == BattleRoyaleRound::Phase::Waiting)
        return available("waiting");
    // Travel and native startup must finish before the final flight departs.
    constexpr double travelAndStartupSeconds = 20.;
    if (!round.lateJoinAvailableAfter(travelAndStartupSeconds))
        return "closed";
    const auto existing = battleRoyaleAccounts_.find(account);
    if (existing != battleRoyaleAccounts_.end()) {
        const auto* player = round.player(existing->second);
        if (!player || player->phase != BattleRoyaleRound::PlayerPhase::Eliminated ||
            !player->mayReturn || player->returned) return "closed";
    }
    return battleRoyaleBots_.replacementCandidate(round) ? available("late") : "closed";
}

bool MatchHost::prepareErangelOpening(std::int64_t departureEpochMs) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!battleRoyale_ || battleRoyale_->phase() != BattleRoyaleRound::Phase::Waiting ||
        battleRoyaleFirstDeparture_ || erangelPlayerConnections()) return false;
    const auto now = std::chrono::steady_clock::now();
    if (std::any_of(battleRoyaleReservedEntries_.begin(),battleRoyaleReservedEntries_.end(),
                    [&](const auto& entry) { return entry.second > now; })) return false;
    const auto wallMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if (departureEpochMs <= wallMs || departureEpochMs - wallMs > 3600000) return false;
    battleRoyaleFirstDeparture_ = now + std::chrono::milliseconds(departureEpochMs - wallMs);
    battleRoyaleCountdown_ = {};
    return true;
}

std::size_t MatchHost::erangelPlayerConnections() const {
    return std::count_if(peers_.begin(), peers_.end(), [](const auto& entry) {
        return !entry.second.erangelObserver && !entry.second.connection->isClosed();
    });
}

bool MatchHost::erangelObserverHasPlayers() const {
    const auto now = std::chrono::steady_clock::now();
    return std::any_of(peers_.begin(), peers_.end(), [&](const auto& entry) {
        const auto& player = entry.second;
        return player.battleRoyaleEntryCommitted && !player.erangelObserver &&
            now - player.lastPacket < kFfaPeerTimeout && player.connection->observerPlayerConnected();
    });
}

std::optional<MatchHost::ErangelObserverMatch> MatchHost::erangelObserverMatch() const {
    using Phase = BattleRoyaleRound::Phase;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!battleRoyale_ || !erangelObserversEnabled_ || !erangelObserverHasPlayers()) return {};
    const auto phase = battleRoyale_->phase();
    if (phase != Phase::Flight && phase != Phase::Playing) return {};
    const auto humansAlive=static_cast<std::size_t>(std::count_if(battleRoyale_->players().begin(),battleRoyale_->players().end(),[](const auto& entry){
        return !erangel::BotPopulation::isBotId(entry.first) && entry.second.phase!=BattleRoyaleRound::PlayerPhase::Eliminated;
    }));
    return ErangelObserverMatch{matchId_, phase == Phase::Flight ? "flight" : "playing", battleRoyale_->aliveCount(),humansAlive};
}

std::string MatchHost::acceptErangelEntry(Peer& peer, const std::string& ticket) {
    using Phase = BattleRoyaleRound::Phase;
    auto& round = *battleRoyale_;
    if (erangelPlayerConnections() > static_cast<std::size_t>(maxPlayers_)) return "Erangel is full.";
    if (ticket.empty() && round.phase() == Phase::Waiting && !battleRoyaleRequireEntryTicket_) return {};
    const auto account = erangel::entryAccount(ticket,battleRoyaleEntryKey_,battleRoyaleEntryPort_,std::time(nullptr));
    if (!account) return "An authenticated OG:BG entry ticket is required.";
    for (const auto& [address, other] : peers_)
        if (&other!=&peer && other.rejoinIdentity==*account) return "This account is already connected.";

    const auto existing = battleRoyaleAccounts_.find(*account);
    peer.battleRoyaleReturning = existing != battleRoyaleAccounts_.end();
    if (peer.battleRoyaleReturning) peer.id = existing->second;
    if (round.phase()!=Phase::Waiting) {
        const auto seat = battleRoyaleBots_.replacementCandidate(round);
        if (!seat || !round.canQueueReinforcement(peer.id, peer.battleRoyaleReturning, seat))
            return "Late entry is closed, no bot seat is available, or this account has already returned.";
    }
    peer.rejoinIdentity = *account;
    battleRoyaleReservedEntries_.erase(*account);
    peer.login->setFfaPlayerId(peer.id);
    return {};
}

std::string MatchHost::acceptErangelObserver(Peer& peer, const std::string& ticket) {
    using Phase = BattleRoyaleRound::Phase;
    const auto phase = battleRoyale_->phase();
    if (!erangelObserversEnabled_ || (phase != Phase::Flight && phase != Phase::Playing) ||
        !erangelObserverHasPlayers())
        return "This match is no longer available to observe.";
    const auto account = erangel::observerAccount(ticket, battleRoyaleEntryKey_, battleRoyaleEntryPort_,
                                                   matchId_, std::time(nullptr));
    if (!account) return "An authenticated observer ticket for this match is required.";
    std::size_t observers = 0;
    for (const auto& [address, other] : peers_) {
        if (&other == &peer || other.connection->isClosed()) continue;
        if (other.rejoinIdentity == *account) return "This account is already connected.";
        if (other.erangelObserver) ++observers;
    }
    if (observers >= static_cast<std::size_t>(maxPlayers_)) return "The observer session is full.";
    peer.rejoinIdentity = *account;
    peer.erangelObserver = true;
    peer.connection->setObserverOnly();
    peer.login->setErangelObserver([this] {
        const auto zone = battleRoyale_->zone();
        const auto& circle = erangel::observerCircle(zone);
        const float ground = battleRoyaleMap_.botGroundHeight(circle.x,circle.y).value_or(0.f);
        return std::array<float,3>{circle.x,circle.y,(std::max)(ground,0.f) + 15000.f};
    });
    ogbg::log::info("observer", "Erangel observer authenticated; connection=" + std::to_string(peer.id));
    return {};
}

void MatchHost::selectErangelObserverTargets() {
    using Phase = BattleRoyaleRound::Phase;
    using PlayerPhase = BattleRoyaleRound::PlayerPhase;
    if (battleRoyale_->phase() != Phase::Playing || std::none_of(peers_.begin(), peers_.end(), [](const auto& entry) {
        return entry.second.erangelObserver;
    })) return;
    std::vector<unsigned> targets;
    for (const auto& [id, player] : battleRoyale_->players()) {
        if (player.phase == PlayerPhase::Landed || player.phase == PlayerPhase::Falling ||
            player.phase == PlayerPhase::Parachuting) targets.push_back(id);
    }
    for (const auto& [address, peer] : peers_) {
        if (!peer.erangelObserver && !peer.connection->observerPlayerConnected())
            targets.erase(std::remove(targets.begin(), targets.end(), peer.id), targets.end());
    }
    if (targets.empty()) return;

    for (auto& [address, observer] : peers_) {
        if (!observer.erangelObserver || observer.erangelObserverEnding || !observer.login->testFfaSpawnReady()) continue;
        const auto step = observer.connection->takeObserverStep();
        const auto request = observer.login->requestedObserverTarget();
        const auto requested = std::find(targets.begin(), targets.end(), request);
        auto target = std::find(targets.begin(), targets.end(), observer.observerTarget);
        if (requested != targets.end()) {
            observer.connection->confirmObserverTarget();
            target = requested;
        }
        if (target == targets.end()) target = targets.begin();
        else if (step > 0) {
            if (++target == targets.end()) target = targets.begin();
        } else if (step < 0) {
            if (target == targets.begin()) target = targets.end();
            --target;
        }
        observer.observerTarget = *target;
    }
}

void MatchHost::tickBattleRoyale(std::chrono::steady_clock::time_point now) {
    using Phase = BattleRoyaleRound::Phase;
    using PlayerPhase = BattleRoyaleRound::PlayerPhase;
    using Action = net::UeNetConnection::BattleRoyaleAction;
    auto& round = *battleRoyale_;
    const auto previousPhase = round.phase();
    bool newHumanJoined = false;
    for (auto it = peers_.begin(); it != peers_.end();) {
        auto& peer = it->second;
        if (peer.connection->isClosed() || now - peer.lastPacket >= kFfaPeerTimeout) {
            peer.connection->releaseBattleRoyaleVehicle();
            round.leave(peer.id);
            for (auto& entry : peers_) {
                auto& observer = entry.second;
                if (observer.id != peer.id) {
                    for (const auto& [actor, item] : peer.battleRoyaleProjectiles) {
                        net::UeNetConnection::FfaProjectileEvent retire;
                        retire.stage = net::UeNetConnection::FfaProjectileEvent::Retire;
                        retire.sourceActor = actor;
                        retire.item = item;
                        observer.connection->receiveFfaProjectileEvent(retire, peer.id);
                    }
                }
                if (observer.sees(peer.id) && observer.login->testCloseRemotePawn(peer.id))
                    observer.observed.erase(peer.id);
            }
            handshake_.forget(it->first);
            loggedPeerAddresses_.erase(it->first);
            battleRoyaleHumanHits_.erase(peer.id);
            ogbg::log::info("battle-royale", "Erangel player connection retired; player="+std::to_string(peer.id));
            it = peers_.erase(it);
            continue;
        }
        if (!peer.erangelObserver && !peer.battleRoyaleEntryCommitted &&
            !peer.battleRoyaleEntryRejected && peer.login->testFfaSpawnReady()) {
            const bool waiting = previousPhase == Phase::Waiting;
            const auto seat = waiting || peer.rejoinIdentity.empty()
                ? std::optional<BattleRoyaleRound::PlayerId>{} : battleRoyaleBots_.replacementCandidate(round);
            const bool admitted = waiting ? round.join(peer.id) : seat &&
                round.queueReinforcement(peer.id, peer.battleRoyaleReturning, seat);
            if (!admitted) {
                peer.battleRoyaleEntryRejected = true;
                peer.connection->returnToLobby();
                ogbg::log::info("battle-royale", "Erangel entry no longer available after client startup; player=" +
                    std::to_string(peer.id));
            }
            else {
                peer.battleRoyaleEntryCommitted = true;
                newHumanJoined = true;
                if (!peer.rejoinIdentity.empty()) {
                    if (waiting) round.enableReturn(peer.id);
                    battleRoyaleAccounts_.insert_or_assign(peer.rejoinIdentity,peer.id);
                }
                if (waiting) ogbg::log::info("battle-royale", "initial player joined; player=" + std::to_string(peer.id));
                if (seat) ogbg::log::info("battle-royale",
                    std::string(peer.battleRoyaleReturning?"one-time return queued; player=":"late join queued; player=")+
                    std::to_string(peer.id)+" replaced="+erangel::BotPopulation::name(*seat)+
                    " alive="+std::to_string(round.aliveCount()));
            }
        }
        ++it;
    }
    if (newHumanJoined) {
        const auto count = static_cast<std::size_t>(std::count_if(peers_.begin(), peers_.end(), [&](const auto& entry) {
            const auto& player = entry.second;
            return player.battleRoyaleEntryCommitted && !player.erangelObserver &&
                now - player.lastPacket < kFfaPeerTimeout && player.connection->observerPlayerConnected();
        }));
        if (count > battleRoyaleHumanPeak_) {
            battleRoyaleHumanPeak_ = count;
            ogbg::log::info("battle-royale", "Erangel human player peak updated; humanPeak=" + std::to_string(count));
        }
    }
    const bool observerMatchActive = (previousPhase == Phase::Flight || previousPhase == Phase::Playing) &&
        erangelObserverHasPlayers();
    for (auto& [address, peer] : peers_) {
        if (!peer.erangelObserver) continue;
        if (!observerMatchActive) peer.erangelObserverEnding = true;
        if (peer.erangelObserverEnding) peer.connection->returnObserverToLobby();
    }
    const auto playerConnections = erangelPlayerConnections();
    if (playerConnections) battleRoyaleLastHumanAt_ = now;
    if (!playerConnections && previousPhase != Phase::Waiting) {
        const auto seat = round.lateJoinAvailable() && now-battleRoyaleLastHumanAt_<std::chrono::minutes(2)
            ? battleRoyaleBots_.replacementCandidate(round) : std::nullopt;
        const bool canReturn = seat && std::any_of(battleRoyaleAccounts_.begin(),battleRoyaleAccounts_.end(),
            [&](const auto& account) { return round.canQueueReinforcement(account.second, true, seat); });
        if (!canReturn && !(battleRoyaleScheduledRound_ && round.lateJoinAvailable())) {
            resetBattleRoyaleRound();
            return;
        }
    }

    relayBattleRoyaleProjectiles(now);
    if (round.phase() == Phase::Waiting || round.phase() == Phase::Finished) {
        for (auto& [address, peer] : peers_) peer.connection->takeFfaBlasts();
    }
    int countdown = -1;
    if (round.phase() == Phase::Waiting) {
        const auto requestedBots = erangel::BotPopulation::configuredCount();
        const auto humans = round.playerCount();
        const float seconds = battleRoyaleLastTick_ == std::chrono::steady_clock::time_point{} ? 0.f :
            std::chrono::duration<float>(now - battleRoyaleLastTick_).count();
        battleRoyaleLastTick_ = now;
        const bool scheduled = battleRoyaleFirstDeparture_.has_value();
        if (scheduled || humans >= battleRoyaleMinimumPlayers_) {
            if (battleRoyaleCountdown_ == std::chrono::steady_clock::time_point{}) {
                battleRoyaleCountdown_ = scheduled ? *battleRoyaleFirstDeparture_ :
                    now + std::chrono::seconds(erangel::kPreparationSeconds);
                battleRoyaleNextWorldUpdate_ = now;
                const auto initial = (std::max)(std::chrono::seconds::zero(),
                    std::chrono::ceil<std::chrono::seconds>(battleRoyaleCountdown_ - now));
                ogbg::log::info("battle-royale", "Erangel preparation started; humans=" + std::to_string(humans) +
                    " countdown=" + std::to_string(initial.count()));
            }
            if (now >= battleRoyaleCountdown_) {
                const auto bots = battleRoyaleBots_.start(requestedBots, round,
                    battleRoyaleRules_, battleRoyaleMap_, battleRoyaleBotRandom_,battleRoyaleDoors_);
                const bool departed = round.start();
                battleRoyaleFirstDeparture_.reset();
                battleRoyaleScheduledRound_ = scheduled && departed;
                if (!departed) {
                    battleRoyaleCountdown_ = {};
                    ogbg::log::warn("battle-royale", "Erangel could not depart without players or bots");
                    return;
                }
                const auto start = round.manualJumpPosition();
                const auto end = round.forcedJumpPosition();
                ogbg::log::info("battle-royale", "Erangel aircraft departed; humans=" + std::to_string(humans) +
                    " bots=" + std::to_string(bots) +
                    " route=" + std::to_string(start.x) + "," + std::to_string(start.y) + " -> " +
                    std::to_string(end.x) + "," + std::to_string(end.y));
            } else {
                countdown = static_cast<int>(std::chrono::ceil<std::chrono::seconds>(battleRoyaleCountdown_ - now).count());
            }
        } else {
            battleRoyaleCountdown_ = {};
        }
        if (round.phase() == Phase::Waiting) {
            std::vector<erangel::BotPopulation::PreparationTarget> preparationTargets;
            for (const auto& [address,peer] : peers_) {
                if (!round.player(peer.id)) continue;
                const auto motion = peer.connection->testRemoteMotion();
                if (!motion) continue;
                const BattleRoyaleRound::Position position{motion->location[0],motion->location[1],motion->location[2]};
                if (erangel::withinWorld(position)) preparationTargets.emplace_back(peer.id,position);
            }
            battleRoyaleBots_.advancePreparation(requestedBots, humans, battleRoyaleMap_,
                seconds, battleRoyaleBotRandom_, battleRoyaleDoors_, preparationTargets);
        }
    }

    if (round.phase() == Phase::Flight || round.phase() == Phase::Playing) {
        for (auto& entry : battleRoyaleVehicles_) {
            erangel::advanceVehicleCoast(entry.second, now);
            erangel::stopStaleVehicleMovement(entry.second, now);
            battleRoyaleVehicleHits_.remember(entry.first, now, entry.second.spot.location);
        }
        for (auto& entry : peers_) {
            auto& peer = entry.second;
            if (!peer.battleRoyaleEntryCommitted) continue;
            const auto* player = round.player(peer.id);
            if (!player) continue;
            const auto actions = peer.connection->takeBattleRoyaleActions();
            const auto riding = peer.connection->battleRoyaleRidingPosition();
            if (riding && player->phase == PlayerPhase::Landed) {
                auto seat = riding->location;
                if (const auto terrain = battleRoyaleMap_.botGroundHeight(seat.x,seat.y))
                    seat.z = (std::max)(seat.z,*terrain+88.f);
                round.setGroundPosition(peer.id,seat);
            }
            if ((actions & static_cast<unsigned>(Action::Jump)) && peer.battleRoyalePhaseSent == PlayerPhase::Aboard && round.jump(peer.id))
                ogbg::log::info("battle-royale", "manual jump accepted; player=" + std::to_string(peer.id));
            const auto motion = peer.connection->testRemoteMotion();
            bool landedFromLaggedFall = false;
            BattleRoyaleRound::Position laggedLandingPosition{};
            if (motion && motion->timestamp != peer.battleRoyaleLastMoveTimestamp) {
                peer.battleRoyaleLastMoveTimestamp = motion->timestamp;
                const BattleRoyaleRound::Position position{motion->location[0], motion->location[1], motion->location[2]};
                if (erangel::withinWorld(position) && player->phase == PlayerPhase::Landed) {
                    if (!riding) round.setGroundPosition(peer.id, position);
                } else if (erangel::withinWorld(position) && peer.battleRoyalePhaseSent == player->phase) {
                    // The client resolves contact against its loaded level.
                    // The round validates the movement before accepting the transition.
                    const auto interval = std::chrono::duration<float>(now - peer.battleRoyaleLastAirMove).count();
                    const auto floor = battleRoyaleMap_.height(position.x, position.y);
                    const auto roof = (motion->mode == erangel::kWalkingMovement ||
                        motion->mode == erangel::kNavWalkingMovement) ?
                        battleRoyaleThrowableTerrain_.roofHeight(position.x, position.y) : 0.f;
                    const bool ground = erangel::confirmedLanding(position, motion->mode, floor, roof);
                    const bool canLandNow = player->phase == PlayerPhase::Parachuting && ground;
                    const bool accepted = round.updateAirbornePosition(peer.id, position,
                        (std::min)(interval, BattleRoyaleRound::kAirborneSampleWindow), canLandNow);
                    if (accepted) {
                        peer.battleRoyaleLastAirMove = now;
                        if (canLandNow) peer.connection->setBattleRoyaleCanopy(false);
                        else if (ground && player->phase == PlayerPhase::Falling) {
                            landedFromLaggedFall = true;
                            laggedLandingPosition = position;
                        }
                    }
                    if (player->phase == PlayerPhase::Parachuting && now >= peer.battleRoyaleNextContactLog) {
                        peer.battleRoyaleNextContactLog = now + std::chrono::seconds(4);
                        ogbg::log::info("battle-royale", "descent sample; player=" + std::to_string(peer.id) +
                            " z=" + std::to_string(position.z) + " height=" + std::to_string(floor.value_or(-1.f)) +
                            " movement=" + std::to_string(motion->mode) + " accepted=" + std::to_string(accepted));
                    }
                }
            }
            if (player->phase == PlayerPhase::Landed) {
                const auto health = peer.connection->testFfaHealthSnapshot();
                const auto fatalEvent = peer.connection->takeFfaEnvironmentDeath();
                bool eliminatedHere = false;
                if (health && health != peer.playerHealth && round.syncPawnHealth(peer.id, *health)) {
                    if (peer.login->testUpdatePlayerHealth(*health)) peer.playerHealth = health;
                    eliminatedHere = *health == 0.f;
                }
                if (fatalEvent.damage > 0.f && (eliminatedHere || player->phase == PlayerPhase::Eliminated)) {
                    const auto type = static_cast<ffa::FatalDamageType>(fatalEvent.damageType);
                    const char* cause = "environment";
                    switch (type) {
                    case ffa::FatalDamageType::Drowning: cause = "drowning"; break;
                    case ffa::FatalDamageType::Fall: cause = "fall"; break;
                    case ffa::FatalDamageType::Grenade: cause = "grenade"; break;
                    case ffa::FatalDamageType::Burning: cause = "fire"; break;
                    default: break;
                    }
                    ogbg::log::info("battle-royale", "Erangel environmental death; player=" +
                        std::to_string(peer.id) + " cause=" + cause + " damage=" +
                        std::to_string(fatalEvent.damage));
                    recordDeathBox(peer);
                    syncRemoteDeathPosition(peer);
                    for (auto& [observerAddress, observer] : peers_) {
                        if (observer.id == peer.id || !observer.login || !observer.sees(peer.id)) continue;
                        if (fatalEvent.blast) {
                            observer.login->testRemoteRadialDeath(fatalEvent.damage, *fatalEvent.blast, peer.id, peer.id);
                        } else if (!observer.login->testRemoteFatalDamage(
                                       fatalEvent.damage, false, fatalEvent.damageType, peer.id)) {
                            observer.login->testUpdateRemoteHealth(0.f, peer.id);
                        }
                    }
                    if (fatalEvent.damageType && peer.login) {
                        const int item = fatalEvent.blast ? fatalEvent.blast->item
                            : type == ffa::FatalDamageType::Grenade ? 602004
                            : type == ffa::FatalDamageType::Burning ? 602003 : 0;
                        const ffa::FatalNotice notice{"", peer.login->playerName(), fatalEvent.damageType,
                            item, 0, false, false};
                        for (auto& [observerAddress, observer] : peers_) {
                            if (observer.login && observer.login->testFfaWorldReady())
                                observer.login->sendFfaFatalNotice(notice);
                        }
                    }
                }
            } else {
                peer.connection->takeFfaEnvironmentDeath();
            }
            if (player->phase == PlayerPhase::Falling) {
                const float terrain = battleRoyaleMap_.height(player->position.x, player->position.y).value_or(0.f);
                const float height = player->position.z - (std::max)(terrain, 0.f);
                const bool manual = (actions & static_cast<unsigned>(Action::OpenParachute)) &&
                    height <= erangel::kManualParachuteHeight;
                if ((manual || height <= erangel::kAutomaticParachuteHeight) && round.deployParachute(peer.id)) {
                    ogbg::log::info("battle-royale", std::string(manual ? "manual" : "automatic") +
                        " parachute release; player=" + std::to_string(peer.id) + " z=" + std::to_string(player->position.z));
                    if (landedFromLaggedFall && round.updateAirbornePosition(peer.id, laggedLandingPosition, 0.001f, true)) {
                        peer.connection->setBattleRoyaleCanopy(false);
                    }
                }
            }
        }
        for (auto& [address, peer] : peers_) {
            const auto* player = round.player(peer.id);
            if (!battleRoyaleBots_.bots().empty())
                observeFfaBotDifficulty(peer,now,player && player->phase == PlayerPhase::Landed &&
                    !peer.connection->battleRoyaleRidingPosition());
        }
        for (const auto& bot : battleRoyaleBots_.bots()) {
            const auto* target = round.player(bot.id);
            if (target && target->phase == PlayerPhase::Landed)
                battleRoyaleBotHitHistory_.remember(bot.id,now,target->position);
            else battleRoyaleBotHitHistory_.erase(bot.id);
        }
        for (const auto& [address,peer] : peers_) {
            const auto* player = round.player(peer.id);
            if (player && player->phase == PlayerPhase::Landed && !peer.erangelObserver) {
                const auto pose = battleRoyaleHitPose(peer,player->position);
                battleRoyaleHumanHits_.remember(peer.id,now,pose);
                auto anchor = pose.position;
                if (pose.riding) {
                    const auto seat = peer.connection->battleRoyaleVehicleFireAnchor();
                    if (!seat) {
                        peer.connection->setBattleRoyaleVehicleHitSource(std::nullopt);
                        continue;
                    }
                    anchor = *seat;
                }
                auto eye = anchor;
                eye.z += (std::max)(0.f,pose.halfHeight-30.f);
                if (pose.peek && !pose.prone && !pose.riding) {
                    eye.x -= std::sin(pose.yaw)*float(pose.peek)*35.f;
                    eye.y += std::cos(pose.yaw)*float(pose.peek)*35.f;
                }
                peer.connection->setBattleRoyaleVehicleHitSource(
                    net::UeNetConnection::VehicleHitSource{anchor,eye,now,pose.riding});
            } else {
                battleRoyaleHumanHits_.erase(peer.id);
                peer.connection->setBattleRoyaleVehicleHitSource(std::nullopt);
            }
        }
        {
            // Hit and crash processing may enqueue a blast in this same tick.
            // Do not finish the round until its pending casualties are applied.
            auto simultaneous = round.simultaneousDamage();
            processBattleRoyaleHits();
            processBattleRoyaleBlasts();
            processBattleRoyaleVehicleImpacts(now);
            processBattleRoyaleVehicleExplosions();
            tickBattleRoyaleFires(now);
        }
        const auto dt = std::chrono::duration<double>(now - battleRoyaleLastTick_).count();
        battleRoyaleLastTick_ = now;
        round.advance(dt, [](float, float) -> std::optional<float> { return {}; });
        if (round.phase() == Phase::Playing) {
            const bool flying = battleRoyaleSupplies_.flight().has_value();
            battleRoyaleSupplies_.advance(round.playingSeconds(), round.zone(), battleRoyaleMap_,
                battleRoyaleThrowableTerrain_, battleRoyaleSupplyRandom_,
                [this](const erangel::SupplyDrops::Crate& crate, ffa::DeathBoxLoot loot) {
                    DeathBox box;
                    box.position[0] = crate.landing.x;
                    box.position[1] = crate.landing.y;
                    box.position[2] = crate.landing.z;
                    box.expires = (std::chrono::steady_clock::time_point::max)();
                    box.loot = std::move(loot);
                    deathBoxes_.emplace(nextDeathBox_++, std::move(box));
                    ogbg::log::info("airdrop", "Crate " + std::to_string(crate.id) +
                        " landed at " + std::to_string(crate.landing.x) + "," + std::to_string(crate.landing.y) +
                        "; loot is available.");
                });
            if (!flying && battleRoyaleSupplies_.flight())
                ogbg::log::info("airdrop", "Supply flight " + std::to_string(battleRoyaleSupplies_.flight()->id) +
                    " started.");
        }
        if (!battleRoyaleBots_.bots().empty() && round.phase() != Phase::Finished) {
            const auto pursuitCount = battleRoyaleBots_.counters().humanPursuits;
            std::vector<BattleRoyaleRound::PlayerId> humans;
            erangel::BotPopulation::HumanDifficulty difficulty;
            humans.reserve(peers_.size());
            for (const auto& [address, peer] : peers_) {
                humans.push_back(peer.id);
                difficulty.emplace(peer.id,peer.botDifficulty.settings());
            }
            battleRoyaleBots_.advance(round, battleRoyaleMap_, static_cast<float>(dt), battleRoyaleBotRandom_,humans,difficulty);
            if (battleRoyaleBots_.counters().humanPursuits != pursuitCount)
                ogbg::log::info("erangel-bots", "Pursuits started; total=" +
                    std::to_string(battleRoyaleBots_.counters().humanPursuits));
            processBattleRoyaleBotShots();
        }
        const bool syncZoneDamage = now >= battleRoyaleNextDamageUpdate_;
        if (syncZoneDamage) battleRoyaleNextDamageUpdate_ = now + std::chrono::milliseconds(250);
        for (auto& entry : peers_) {
            auto& peer = entry.second;
            const auto* player = round.player(peer.id);
            if (!player || player->pendingZoneDamage <= 0.f || (player->health > 0.f && !syncZoneDamage)) continue;
            const auto health = peer.connection->testFfaHealthSnapshot();
            if (!health) continue;
            const float damage = player->health == 0.f ? *health : player->pendingZoneDamage;
            if (!peer.connection->applyBattleRoyaleZoneDamage(damage)) continue;
            round.acknowledgeZoneDamage(peer.id);
            const auto after = peer.connection->testFfaHealthSnapshot();
            if (after && peer.login->testUpdatePlayerHealth(*after)) peer.playerHealth = after;
            if (*health > 0.f && after == 0.f) recordDeathBox(peer);
        }
    }

    publishBattleRoyaleEliminations(now);
    const auto wave = round.zone().wave;
    if (round.phase() == Phase::Playing && wave != battleRoyaleReportedBotWave_ &&
        !battleRoyaleBots_.bots().empty()) {
        battleRoyaleReportedBotWave_ = wave;
        const auto activeBots = std::count_if(round.players().begin(), round.players().end(), [](const auto& entry) {
            return erangel::BotPopulation::isBotId(entry.first) && entry.second.phase != PlayerPhase::Eliminated;
        });
        ogbg::log::info("erangel-bots", "Phase " + std::to_string(wave) +
            " started; alive=" + std::to_string(activeBots) +
            " botKills=" + std::to_string(battleRoyaleBots_.counters().botsKilledByBots) +
            " blueZoneDeaths=" + std::to_string(battleRoyaleBotZoneDeaths_));
    }
    const bool worldUpdate = round.phase() != previousPhase || now >= battleRoyaleNextWorldUpdate_;
    const bool motionUpdate = now >= battleRoyaleNextMotionUpdate_;
    if (worldUpdate) battleRoyaleNextWorldUpdate_ = now + std::chrono::seconds(1);
    if (motionUpdate) {
        const auto interval = round.phase() == Phase::Waiting ? 60 : 150;
        battleRoyaleNextMotionUpdate_ = now + std::chrono::milliseconds(interval);
    }
    if (motionUpdate) selectErangelObserverTargets();
    const bool peerMotionUpdate = now >= battleRoyaleNextPeerMotionUpdate_;
    if (peerMotionUpdate) {
        const int interval = round.phase() == Phase::Waiting ? 60 : peers_.size() <= 16 ? 90 : 120;
        battleRoyaleNextPeerMotionUpdate_ = now + std::chrono::milliseconds(interval);
    }
    syncBattleRoyalePeers(peerMotionUpdate, now);
    if (motionUpdate) syncBattleRoyaleBots();
    if (round.phase() == Phase::Waiting) presentBattleRoyalePreparationShots();
    if (round.phase() == Phase::Finished && previousPhase != Phase::Finished)
        ogbg::log::info("battle-royale", "Erangel round finished; survivor=" + std::to_string(round.winner().value_or(0)) +
            " humanPeak=" + std::to_string(battleRoyaleHumanPeak_));
    if (previousPhase == Phase::Flight && round.phase() == Phase::Playing)
        ogbg::log::info("battle-royale", "Erangel aircraft exited the map");
    const auto waitingBots = round.phase() == Phase::Waiting ? erangel::BotPopulation::startingCount(
        erangel::BotPopulation::configuredCount(), round.playerCount()) : 0;
    const auto start = round.manualJumpPosition();
    const auto end = round.forcedJumpPosition();
    const auto joined = round.phase() == Phase::Waiting ? round.playerCount() + waitingBots : round.startingPlayerCount();
    const erangel::WorldState world{round.phase(), round.zone(), start, end, start, end, countdown,
        static_cast<int>(joined), static_cast<int>(round.aliveCount() + waitingBots),
        static_cast<int>(round.aboardCount())};
    const auto plannedFlight = worldUpdate ? round.plannedReinforcementFlight() : std::nullopt;
    const auto& flight = round.reinforcementFlight();
    std::vector<erangel::ObserverMapPlayer> mapPlayers;
    if (motionUpdate && std::any_of(peers_.begin(), peers_.end(), [](const auto& entry) {
        const auto& peer = entry.second;
        return peer.erangelObserver && !peer.erangelObserverEnding && peer.login->testFfaSpawnReady();
    })) {
        mapPlayers.reserve(round.aliveCount());
        int displayTeam = 0;
        for (const auto& [id, player] : round.players()) {
            if (player.phase == PlayerPhase::Eliminated || player.phase == PlayerPhase::WaitingForReinforcement)
                continue;
            int liveState = 0; // ExtraPlayerLiveState::InDefault
            if (player.phase == PlayerPhase::Aboard) liveState = 1; // InPlane
            if (player.phase == PlayerPhase::Falling || player.phase == PlayerPhase::Parachuting) liveState = 2;
            const auto& position = player.position;
            erangel::ObserverMapPlayer item{257u + id, static_cast<int>(id), {},
                {static_cast<int>(std::lround(position.x)), static_cast<int>(std::lround(position.y)),
                 static_cast<int>(std::lround(position.z))},
                static_cast<int>(std::lround(player.health)), 0, liveState};
            if (const auto* bot = battleRoyaleBots_.bot(id)) {
                item.name = erangel::BotPopulation::name(id);
                item.kills = static_cast<int>(bot->kills);
                const auto angle=[](float radians){return static_cast<std::uint32_t>(std::lround(radians*65536.f/6.28318530718f))&65535u;};
                item.view=(angle(bot->yaw)<<16)|angle(bot->pitch);
            } else {
                const auto human = std::find_if(peers_.begin(), peers_.end(), [&](const auto& entry) {
                    const auto& peer = entry.second;
                    return peer.id == id && !peer.erangelObserver && peer.connection->observerPlayerConnected();
                });
                if (human == peers_.end()) continue;
                const auto& peer = human->second;
                item.name = peer.login->playerName();
                item.kills = peer.testKills;
                if (const auto combat=peer.connection->testRemoteCombat()) item.view=combat->view;
                if (peer.connection->battleRoyaleRidingPosition()) item.liveState = 3; // InVehicle
            }
            item.team = ++displayTeam; // The stock observer UI accepts compact team numbers even in solo.
            mapPlayers.push_back(std::move(item));
        }
    }
    for (auto& entry : peers_) {
        auto& peer = entry.second;
        if (peer.erangelObserver) {
            if (peer.erangelObserverEnding || !peer.login->testFfaSpawnReady()) continue;
            if (worldUpdate) {
                auto observerWorld = world;
                observerWorld.observerElapsedSeconds = static_cast<unsigned>(round.matchSeconds());
                peer.login->publishBattleRoyaleWorld(observerWorld);
            }
            if (motionUpdate) peer.login->publishErangelObserverMap(mapPlayers);
            peer.login->publishBattleRoyaleSupplies(battleRoyaleSupplies_, round.playingSeconds());
            if (round.phase() == Phase::Flight)
                peer.login->publishBattleRoyaleAircraft(round.aircraftPosition(), erangel::flightVelocity(battleRoyaleRules_));
            const auto target = peer.observerTarget;
            const auto* watching = round.player(target);
            if (motionUpdate || worldUpdate) {
                const auto camera = peer.connection->freeObserverLocation();
                if (camera || (watching && watching->phase == PlayerPhase::Landed)) {
                    const auto origin = camera ? BattleRoyaleRound::Position{(*camera)[0], (*camera)[1], (*camera)[2]}
                                               : watching->position;
                    syncBattleRoyaleVehicles(peer, origin);
                    syncBattleRoyaleDoors(peer, origin);
                    if (worldUpdate) syncBattleRoyaleLoot(peer, origin);
                }
            }
            if ((target ? peer.sees(target) : round.phase() == Phase::Flight) &&
                peer.publishedObserverTarget != target && peer.login->followErangelObserverTarget(target)) {
                peer.publishedObserverTarget = target;
                ogbg::log::info("observer", "Observer camera following target=" + std::to_string(target));
            }
            if (target && peer.publishedObserverTarget == target && peer.sees(target)) {
                peer.login->closeBattleRoyaleAircraft();
                if (const auto* bot = battleRoyaleBots_.bot(target)) {
                    peer.login->updateObserverView(bot->kills);
                    if (worldUpdate) {
                        std::vector<inventory::Item> items;
                        std::uint64_t serial = std::uint64_t(target) << 32;
                        const auto add = [&](int itemId, int count, bool equipped, float durability=-1.f) {
                            const auto* definition = training::itemDefinition(itemId);
                            if (!definition || count<=0) return;
                            auto item = inventory::trainingItem(*definition,++serial,count);
                            item.equipped=equipped;
                            if (durability>=0.f) item.additionalData.push_back({"RemainingDuability",durability,{}});
                            items.push_back(std::move(item));
                        };
                        for (const auto& gun : bot->loadout.guns) add(gun.item,1,true);
                        for (const auto& [item,count] : bot->loadout.ammunition) add(item,count,false);
                        for (const auto& gear : bot->loadout.gear) add(gear.item,1,true,gear.durability);
                        add(601002,bot->firstAidKits,false);
                        peer.login->publishObserverInventory(items);
                    }
                } else {
                    const auto player = std::find_if(peers_.begin(), peers_.end(), [&](const auto& entry) {
                        return !entry.second.erangelObserver && entry.second.id == target;
                    });
                    if (player != peers_.end()) {
                        peer.login->updateObserverView(player->second.testKills);
                        if (worldUpdate) peer.login->publishObserverInventory(player->second.connection->observerInventory());
                    }
                }
            } else {
                peer.login->updateObserverView();
                if (worldUpdate) peer.login->publishObserverInventory({});
            }
            continue;
        }
        // An account returning with the same player ID still has its old
        // elimination record until the new client is ready and admitted.
        const auto* player = peer.battleRoyaleEntryCommitted ? round.player(peer.id) : nullptr;
        const bool waitingForFlight = player && player->phase == PlayerPhase::WaitingForReinforcement;
        const bool boarding = flight && player && player->reinforcement && player->phase == PlayerPhase::Aboard &&
            peer.battleRoyaleReinforcementDeparture != flight->departure;
        if (boarding) peer.battleRoyaleReinforcementDeparture = flight->departure;
        const bool reinforcementFlight = round.phase() != Phase::Finished && flight && player && !waitingForFlight &&
            peer.battleRoyaleReinforcementDeparture == flight->departure;
        if (worldUpdate || boarding) {
            auto personal = world;
            if (waitingForFlight || (!player && round.phase() != Phase::Waiting)) {
                personal.phase = Phase::Waiting;
                personal.countdown = waitingForFlight ? round.reinforcementCountdown() : -1;
                personal.hideZone = true;
                personal.silentCountdown = waitingForFlight;
                personal.flightStart = personal.canJump = waitingForFlight && plannedFlight
                    ? plannedFlight->start : BattleRoyaleRound::Position{};
                personal.flightEnd = personal.forcedJump = waitingForFlight && plannedFlight
                    ? plannedFlight->end : BattleRoyaleRound::Position{};
            } else if (reinforcementFlight) {
                personal.phase = Phase::Flight;
                personal.flightStart = personal.canJump = flight->start;
                personal.flightEnd = personal.forcedJump = flight->end;
                personal.aboard = static_cast<int>(round.aboardCount());
            }
            peer.login->publishBattleRoyaleWorld(personal);
        }
        if (!peer.connection->setBattleRoyalePreparation(player && (round.phase() == Phase::Waiting || waitingForFlight))) {
            peer.connection->close("Erangel preparation inventory reset failed");
            continue;
        }
        if (round.phase() == Phase::Waiting) continue;
        if (!player || waitingForFlight) continue;
        // The match tick runs every 30 ms. Supply actors move too quickly for the 150 ms pawn cadence.
        peer.login->publishBattleRoyaleSupplies(battleRoyaleSupplies_, round.playingSeconds());
        const bool drivingAllowed = player->phase == PlayerPhase::Landed && round.phase() != Phase::Finished;
        peer.connection->setBattleRoyaleVehicleAccess(drivingAllowed);
        if (worldUpdate && drivingAllowed && peer.battleRoyaleLandingKitAt != std::chrono::steady_clock::time_point{} &&
            now >= peer.battleRoyaleLandingKitAt) {
            if (player->reinforcement && !peer.lateSmg) {
                constexpr std::array smgs{102001,102002,102003,102004};
                constexpr std::array pistols{106001,106002,106003,106004,106005,106009};
                peer.lateSmg=smgs[std::uniform_int_distribution<std::size_t>(0,smgs.size()-1)(battleRoyaleBotRandom_)];
                peer.latePistol=pistols[std::uniform_int_distribution<std::size_t>(0,pistols.size()-1)(battleRoyaleBotRandom_)];
            }
            if (peer.connection->grantBattleRoyaleLandingKit(peer.lateSmg,peer.latePistol)) {
                peer.battleRoyaleLandingKitAt = {};
                ogbg::log::info("battle-royale", "Erangel landing kit granted; player=" + std::to_string(peer.id) +
                    " reinforcement=" + std::to_string(player->reinforcement) + " smg="+std::to_string(peer.lateSmg)+
                    " pistol="+std::to_string(peer.latePistol));
            }
        }
        if (!drivingAllowed) peer.connection->releaseBattleRoyaleVehicle();
        const bool descending = player->phase == PlayerPhase::Falling || player->phase == PlayerPhase::Parachuting;
        if (peerMotionUpdate && (drivingAllowed || (descending && round.phase() != Phase::Finished))) {
            auto origin = player->position;
            float extraRange = 0.f;
            if (descending && peer.battleRoyalePhaseSent == player->phase &&
                peer.battleRoyaleLastAirMove != std::chrono::steady_clock::time_point{}) {
                // Some stock clients report no pawn movement during a long glide. Only
                // vehicle relevance uses the camera or the uncertainty in pawn position.
                const float age = std::chrono::duration<float>(now - peer.battleRoyaleLastAirMove).count();
                const float travel = (std::min)(age, BattleRoyaleRound::kAirborneSampleWindow) * battleRoyaleRules_.steeringSpeed;
                const auto camera = peer.connection->recentPlayerCamera(now);
                if (camera && std::hypot((*camera)[0] - origin.x, (*camera)[1] - origin.y) <= travel + 1000.f &&
                    (*camera)[2] <= origin.z + 1000.f && (*camera)[2] >= origin.z - age * battleRoyaleRules_.freeFallSpeed - 1200.f) {
                    origin = {(*camera)[0], (*camera)[1], (*camera)[2]};
                } else {
                    extraRange = (std::min)(50000.f, travel);
                }
            }
            syncBattleRoyaleVehicles(peer, origin, extraRange);
        }
        if (motionUpdate && drivingAllowed) syncBattleRoyaleDoors(peer,player->position);
        if (player->rank && !peer.battleRoyaleRankSent) {
            if (peer.login->publishBattleRoyaleScore(peer.testKills, player->rank, player->survivalSeconds)) {
                peer.battleRoyaleRankSent = true;
                ogbg::log::info("battle-royale", "Erangel result sent; player="+std::to_string(peer.id)+
                    " rank="+std::to_string(player->rank)+" survivalSeconds="+std::to_string(player->survivalSeconds));
            }
        }
        if (player->phase == PlayerPhase::Landed) {
            if (worldUpdate) syncBattleRoyaleLoot(peer, player->position);
            sendPendingBattleRoyaleLoot(peer, player->position, now);
        }
        const bool aboard = player->phase == PlayerPhase::Aboard;
        if (reinforcementFlight) peer.login->publishBattleRoyaleAircraft(flight->position,flight->velocity);
        else if (round.phase() == Phase::Flight)
            peer.login->publishBattleRoyaleAircraft(round.aircraftPosition(), erangel::flightVelocity(battleRoyaleRules_));
        const bool phaseChanged = peer.battleRoyalePhaseSent != player->phase;
        const auto landingMotion = phaseChanged && player->phase == PlayerPhase::Landed ?
            peer.connection->testRemoteMotion() : std::nullopt;
        const bool swimming = landingMotion && landingMotion->mode == erangel::kSwimmingMovement;
        if (phaseChanged && peer.login->publishBattleRoyalePlayer(player->phase, player->position, swimming)) {
            peer.battleRoyalePhaseSent = player->phase;
            peer.battleRoyaleLastAirMove = now;
            if (player->phase == PlayerPhase::Landed)
                peer.battleRoyaleLandingKitAt = player->reinforcement ? now : now + std::chrono::seconds(erangel::kLandingKitSeconds);
            ogbg::log::info("battle-royale", "player=" + std::to_string(peer.id) + " phase=" +
                std::to_string(static_cast<int>(player->phase)) + " position=" +
                std::to_string(player->position.x) + "," + std::to_string(player->position.y) + "," +
                std::to_string(player->position.z));
            if (swimming) ogbg::log::info("battle-royale", "water landing movement enabled; player=" +
                std::to_string(peer.id));
        } else if (aboard && motionUpdate && peer.battleRoyalePhaseSent == PlayerPhase::Aboard) {
            peer.connection->correctBattleRoyalePosition(player->position, 5);
        }
        if (!reinforcementFlight && round.phase() != Phase::Flight && (!aboard || round.phase() == Phase::Finished) &&
            (peer.battleRoyalePhaseSent != PlayerPhase::Aboard || round.phase() == Phase::Finished))
            peer.login->closeBattleRoyaleAircraft();
    }
}

bool MatchHost::start(const MapEntry& map, const ModeEntry& mode, const std::string& bindAddress,
                      unsigned short port, int maxPlayers) {
    if (running_.load()) {
        ogbg::log::warn("match", "a match is already running; stop it first");
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    traceLocalLootAndVehicles_ = bindAddress == "127.0.0.1" && std::getenv("LITE_CPP_TEST_PRIVATE_BR_POSITION");
    mapLabel_ = map.label;
    mapPath_ = map.assetPath;
    modeLabel_ = mode.label;
    gameModeClass_ = mode.gameModeClass;
    maxPlayers_ = maxPlayers;
    watchAimGeometry_.reset();++watchAimGeneration_;
    battleRoyale_.reset();
    battleRoyaleReservedEntries_.clear();
    erangelObserversEnabled_ = false;
    battleRoyaleVehicles_.clear();
    if (mode.matchModeId == 101 && std::getenv("LITE_CPP_MATCH_ERANGEL_BR")) {
        battleRoyaleMinimumPlayers_ = 1;
        battleRoyaleLateJoinWave_ = 0;
        battleRoyaleEntryPort_ = port;
        battleRoyaleEntryKey_.clear();
        const auto* requireTicket = std::getenv("LITE_CPP_ERANGEL_REQUIRE_ENTRY_TICKET");
        battleRoyaleRequireEntryTicket_ = requireTicket && std::strcmp(requireTicket, "1") == 0;
        erangel::LateJoinConfig late;
        const auto* configPath=std::getenv("LITE_CPP_ERANGEL_LATE_JOIN_CONFIG");
        std::ifstream settings(configPath ? configPath : "ErangelLateJoin.ini");
        if ((configPath && !settings) || (settings && !erangel::readLateJoinConfig(settings,late))) {
            ogbg::log::warn("battle-royale","Cannot read Erangel late-join configuration");
            return false;
        }
        const auto* legacyWave=std::getenv("LITE_CPP_ERANGEL_LATE_JOIN_WAVE");
        if (!settings.is_open() && legacyWave &&
            !erangel::lateJoinNumber(legacyWave,0,9,late.lastZonePhase)) return false;
        const auto* key=std::getenv("LITE_CPP_ERANGEL_ENTRY_KEY");
        if (key && *key) {
            if (std::strlen(key)<32) return false;
            battleRoyaleEntryKey_=key;
            battleRoyaleLateJoinWave_=late.lastZonePhase;
            const auto* observe = std::getenv("LITE_CPP_ERANGEL_OBSERVERS");
            erangelObserversEnabled_ = observe && std::strcmp(observe, "1") == 0;
        } else if (battleRoyaleRequireEntryTicket_ || (legacyWave && late.lastZonePhase && !settings.is_open())) {
            ogbg::log::warn("battle-royale","Signed Erangel entry requires an account-ticket key");
            return false;
        }
        battleRoyaleFlightInterval_=late.flightIntervalSeconds;
        ogbg::log::info("battle-royale","Signed late entry last phase="+std::to_string(battleRoyaleLateJoinWave_)+
            " flight interval seconds="+std::to_string(battleRoyaleFlightInterval_));
        if (const auto* configured = std::getenv("LITE_CPP_ERANGEL_MIN_HUMANS")) {
            char* end = nullptr;
            const auto minimum = std::strtol(configured, &end, 10);
            if (end == configured || *end || minimum < 1 || minimum > maxPlayers ||
                minimum > static_cast<long>(erangel::kErangelPlayerLimit)) {
                ogbg::log::warn("battle-royale", "Invalid Erangel minimum human player count");
                return false;
            }
            battleRoyaleMinimumPlayers_ = static_cast<std::size_t>(minimum);
        }
        if (const auto* configured = std::getenv("LITE_CPP_ERANGEL_FIRST_DEPARTURE_EPOCH_MS")) {
            const std::string_view value(configured);
            std::int64_t epochMs = 0;
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, epochMs);
            const auto wallMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            constexpr auto maximumCountdown = std::chrono::milliseconds(
                1000LL * (std::numeric_limits<int>::max)());
            if (parsed.ec != std::errc{} || parsed.ptr != end || epochMs <= 0 ||
                epochMs > wallMs + maximumCountdown.count()) {
                ogbg::log::warn("battle-royale", "Invalid Erangel opening departure time");
                return false;
            }
            battleRoyaleFirstDeparture_ = std::chrono::steady_clock::now() +
                std::chrono::milliseconds((std::max)(std::int64_t{0}, epochMs - wallMs));
        }
        std::ifstream mapData("RuntimeAssets/ErangelMap-v1.txt");
        if (!mapData || !battleRoyaleMap_.load(mapData)) {
            ogbg::log::warn("battle-royale", "Erangel gameplay placement data unavailable or invalid");
            return false;
        }
        std::ifstream nativeTerrain("RuntimeAssets/ErangelTerrain-v3.bin", std::ios::binary);
        if (nativeTerrain) {
            if (!battleRoyaleMap_.loadNativeTerrain(nativeTerrain)) {
                ogbg::log::warn("battle-royale","Erangel native terrain is invalid");
                return false;
            }
            ogbg::log::info("battle-royale","Erangel native two-metre terrain loaded");
        }
        std::ifstream fineTerrain("RuntimeAssets/ErangelTerrain-v2.bin", std::ios::binary);
        if (fineTerrain && !battleRoyaleMap_.loadFineTerrain(fineTerrain)) {
            ogbg::log::warn("battle-royale", "Erangel detailed terrain is invalid");
            return false;
        }
        if (fineTerrain.eof()) ogbg::log::info("battle-royale", "Loaded detailed Erangel terrain");
        std::ifstream botBuildings("RuntimeAssets/ErangelBotBuildings-v1.txt");
        if (botBuildings && !battleRoyaleMap_.loadBotBuildings(botBuildings)) {
            ogbg::log::warn("battle-royale", "Erangel bot building bounds are invalid");
            return false;
        }
        if (!battleRoyaleMap_.botBuildings.empty())
            ogbg::log::info("battle-royale", "Loaded Erangel bot building bounds: " +
                std::to_string(battleRoyaleMap_.botBuildings.size()));
        std::ifstream doors("RuntimeAssets/ErangelDoors-v2.txt");
        if (!doors) doors.open("RuntimeAssets/ErangelDoors-v1.txt");
        if (!doors || !erangel::loadDoors(doors, battleRoyaleDoors_)) {
            ogbg::log::warn("battle-royale", "Erangel door placement data unavailable or invalid");
            return false;
        }
        battleRoyaleThrowableTerrain_.setBuildings(battleRoyaleMap_.botBuildings, {});
        std::ifstream throwableCollision("RuntimeAssets/ErangelThrowableCollision-v1.bin", std::ios::binary);
        if (throwableCollision) {
            if (!battleRoyaleThrowableTerrain_.loadThrowableCollision(throwableCollision)) {
                ogbg::log::warn("battle-royale", "Erangel throwable collision geometry is invalid");
                return false;
            }
            ogbg::log::info("battle-royale", "Loaded Erangel throwable building collision: " +
                std::to_string(battleRoyaleThrowableTerrain_.throwableCollisionPlacements()) + " placements");
        }
        std::ifstream weaponPropCollision("RuntimeAssets/ErangelWeaponCollision-v1.bin", std::ios::binary);
        if (weaponPropCollision) {
            if (battleRoyaleThrowableTerrain_.loadWeaponPropCollision(weaponPropCollision)) {
                ogbg::log::info("battle-royale", "Loaded precise Erangel weapon prop collision: " +
                    std::to_string(battleRoyaleThrowableTerrain_.weaponPropCollisionPlacements()) + " placements");
            } else {
                // Optional data must fail closed to the legacy prop checks,
                // never prevent an otherwise valid map from loading.
                ogbg::log::warn("battle-royale", "Erangel weapon prop collision invalid; keeping legacy prop checks");
            }
        }
        std::ifstream lootPropCollision("RuntimeAssets/ErangelLootCollision-v1.bin", std::ios::binary);
        if (lootPropCollision && !battleRoyaleThrowableTerrain_.loadLootPropCollision(lootPropCollision)) {
            ogbg::log::warn("battle-royale", "Erangel loot prop collision geometry is invalid");
            return false;
        }
        battleRoyaleGroundLoot_ = erangel::prepareGroundLoot(battleRoyaleMap_, battleRoyaleThrowableTerrain_);
        port_ = port;
        if (!resetBattleRoyaleRound()) return false;
    }

    continuousFfa_ = std::getenv("LITE_CPP_TEST_PERIVERKA_FFA") &&
                     std::getenv("LITE_CPP_PERIVERKA_CONTINUOUS");
    const bool bodieMatch = bodie::enabled();
    const auto* adaptiveBots = std::getenv("LITE_CPP_TEST_DM_ADAPTIVE_BOTS");
    const bool periverkaAdaptive = adaptiveBots && std::strcmp(adaptiveBots,"1") == 0;
    ffaBotAdaptiveDifficulty_ = continuousFfa_ && !battleRoyale_ &&
        (bodieMatch ? bodie::localTargetCount() != 0 : periverkaAdaptive);
    if (ffaBotAdaptiveDifficulty_) ogbg::log::info("ffa-bot-difficulty",
        bodieMatch ? "Bodie adaptive aim enabled" : "Periverka adaptive aim enabled");
    const auto* fillBots = std::getenv("LITE_CPP_PERIVERKA_FILL_BOTS");
    ffaBotFillEnabled_ = continuousFfa_ && !battleRoyale_ && fillBots && std::strcmp(fillBots,"1") == 0;
    ffaBotFillLimit_ = ffaBotFillEnabled_
        ? configuredFfaBotCount("LITE_CPP_PERIVERKA_FILL_BOT_LIMIT", kFfaBotFillTarget) : 0;
    const auto legacyBotCount = std::getenv("LITE_CPP_PERIVERKA_TEST_BOTS") ? ffa::kLegacyPeriverkaBotCount : 0;
    ffaBotCount_ = ffaBotFillEnabled_ ? ffaBotFillLimit_ : continuousFfa_
        ? configuredFfaBotCount("LITE_CPP_PERIVERKA_TEST_BOT_COUNT", legacyBotCount) : 0;
    if (bodieMatch) ffaBotCount_ = bodie::localTargetCount() ? bodie::kMaxPlayers : 0;
    bodieScores_={};
    if (ffaBotFillEnabled_)
        ogbg::log::info("ffa-bot","Periverka bot fill enabled; target="+std::to_string(kFfaBotFillTarget)+
            " bot limit="+std::to_string(ffaBotFillLimit_));
    else if(continuousFfa_)ogbg::log::info("ffa",std::string(bodie::enabled()?"Bodie test targets: ":"Periverka bot count: ")+std::to_string(ffaBotCount_));
    ffaBotRetiring_ = {};
    ffaBotTickOffset_ = 0;
    nextBodieBotSpawn_={};
    bodieActiveBots_={};
    bodieSidesSwapped_=false;
    ffaBots_={};
    ffaBotNavigation_=ffa::PeriverkaBotNavigation(bodie::enabled());
    ffaBotNoise_.clear();
    nextFfaBotNoiseSample_={};
    datagramCount_ = 0;
    byteCount_ = 0;
    loggedDatagrams_ = kMaxLoggedDatagrams;
    handshakePackets_ = 0;
    shapes_.clear();
    peers_.clear();
    disconnectedFfaPlayers_.clear();
    testFfaLoot_.reset();testFfaLootStart_={};
    testFfaDrops_.reset();
    deathBoxes_.clear();nextDeathBox_=1;
    testFfaClockStart_={};
    testFfaFinishAt_={};
    testFfaRoundFinished_=false;
    finalFfaScores_.clear();
    ffaFirstKillTaken_=false;
    ffaClockOrigin_=1.f;
    peerAddress_.clear();
    loggedPeerAddresses_.clear();
    nextPlayerId_=1;
    ffaProbeAppliedHits_.clear();
    havePeer_ = false;
    peer_ = sockaddr_in{};
    handshake_.start();

    if (!socket_.start(bindAddress, port,
                       [this](const std::vector<unsigned char>& payload, const sockaddr_in& peer) {
                           onPacket(payload, peer);
                       })) {
        return false;
    }

    port_ = socket_.port();
    if (battleRoyale_) ogbg::log::info("match-id", "worker listening; udp=" + std::to_string(port_));
    else resetArenaMatchIdentity();
    running_.store(true);
    if (ffaBotCount_) {
        cancelFfaBotNavigation_.store(false, std::memory_order_relaxed);
        try {
            ffaBotNavigationBuild_ = std::async(std::launch::async, [this] {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                return buildFfaBotNavigation(cancelFfaBotNavigation_);
            });
        } catch (const std::exception& error) {
            ogbg::log::warn("ffa-bot", std::string("could not start arena navigation precomputation: ") + error.what());
        }
    }

    // Replication paces itself off this tick; the engine sends its actor updates once per frame,
    // not in one burst, and the client's receive queue drops a burst mid-open.
    tickThread_ = std::thread([this] {
        const bool bodieMatch=bodie::enabled();
        while (running_.load()) {
            Sleep(30);
            std::lock_guard<std::mutex> lock(mutex_);
            try{recordPlayerWatch();}catch(...){}
            ffa::RoundClock clock{ffaClockOrigin_,0};
            if(testFfaClockStart_!=std::chrono::steady_clock::time_point{}){
                const auto elapsed=std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::steady_clock::now()-testFfaClockStart_).count();
                clock=ffa::roundClock(ffaClockOrigin_,static_cast<unsigned>(elapsed),
                                      NativeTrainingStartup::testFfaWarmupSeconds());
            }
            for (auto& named : peers_) {
                if (named.second.login) {
                    named.second.login->tickReplication(clock);
                }
                if (named.second.connection) {
                    named.second.connection->tickTrainingWeapon();
                }
            }
            const auto replicateBulletImpacts=[&]{
                for(auto& source:peers_)if(source.second.connection&&source.second.login&&source.second.login->testFfaSpawnReady()){
                    const auto events=source.second.connection->takeBulletImpacts();
                    for(auto& destination:peers_)if(destination.first!=source.first&&destination.second.connection&&destination.second.login&&destination.second.login->testFfaSpawnReady())
                        for(const auto& event:events)destination.second.connection->receiveBulletImpact(event,source.second.id);
                }
            };
            if (battleRoyale_) {
                tickBattleRoyale(std::chrono::steady_clock::now());
                replicateBulletImpacts();
                const auto playbackTime = std::chrono::steady_clock::now();
                for (auto& entry : peers_) {
                    auto& peer = entry.second;
                    if (!peer.connection) continue;
                    if (peer.erangelObserver) peer.connection->advanceObserverPresentation(playbackTime);
                    peer.connection->flush();
                }
                continue;
            }
            if(continuousFfa_)removeInactiveFfaPeers(std::chrono::steady_clock::now());
            if(ffaBotFillEnabled_)updateFfaBotFill();
            if(bodieMatch && ffaBotCount_)updateBodieBotFill();
            bool roundFinishReady=false;
            if(std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")&&std::getenv("LITE_CPP_TEST_FFA_SHARED_CLOCK")){
                const auto now=std::chrono::steady_clock::now();
                const bool bodieSolo=bodieMatch&&std::getenv("LITE_CPP_BODIE_SOLO_START");
                const bool soloAllowed = bodieMatch ? bodieSolo : ffaBotFillEnabled_ || ffaBotCount_ != 0;
                const auto requiredPlayers = soloAllowed ? 1 : kFfaMinimumReadyPlayers;
                const bool enoughReadyPlayers=continuousFfa_&&readyFfaPlayers()>=requiredPlayers;
                const auto warmupDuration=std::chrono::seconds(NativeTrainingStartup::testFfaWarmupSeconds());
                if(continuousFfa_&&!enoughReadyPlayers&&testFfaClockStart_!=std::chrono::steady_clock::time_point{}&&
                   now-testFfaClockStart_<warmupDuration){
                    testFfaClockStart_={};
                    ogbg::log::info("ffa","preparation cancelled; waiting for ready players");
                }
                if(testFfaClockStart_==std::chrono::steady_clock::time_point{}){
                    if(continuousFfa_){
                        if(enoughReadyPlayers){
                            testFfaClockStart_=now;
                            const auto bots = bodieMatch
                                ? std::count(bodieActiveBots_.begin(), bodieActiveBots_.end(), true) : ffaBotCount_;
                            ogbg::log::info("ffa","30-second preparation started; ready humans="+
                                std::to_string(readyFfaPlayers())+" bots="+std::to_string(bots));
                        }else sendFfaWaitingClock(now);
                    }else if(std::getenv("LITE_CPP_TEST_FFA_WAIT_PAIR")){
                        bool ready=peers_.size()==static_cast<std::size_t>(maxPlayers_);
                        for(const auto& named:peers_){
                            float position[3]{};
                            if(!named.second.login||!named.second.login->testFfaWorldReady()||
                               !named.second.connection||!named.second.connection->testRemotePosition(position))ready=false;
                        }
                        if(ready)testFfaClockStart_=now;
                    }else{
                        for(const auto& named:peers_)if(named.second.login&&named.second.login->testFfaWorldReady()){
                            testFfaClockStart_=now;break;
                        }
                    }
                }
                if(testFfaClockStart_!=std::chrono::steady_clock::time_point{}){
                    const auto elapsedMs=std::chrono::duration_cast<std::chrono::milliseconds>(now-testFfaClockStart_).count();
                    const auto seconds=static_cast<int>(elapsedMs/1000);
                    const int warmup=static_cast<int>(NativeTrainingStartup::testFfaWarmupSeconds());
                    int highestKills=0;for(const auto& p:peers_)highestKills=(std::max)(highestKills,p.second.testKills);
                    const ffa::RoundRules rules{NativeTrainingStartup::testFfaWarmupSeconds(),NativeTrainingStartup::testFfaPlaySeconds()};
                    const auto elapsedSeconds=static_cast<unsigned>(seconds);
                    const auto& points=bodieScores_.points();
                    const int leadingScore=(std::max)(points[0],points[1]);
                    const bool roundEnded=std::getenv("LITE_CPP_TEST_FFA_ROUND_END")&&
                        (bodieMatch?bodieScores_.shouldFinish(elapsedSeconds,rules.playSeconds):
                                    rules.shouldFinish(elapsedSeconds,highestKills));
                    if(!testFfaRoundFinished_&&roundEnded){
                        testFfaRoundFinished_=true;
                        const bool killLimit=bodieMatch?leadingScore>=bodie::kRoundRules.killLimit:highestKills>=rules.killLimit;
                        // Combat stops at the deadline. Let the stock dashboard
                        // consume its final clock update before closing it.
                        testFfaFinishAt_=now+(killLimit?std::chrono::milliseconds(0):std::chrono::milliseconds(1100));
                        for(auto& [address, peer]:peers_){
                            peer.testFfaClockSecond=-1;
                            peer.bodieResultParticipant=bodieMatch && peer.ffaAdmitted() &&
                                peer.login->testFfaSpawnReady();
                        }
                        ogbg::log::info("ffa-probe",killLimit?"round finished: kill limit":"round finished: time limit");
                        if (bodieMatch) {
                            const auto winner=bodieScores_.leader();
                            ogbg::log::info("bodie", "round finished; blue="+std::to_string(points[0])+
                                " red="+std::to_string(points[1])+" winner="+
                                (winner?std::to_string(static_cast<unsigned>(*winner)):"draw"));
                        }
                    }
                    roundFinishReady=testFfaRoundFinished_&&now>=testFfaFinishAt_;
                    const auto displayDuration=bodieMatch ? kFfaResultDuration : kDmWinnerBadgeDuration+kDmScoreboardDuration;
                    const bool minimumResultTime = roundFinishReady && now-testFfaFinishAt_>=displayDuration;
                    const bool keepBodieResults = bodieMatch && minimumResultTime &&
                        std::any_of(peers_.begin(),peers_.end(),[&](const auto& named){
                            const auto& peer=named.second;
                            return peer.bodieResultParticipant && peer.ffaAdmitted() &&
                                !bodie::resultHoldComplete(now,testFfaFinishAt_,peer.connection->bodieResultDeliveredAt());
                        });
                    if(continuousFfa_&&minimumResultTime&&!keepBodieResults){
                        // The client caches an absolute deadline. Each new round
                        // receives a later origin and a freshly initialized HUD.
                        ffaClockOrigin_+=static_cast<float>((std::max)(1,seconds-warmup+2));
                        if(bodieMatch){
                            bodieSidesSwapped_=!bodieSidesSwapped_;
                            ogbg::log::info("bodie",bodieSidesSwapped_?
                                "next round: blue starts at the east base, red at the west base":
                                "next round: blue starts at the west base, red at the east base");
                        }
                        resetFfaRound(now);
                        sendFfaWaitingClock(now);
                        continue;
                    }
                    const int clockRevision=seconds<warmup?static_cast<int>(elapsedMs/100):warmup*10+seconds-warmup;
                    for(auto& named:peers_){
                        auto& peer=named.second;
                        if(!peer.login||!peer.login->testFfaWorldReady())continue;
                        if (bodieMatch && peer.publishedBodieScoreRevision!=points[0]+points[1] &&
                            peer.login->publishBodieScores(points))
                            peer.publishedBodieScoreRevision=points[0]+points[1];
                        if (bodieMatch && !peer.bodieAssistDamage.empty() && peer.connection &&
                            peer.connection->testFfaHealthSnapshot().value_or(0.f) >= 100.f)
                            peer.bodieAssistDamage.clear();
                        if(continuousFfa_&&!bodieMatch&&!testFfaRoundFinished_&&!peer.lateJoinAtTables&&
                           !peer.login->testFfaCombatStarted()){
                            if(seconds<warmup&&peer.ffaPreparationReady)peer.ffaJoinedSharedPreparation=true;
                            // A connection can finish loading after the shared warm-up.
                            if(seconds>=warmup&&!peer.ffaJoinedSharedPreparation)
                                peer.lateJoinAtTables=true;
                        }
                        if(peer.lateJoinAtTables&&peer.login->testFfaSpawnReady()&&!testFfaRoundFinished_){
                            if(peer.lateJoinReadyAt==std::chrono::steady_clock::time_point{}){
                                float position[3]{};
                                if(peer.connection&&peer.connection->testRemotePosition(position)){
                                    peer.lateJoinReadyAt=now+kFfaLateJoinPreparation;
                                    ogbg::log::info("ffa","late join preparing at tables; player="+std::to_string(peer.id));
                                }
                            }else if(now>=peer.lateJoinReadyAt){
                                peer.lateJoinAtTables=false;
                                peer.testFfaClockSecond=-1;
                                peer.testInvulnerableUntil=now+std::chrono::seconds(2);
                                ogbg::log::info("ffa","late join preparation completed; player="+std::to_string(peer.id));
                            }
                        }
                        if(roundFinishReady){
                            if(peer.testFfaFinishedSentAt==std::chrono::steady_clock::time_point{}&&
                               peer.login->testFfaSharedClock(static_cast<unsigned>(seconds),true,static_cast<unsigned>(clockRevision),false,ffaClockOrigin_))
                                peer.testFfaFinishedSentAt=now;
                            if (peer.bodieResultParticipant && !peer.testFfaResultSent &&
                                peer.publishedBodieScoreRevision == points[0]+points[1] &&
                                now-testFfaFinishAt_ < bodie::kResultDeliveryTimeout) {
                                const auto finishedDeliveredAt=peer.connection->bodieFinishedPhaseDeliveredAt();
                                if (finishedDeliveredAt!=bodie::RoundTime{} && now-finishedDeliveredAt>=bodie::kResultSettleTime)
                                    peer.testFfaResultSent=peer.login->showBodieResult();
                            }
                            continue;
                        }
                        if(peer.lateJoinAtTables&&!testFfaRoundFinished_&&peer.lateJoinReadyAt==std::chrono::steady_clock::time_point{})continue;
                        const int lateReadySeconds=peer.lateJoinAtTables&&!testFfaRoundFinished_?
                            static_cast<int>(std::chrono::ceil<std::chrono::seconds>(peer.lateJoinReadyAt-now).count()):0;
                        if((peer.testFfaClockSecond!=clockRevision||peer.testFfaLateReadySeconds!=lateReadySeconds)&&
                           peer.login->testFfaSharedClock(static_cast<unsigned>(seconds),false,static_cast<unsigned>(clockRevision),false,ffaClockOrigin_,!peer.lateJoinAtTables,static_cast<unsigned>(lateReadySeconds))){
                            peer.testFfaClockSecond=clockRevision;
                            peer.testFfaLateReadySeconds=lateReadySeconds;
                            if(!peer.lateJoinAtTables&&seconds<warmup&&warmup-seconds<=10)
                                peer.ffaCountdownSoundPending=true;
                        }
                        if(seconds>=warmup&&!peer.lateJoinAtTables&&peer.ffaCountdownSoundPending&&
                           peer.testFfaClockSecond==clockRevision&&peer.connection&&peer.connection->stopFfaCountdownSound()){
                            peer.ffaCountdownSoundPending=false;
                            ogbg::log::info("ffa","countdown sound stop sent; player="+std::to_string(peer.id)+" seconds=0");
                        }
                    }
                }
            }
            // Isolated shared map-item experiment. Rooftop blueprint rewards,
            // relevancy and all item categories still need acceptance checks.
            if(!testFfaRoundFinished_&&std::getenv("LITE_CPP_TEST_FFA_WORLD_LOOT")&&std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")){
                if(!testFfaLoot_){
                    for(const auto& named:peers_)if(named.second.login&&named.second.login->testFfaCombatStarted()){
                        testFfaLoot_=std::make_unique<ffa::RandomLootProbe>(std::random_device{}(),std::getenv("LITE_CPP_TEST_FFA_ROOF_REWARDS")!=nullptr);
                        testFfaLootStart_=testFfaClockStart_==std::chrono::steady_clock::time_point{}?
                            std::chrono::steady_clock::now():testFfaClockStart_+std::chrono::seconds(NativeTrainingStartup::testFfaWarmupSeconds());
                        break;
                    }
                }
                if(testFfaLoot_){
                    const double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-testFfaLootStart_).count();
                    testFfaLoot_->advance(elapsed);
                    if(std::getenv("LITE_CPP_TEST_FFA_ROOF_REWARDS")&&!std::getenv("LITE_CPP_TEST_FFA_NOTICE_FIXTURE")){
                        const auto notices=testFfaLoot_->notices(elapsed,ffaClockOrigin_);
                        for(auto& named:peers_){auto& p=named.second;
                            if(p.login&&(!p.itemNoticesSent||p.itemNotices!=notices)&&p.login->testFfaItemNotices(notices)){
                                p.itemNotices=notices;p.itemNoticesSent=true;
                            }
                        }
                    }

                    for(auto& named:peers_){
                        auto& peer=named.second;float location[3]{};
                        if(!peer.connection||!peer.connection->testRemotePosition(location))continue;
                        for(auto it=peer.testFfaItemVisible.begin();it!=peer.testFfaItemVisible.end();){
                            const auto event=testFfaLoot_->current(it->first);
                            const auto* drop=testFfaDrops_.get(it->first);
                            if((!event||event->generation!=it->second)&&(!drop||drop->generation!=it->second)){
                                if(!peer.connection->testRemoveFfaItem(it->first)){++it;continue;}
                                it=peer.testFfaItemVisible.erase(it);continue;
                            }
                            if(drop)peer.connection->testSyncFfaItem(it->first,drop->generation,drop->itemId,drop->quantity,drop->x,drop->y,drop->z,drop->durability,drop->magazine,drop->fireMode,drop->yaw);
                            else {const auto& p=ffa::kPeriverkaRandomSpawners[it->first];
                                peer.connection->testSyncFfaItem(it->first,event->generation,event->itemId,event->quantity,p.x,p.y,p.z);}
                            ++it;
                        }
                        int spawned=0;
                        for(std::size_t i=0;i<ffa::kPeriverkaRandomSpawners.size()&&spawned<1;++i){
                            if(peer.testFfaItemVisible.count(i))continue;
                            const auto event=testFfaLoot_->current(i);
                            if(!event)continue;
                            const auto& p=ffa::kPeriverkaRandomSpawners[i];
                            if(peer.connection->testSyncFfaItem(i,event->generation,event->itemId,event->quantity,p.x,p.y,p.z)){
                                peer.testFfaItemVisible[i]=event->generation;++spawned;
                            }
                        }
                        for(const auto& [id,drop]:testFfaDrops_.entries()){
                            if(peer.testFfaItemVisible.count(id))continue;
                            if(peer.connection->testSyncFfaItem(id,drop.generation,drop.itemId,drop.quantity,drop.x,drop.y,drop.z,drop.durability,drop.magazine,drop.fireMode,drop.yaw)){
                                peer.testFfaItemVisible[id]=drop.generation;break;
                            }
                        }
                    }
                }
            }
            if(std::getenv("LITE_CPP_TEST_FFA_DEATH_BOX"))
                tickFfaDeathBoxes(std::chrono::steady_clock::now());
            if(std::getenv("LITE_CPP_TEST_FFA_PLAYER_HEALTH"))for(auto& named:peers_){
                auto& peer=named.second;
                if(!peer.login||!peer.connection||!peer.login->testFfaWorldReady())continue;
                float position[3]{};if(!peer.connection->testRemotePosition(position))continue;
                const auto health=peer.connection->testFfaHealthSnapshot();
                if(health&&health!=peer.playerHealth&&peer.login->testUpdatePlayerHealth(*health))peer.playerHealth=health;
            }
            if(std::getenv("LITE_CPP_TEST_REMOTE_PAWNS")&&peers_.size()>=2){
                std::map<unsigned,net::UeNetConnection::FfaVaultNotice> vaults;
                if(std::getenv("LITE_CPP_TEST_REMOTE_VAULT"))for(auto& peer:peers_){
                    if(!peer.second.connection||peer.second.testRespawnPending)continue;
                    if(const auto event=peer.second.connection->takeFfaVaultNotice())vaults.emplace(peer.second.id,*event);
                }
                for(auto& observer:peers_){
                    if(!observer.second.login||!observer.second.connection)continue;
                    for(auto& other:peers_){
                        if(other.first==observer.first||!other.second.login||!other.second.connection||other.second.login->playerName().empty())continue;
                        float location[3]{};if(!other.second.connection->testRemotePosition(location))continue;
                        const auto id=other.second.id;
                        auto& seen=observer.second.observed[id];
                        if(!seen.spawned&&observer.second.login->testSpawnRemotePawn(other.second.login->playerName(),location,id,{},false,other.second.login->matchAppearance())){
                            seen.spawned=true;
                            seen.health.reset();
                            seen.weapons.clear();seen.weaponBagLevel=-1;
                            ogbg::log::info("ffa-probe","experimental remote pawn opened for another peer");
                        }
                        // Damage and healing outside the bullet RPC path must reach
                        // simulated peers too. Keep this independent of corpse motion.
                        if(seen.spawned&&std::getenv("LITE_CPP_TEST_FFA_REMOTE_HEALTH")){
                            const auto health=other.second.connection->testFfaHealthSnapshot();
                            // Fatal notifications first queue the final position and
                            // native damage event. Do not mark a proxy dead early.
                            if(health&&health!=seen.health&&(*health>0.f||other.second.testRespawnPending)&&observer.second.login->testUpdateRemoteHealth(*health,id))
                                seen.health=health;
                        }
                        const auto now=std::chrono::steady_clock::now();
                        const auto& player = other.second;
                        if (seen.spawned && player.bodieTeam && !player.testRespawnPending &&
                            !player.testRespawnWeaponsPending && now < player.testInvulnerableUntil &&
                            seen.bodieProtectionShownUntil != player.testInvulnerableUntil) {
                            const auto remaining = std::chrono::duration<float>(player.testInvulnerableUntil - now).count();
                            if (observer.second.login->publishBodieRespawnProtection(remaining, id))
                                seen.bodieProtectionShownUntil = player.testInvulnerableUntil;
                        }
                        if(seen.spawned&&!other.second.testRespawnPending)
                            observer.second.login->syncRemoteBoost(other.second.connection->trainingBoostUseSkill(),id);
                        if(const auto vault=vaults.find(id);seen.spawned&&vault!=vaults.end()&&observer.second.login->testRemoteVault(vault->second,id))
                            ogbg::log::info("movement","validated vault presentation queued for observer peer");
                        // Once death starts, leave the stock client's body simulation
                        // alone until the fresh pawn replaces it at respawn.
                        if(seen.spawned&&!other.second.testRespawnPending&&std::getenv("LITE_CPP_TEST_REMOTE_MOVEMENT")&&now>=seen.nextMotion){
                            const bool locomotion=std::getenv("LITE_CPP_TEST_REMOTE_LOCOMOTION")!=nullptr;
                            seen.nextMotion=now+std::chrono::milliseconds(locomotion?50:200);
                            const auto motion=other.second.connection->testRemoteMotion();
                            bool moved=locomotion&&motion&&observer.second.login->testUpdateRemoteMotion(*motion,id);
                            if(!moved){
                                const auto combat=other.second.connection->testRemoteCombat();
                                moved=observer.second.login->testUpdateRemotePawn(location,false,id,combat?std::optional<std::uint32_t>{combat->view}:std::nullopt);
                            }
                            if(!moved)ogbg::log::warn("ffa-probe","experimental remote movement could not be queued");
                            if(std::getenv("LITE_CPP_TEST_REMOTE_WEAPONS")){
                                const auto weapons=other.second.connection->testRemoteWeapons();
                                const auto equipment=other.second.connection->testFfaEquipmentSnapshot();
                                const auto bag=equipment.find(8);const int bagLevel=bag==equipment.end()?0:bag->second.first%1000;
                                if(weapons!=seen.weapons||bagLevel!=seen.weaponBagLevel){
                                    if(observer.second.login->testUpdateRemoteWeapons(weapons,bagLevel,id)){seen.weapons=weapons;seen.weaponBagLevel=bagLevel;}
                                    else ogbg::log::warn("ffa-probe","remote weapon synchronization failed");
                                }
                            }
                            if(std::getenv("LITE_CPP_TEST_REMOTE_EQUIPMENT")){
                                const auto equipment=other.second.connection->testFfaEquipmentSnapshot();
                                if(equipment!=seen.equipment){
                                    if(observer.second.login->testUpdateRemoteEquipment(equipment,seen.equipment,id)){
                                        seen.equipment=equipment;
                                        ogbg::log::info("ffa-probe","experimental remote equipment updated; slots="+std::to_string(equipment.size()));
                                    }
                                    else ogbg::log::warn("ffa-probe","experimental remote equipment update failed");
                                }
                            }
                        }
                        // Combat edges must not wait for the slower movement
                        // cadence: a short trigger press can finish between it.
                        if(seen.spawned&&!other.second.testRespawnPending&&std::getenv("LITE_CPP_TEST_REMOTE_COMBAT")){
                            const auto combat=other.second.connection->testRemoteCombat();
                            if(combat)observer.second.login->testUpdateRemoteCombat(*combat,id);
                        }
                    }
                }
            }
            // Resolve the current Periverka round phase before consuming
            // damage, projectiles and respawn events.
            const bool sharedWarmup=std::getenv("LITE_CPP_TEST_FFA_SHARED_CLOCK")&&std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")&&
                (testFfaClockStart_==std::chrono::steady_clock::time_point{}||std::chrono::steady_clock::now()-testFfaClockStart_<std::chrono::seconds(NativeTrainingStartup::testFfaWarmupSeconds()));
            for(auto& victim:peers_)if(victim.second.connection){
                const auto fatalEvent=victim.second.connection->takeFfaEnvironmentDeath();const float fatal=fatalEvent.damage;
                if(fatal>0.f&&!victim.second.testRespawnPending){
                    recordDeathBox(victim.second);
                    syncRemoteDeathPosition(victim.second);
                    recordFfaDeath(victim.second,nullptr);
                    if(fatalEvent.damageType&&victim.second.login)for(auto& observer:peers_)if(observer.second.login)
                        observer.second.login->testFfaEnvironmentNotice(victim.second.login->playerName(),fatalEvent.damageType,fatalEvent.blast?fatalEvent.blast->item:fatalEvent.damageType==17?602004:fatalEvent.damageType==18?602003:0);
                    for(auto& observer:peers_)if(observer.first!=victim.first&&observer.second.login&&observer.second.sees(victim.second.id))
                        {if(fatalEvent.blast)observer.second.login->testRemoteRadialDeath(fatal,*fatalEvent.blast,victim.second.id,victim.second.id);else observer.second.login->testRemoteFatalDamage(fatal,false,fatalEvent.damageType,victim.second.id);}
                    victim.second.testRespawnPending=true;
                    victim.second.testRespawnAt=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                    ogbg::log::info("ffa-probe","environment death recorded; respawn scheduled");
                }
                victim.second.connection->setFfaEnvironmentDamageAllowed(!sharedWarmup&&!testFfaRoundFinished_&&!victim.second.testRespawnPending&&!victim.second.lateJoinAtTables&&!victim.second.hasRespawnProtection(std::chrono::steady_clock::now()));
            }
            const auto botObservationTime = std::chrono::steady_clock::now();
            const bool fightingBots = !sharedWarmup && !testFfaRoundFinished_;
            if (ffaBotAdaptiveDifficulty_)
                for (auto& entry : peers_) observeFfaBotDifficulty(entry.second,botObservationTime,fightingBots);
            tickFfaBots(botObservationTime,fightingBots);
            // Register every fire for damage, including the thrower's own.
            // Projectile replication still goes only to the other observers.
            for(auto& source:peers_)if(source.second.connection){
                const auto events=source.second.connection->takeFfaProjectileEvents();
                for(const auto& event:events)if(event.stage==net::UeNetConnection::FfaProjectileEvent::Explode&&event.item==602003){
                    Peer::SharedFire fire;for(int i=0;i<3;++i)fire.position[i]=event.position[i];
                    fire.expires=std::chrono::steady_clock::now()+std::chrono::milliseconds(static_cast<int>(training::kMolotovFireDuration*1000.f));
                    source.second.sharedFires[event.sourceActor]=fire;
                    ogbg::log::info("ffa-fire","fire registered at="+std::to_string(fire.position[0])+","+std::to_string(fire.position[1])+","+std::to_string(fire.position[2]));
                }
                for (auto& observer : peers_) {
                    if (observer.first == source.first || !observer.second.connection) continue;
                    for (const auto& event : events) {
                        if (observer.second.sees(source.second.id) &&
                            !observer.second.connection->receiveFfaProjectileEvent(event, source.second.id)) {
                            ogbg::log::warn("ffa-projectile", "observer projectile event failed");
                        }
                        // The flash and cover checks apply at detonation even if
                        // the thrower's pawn or projectile is no longer replicated.
                        if (event.stage == net::UeNetConnection::FfaProjectileEvent::Explode && event.item == 602001 &&
                            !observer.second.connection->receiveFfaFlashExposure(event.position)) {
                            ogbg::log::warn("ffa-projectile", "observer flash exposure failed");
                        }
                    }
                }
            }
            // The throwing connection handles self-damage. The match applies
            // each blast once to all other players and live bots.
            const auto blastNow=std::chrono::steady_clock::now();
            for(auto& attacker:peers_)if(attacker.second.connection){
                const auto blasts=attacker.second.connection->takeFfaBlasts();
                if(sharedWarmup||testFfaRoundFinished_||!attacker.second.login)continue;
                for(const auto& blast:blasts){
                    applyFfaBotBlast(attacker.second,blast);
                    for(auto& victim:peers_){
                        if(victim.first==attacker.first||!victim.second.connection||!victim.second.login||
                           victim.second.testRespawnPending||victim.second.hasRespawnProtection(blastNow))continue;
                        float position[3]{},radius=0,halfHeight=0;
                        if(!victim.second.connection->testRemotePosition(position))continue;
                        victim.second.connection->ffaCapsule(radius,halfHeight);
                        const auto amount=attacker.second.connection->ffaBlastDamageAt(blast,position,radius,halfHeight);
                        if(amount&&*amount>0.f)applySharedAreaDamage(attacker.second,victim.second,blast.item,*amount,&blast);
                    }
                }
            }
            // One match-level burn timer per victim prevents overlapping fires
            // from independently stacking the same damage-over-time buff.
            const auto fireNow=std::chrono::steady_clock::now();
            const bool fireEnabled=!sharedWarmup&&!testFfaRoundFinished_&&std::getenv("LITE_CPP_TEST_MOLOTOV_DAMAGE");
            for(auto& victim:peers_)if(!fireEnabled||victim.second.testRespawnPending||victim.second.lateJoinAtTables||victim.second.hasRespawnProtection(fireNow)){
                victim.second.sharedBurn={};victim.second.sharedBurnOwner.clear();
            }
            for(auto& source:peers_)for(auto fire=source.second.sharedFires.begin();fire!=source.second.sharedFires.end();){
                if(fireNow>=fire->second.expires){fire=source.second.sharedFires.erase(fire);continue;}
                auto& state=fire->second;
                if(fireEnabled&&source.second.connection&&source.second.login)for(auto& victim:peers_){
                    if(!victim.second.connection||!victim.second.login||victim.second.testRespawnPending||victim.second.lateJoinAtTables||victim.second.hasRespawnProtection(fireNow)){state.overlapping.erase(victim.first);continue;}
                    float position[3]{},radius=0,halfHeight=0;bool inside=false;
                    if(victim.second.connection->testRemotePosition(position)){
                        const double dx=position[0]-state.position[0],dy=position[1]-state.position[1],dz=position[2]-state.position[2];
                        victim.second.connection->ffaCapsule(radius,halfHeight);
                        inside=dx*dx+dy*dy+dz*dz<=500.0*500.0&&source.second.connection->ffaEffectVisibleAt(state.position,position,radius,halfHeight);
                    }
                    if(inside&&state.overlapping.insert(victim.first).second){
                        victim.second.sharedBurn.apply(fireNow);victim.second.sharedBurnOwner=source.first;
                        if(applySharedAreaDamage(source.second,victim.second,602003,training::kMolotovBurnDamage))victim.second.connection->sendFfaBurnVisual();
                    }else if(!inside)state.overlapping.erase(victim.first);
                }
                ++fire;
            }
            for(auto& victim:peers_)if(fireEnabled&&!victim.second.testRespawnPending){
                auto source=peers_.find(victim.second.sharedBurnOwner);
                if(source==peers_.end()){victim.second.sharedBurn={};continue;}
                for(int due=victim.second.sharedBurn.takeDue(fireNow);due>0&&!victim.second.testRespawnPending;--due)
                    applySharedAreaDamage(source->second,victim.second,602003,training::kMolotovBurnDamage);
            }
            if(sharedWarmup||testFfaRoundFinished_)for(auto& p:peers_)if(p.second.connection)p.second.connection->takeFfaHitProbes();
            if(!sharedWarmup&&!testFfaRoundFinished_&&std::getenv("LITE_CPP_TEST_FFA_DAMAGE_PROBE")&&(peers_.size()>=2||ffaBotCount_>0)){
                if(std::getenv("LITE_CPP_TEST_FFA_UNARMED"))processFfaMelee();
                for(auto& attacker:peers_){
                    if(!attacker.second.connection)continue;
                    auto observations=attacker.second.connection->takeFfaHitProbes();
                    if(attacker.second.lateJoinAtTables)continue;
                    applyFfaBotHits(attacker.first,attacker.second,observations);
                    for(auto& victim:peers_){
                        if(victim.first==attacker.first||!victim.second.connection||victim.second.lateJoinAtTables||
                           !attacker.second.sees(victim.second.id))continue;
                        if(attacker.second.bodieTeam && attacker.second.bodieTeam==victim.second.bodieTeam)continue;
                        if(victim.second.hasRespawnProtection(std::chrono::steady_clock::now()))continue;
                        float a[3]{},v[3]{};
                        if(!attacker.second.connection->testRemotePosition(a)||!victim.second.connection->testRemotePosition(v))continue;
                        const float dx=a[0]-v[0],dy=a[1]-v[1],dz=a[2]-v[2];const float distance=std::sqrt(dx*dx+dy*dy+dz*dz);
                        if(!std::isfinite(distance))continue;
                        for(const auto& hit:observations){
                            if(hit.victimId!=victim.second.id)continue;
                            const auto key=std::make_tuple(attacker.first,victim.first,hit.weaponInstance,hit.attackId,hit.pelletId);
                            if(ffaProbeAppliedHits_.count(key))continue;
                            float health=0.f,damage=0.f;
                            bool armorBroken=false;
                            const bool pointContext=std::getenv("LITE_CPP_TEST_FFA_POINT_CONTEXT")!=nullptr;
                            if(pointContext&&!hit.impact){ogbg::log::warn("ffa-probe","reported hit has no complete visual impact context");continue;}
                            if(victim.second.connection->applyFfaDamageProbe(hit.weaponId,hit.bone,distance,health,&damage,pointContext?&*hit.impact:nullptr,hit.attackId,nullptr,attacker.second.id,&armorBroken)){
                                ffaProbeAppliedHits_.insert(key);
                                if (ffaBotAdaptiveDifficulty_)
                                    attacker.second.botDifficulty.observeHit(hit.weaponInstance,hit.attackId,hit.victimId);
                                if (victim.second.bodieTeam)
                                    recordBodieAssistDamage(attacker.second,*victim.second.bodieTeam,
                                        victim.second.bodieAssistDamage,damage);
                                const bool head=hit.bone=="Head"||hit.bone=="neck_01";
                                if(health>0.f&&armorBroken)sendFfaMedals(attacker.second,hitMedals(head,true,false));
                                if(health<=0.f)syncRemoteDeathPosition(victim.second);
                                if(pointContext)for(auto& observer:peers_)if(observer.second.login&&observer.second.sees(victim.second.id)){
                                    const auto source=observer.first==attacker.first?0:attacker.second.id;
                                    if(!observer.second.login->testRemotePointDamage(damage,hit.weaponId,hit.bone,hit.attackId,*hit.impact,health,victim.second.id,source))
                                        ogbg::log::warn("ffa-probe","observer point-damage context failed");
                                }
                                if(health<=0.f&&std::getenv("LITE_CPP_TEST_FFA_DEATH_MULTICAST")&&attacker.second.login){
                                    recordDeathBox(victim.second);
                                    if(!pointContext)for(auto& observer:peers_)if(observer.second.login&&observer.second.sees(victim.second.id))
                                        if(!observer.second.login->testRemoteFatalDamage(damage,head,0,victim.second.id))ogbg::log::warn("ffa-probe","remote fatal damage notification failed");
                                    if(victim.second.login&&(std::getenv("LITE_CPP_TEST_FFA_KILLFEED")||std::getenv("LITE_CPP_TEST_FFA_SHARED_SCORE"))){
                                        recordFfaDeath(victim.second,&attacker.second,hitMedals(head,armorBroken,true));
                                        if(std::getenv("LITE_CPP_TEST_FFA_KILLFEED"))for(auto& observer:peers_)if(observer.second.login){
                                            if(!observer.second.login->testFfaKillfeed(attacker.second.login->playerName(),victim.second.login->playerName(),hit.weaponId,head,attacker.second.testKills))ogbg::log::warn("ffa-probe","experimental killfeed notification failed");
                                        }
                                        ogbg::log::info("ffa-probe","experimental killfeed sent; kills="+std::to_string(attacker.second.testKills)+" deaths="+std::to_string(victim.second.testDeaths));
                                    }
                                    if(std::getenv("LITE_CPP_TEST_FFA_RESPAWN")){
                                        victim.second.testRespawnPending=true;
                                        victim.second.testRespawnAt=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                                    }
                                }
                                ogbg::log::info("ffa-probe","correlated hit applied; attackId="+std::to_string(hit.attackId)+" remainingHealth="+std::to_string(health)+"; collision and match lifecycle remain under test");
                            }
                        }
                    }
                }
            }
            if(!testFfaRoundFinished_&&std::getenv("LITE_CPP_TEST_FFA_RESPAWN")&&(continuousFfa_||peers_.size()>=2)){
                const auto respawnTime=std::chrono::steady_clock::now();
                for(auto& [address, peer]:peers_){
                    if(!peer.testRespawnPending||!peer.login||!peer.connection||respawnTime<peer.testRespawnAt)continue;
                    std::optional<std::size_t> arenaSpawn;
                    if(!peer.restartAtTables){
                        const auto index=reservePeriverkaSpawn(peer,peer.connection->periverkaPreviousSpawn_);
                        if(index==ffa::kNoPeriverkaSpawn)continue;
                        arenaSpawn=index;
                    }
                    peer.testRespawnPending=false;
                    peer.restartAtTables=false;
                    if (bodieMatch) peer.connection->setFfaEnvironmentDamageAllowed(false);
                    if(!peer.login->testFfaRespawn(arenaSpawn)){ogbg::log::warn("ffa-probe","experimental respawn failed");continue;}
                    peer.testRespawnWeaponsPending=true;
                    peer.nextRespawnPossessionRetry=respawnTime+std::chrono::seconds(1);
                    peer.restartFfaDashboardPending=!arenaSpawn;
                    peer.testInvulnerableUntil = bodieMatch ? std::chrono::steady_clock::time_point{} :
                        respawnTime + std::chrono::seconds(2);
                    for(auto& observer:peers_)if(observer.first!=address&&observer.second.sees(peer.id)&&observer.second.login){
                        if(observer.second.login->testCloseRemotePawn(peer.id))observer.second.observed.erase(peer.id);
                        else ogbg::log::warn("ffa-probe","experimental old remote pawn close failed");
                    }
                }
                for(auto& victim:peers_)if(victim.second.testRespawnWeaponsPending&&victim.second.connection){
                    float location[3]{};
                    if(victim.second.connection->testRemotePosition(location)){
                        bool ready=victim.second.connection->testRestoreFfaRespawnWeapons();
                        // Only a new round needs a fresh absolute deadline.
                        // An ordinary respawn keeps the existing dashboard.
                        if(ready&&victim.second.restartFfaDashboardPending){
                            ready=victim.second.login&&victim.second.login->restartFfaDashboard();
                            if(ready){
                                victim.second.restartFfaDashboardPending=false;
                                ogbg::log::info("ffa","round dashboard restarted; player="+std::to_string(victim.second.id));
                            }
                        }
                        const bool restored = ready && victim.second.connection->finishFfaRespawnUi();
                        // Fresh pawn movement confirms the player has control again.
                        victim.second.finishRespawnLoadout(std::chrono::steady_clock::now());
                        if (victim.second.bodieTeam && victim.second.login)
                            victim.second.login->publishBodieRespawnProtection(bodie::kRespawnProtection, 0);
                        if(restored)
                            ogbg::log::info("ffa-probe","experimental respawn weapon restoration sent after client movement");
                        else
                            ogbg::log::warn("ffa-probe","experimental respawn weapon restoration failed; manual investigation required");
                    }else if(victim.second.login && respawnTime>=victim.second.nextRespawnPossessionRetry &&
                             !victim.second.connection->nativePossessionReady()){
                        victim.second.nextRespawnPossessionRetry=respawnTime+std::chrono::seconds(1);
                        victim.second.login->retryFfaRespawnPossession();
                    }
                }
            }
            if(std::getenv("LITE_CPP_TEST_FFA_SHARED_SCORE")&&(continuousFfa_||peers_.size()>=2)){
                bool ready=continuousFfa_||peers_.size()==static_cast<std::size_t>(maxPlayers_);
                auto rows=ffaScoreRows(ready);
                if(!bodieMatch&&continuousFfa_&&(ffaBotFillEnabled_ ? testFfaRoundFinished_ : roundFinishReady)){
                    if(finalFfaScores_.empty()&&!rows.empty()){
                        const auto leader=std::min_element(rows.begin(),rows.end(),ffaScoreRanksBefore);
                        const auto tied=[&](const FfaScoreProbeRow& row){return row.kills==leader->kills&&row.deaths==leader->deaths;};
                        const auto leadingResult=std::count_if(rows.begin(),rows.end(),tied)>1
                            ?FfaScoreResult::Draw:FfaScoreResult::Winner;
                        for(auto& row:rows)row.result=tied(row)?leadingResult:FfaScoreResult::Defeat;
                        finalFfaScores_=rows;
                        ogbg::log::info("ffa","final round standings locked");
                    }
                    rows=finalFfaScores_;
                }
                if(ready)for(auto& p:peers_)if(p.second.testScoreRoster!=rows){
                    if(p.second.login&&p.second.login->testFfaScoreRoster(rows,p.second.id)){p.second.testScoreRoster=rows;ogbg::log::info("ffa-probe","experimental DM score roster sent");}
                }
                if(!bodieMatch&&continuousFfa_&&roundFinishReady){
                    const auto winner=std::find_if(rows.begin(),rows.end(),[](const auto& row){
                        return row.result==FfaScoreResult::Winner;
                    });
                    const bool showTable=std::chrono::steady_clock::now()-testFfaFinishAt_>=kDmWinnerBadgeDuration;
                    for(auto& [address,peer]:peers_){
                        if(!peer.login||peer.testScoreRoster!=rows||!peer.login->testFfaWorldReady())continue;
                        if(!showTable){
                            if(!peer.dmWinnerBadgeSent&&winner!=rows.end()&&peer.login->showFfaRoundWinner(*winner)){
                                peer.dmWinnerBadgeSent=true;
                                ogbg::log::info("ffa","winner badge sent to player="+std::to_string(peer.id));
                            }
                        }else if(!peer.testFfaResultSent){
                            const auto self=std::find_if(rows.begin(),rows.end(),[&](const auto& row){
                                return row.id==static_cast<int>(peer.id);
                            });
                            if(self==rows.end())continue;
                            const auto rank=1+static_cast<int>(std::count_if(rows.begin(),rows.end(),[&](const auto& row){
                                return ffaScoreRanksBefore(row,*self);
                            }));
                            if(peer.login->testFfaShowResult(rank,self->kills,self->deaths)){
                                peer.testFfaResultSent=true;
                                ogbg::log::info("ffa","native DM round scoreboard shown; player="+
                                    std::to_string(peer.id)+" rank="+std::to_string(rank));
                            }
                        }
                    }
                }
            }
            // One-shot sessions use the final dialog before leaving the match.
            if(roundFinishReady&&!continuousFfa_)for(auto& named:peers_){
                auto& peer=named.second;
                if(!peer.login||!peer.login->testFfaWorldReady()||
                   peer.testFfaFinishedSentAt==std::chrono::steady_clock::time_point{})continue;
                const auto finishedFor=std::chrono::steady_clock::now()-peer.testFfaFinishedSentAt;
                const bool repeat=peer.testFfaResultSent&&!peer.testFfaResultRepeated&&
                    std::getenv("LITE_CPP_TEST_FFA_REPEAT_RESULT")&&finishedFor>=std::chrono::seconds(5);
                if(!repeat&&(peer.testFfaResultSent||finishedFor<std::chrono::milliseconds(1200)))continue;
                int rank=1;
                for(const auto& other:peers_)if(other.first!=named.first&&
                    (other.second.testKills>peer.testKills||(other.second.testKills==peer.testKills&&
                    (other.second.testDeaths<peer.testDeaths||(other.second.testDeaths==peer.testDeaths&&other.second.id<named.second.id)))))++rank;
                if(peer.login->testFfaShowResult(rank,peer.testKills,peer.testDeaths)){
                    peer.testFfaResultSent=true;
                    peer.testFfaResultRepeated=repeat;
                    ogbg::log::info("ffa-probe",std::string(repeat?"stock FFA result repeated; rank=":"stock FFA result sent; rank=")+std::to_string(rank)+" kills="+std::to_string(peer.testKills)+" deaths="+std::to_string(peer.testDeaths));
                }
            }
            // Flush after this frame's state has been queued. Flushing before
            // remote motion added another full tick to every pending update.
            // Keep the tick-based ACK/keepalive cadence while a map is loading;
            // incoming datagrams must not trigger an ACK ping-pong instead.
            replicateBulletImpacts();
            for(auto& named:peers_)if(named.second.connection)named.second.connection->flush();
        }
    });

    // Same URL shape the lobby hands to JoinToDedicatedServer (main_lobby.js:931).
    const std::string travelUrl = mapPath_ + "?game=" + gameModeClass_ + "?Port=" +
                                  std::to_string(port_) + "?MaxPlayers=" + std::to_string(maxPlayers_);
    if(continuousFfa_)
        ogbg::log::info("ffa","round play time: "+std::to_string(NativeTrainingStartup::testFfaPlaySeconds())+" seconds");
    ogbg::log::info("match", "TRANSPORT STARTED  map=" + mapLabel_);
    ogbg::log::info("match", "               mode=" + modeLabel_ + " (MatchModeId " +
                                 std::to_string(mode.matchModeId) + ", max team " +
                                 std::to_string(mode.maxTeamPlayerNum) + ")");
    ogbg::log::info("match", "               listen=udp://" + bindAddress + ":" +
                                 std::to_string(port_) + "  maxPlayers=" + std::to_string(maxPlayers_));
    ogbg::log::info("match", "               handshake: stateless-connect server ready (" +
                                 std::to_string(net::StatelessConnect::kHandshakePacketBits) +
                                 " bit challenge, HMAC-SHA1 cookie)");
    ogbg::log::info("match", "               travel url: " + travelUrl);
    ogbg::log::info("match", "               source: " + std::string(map.source) + " / " +
                                 mode.source);
    return true;
}

void MatchHost::stop() {
    if (!running_.exchange(false)) {
        watchAimGeometry_.reset();++watchAimGeneration_;
        return;
    }
    cancelFfaBotNavigation_.store(true, std::memory_order_relaxed);
    if (tickThread_.joinable()) {
        tickThread_.join();
    }
    if (ffaBotNavigationBuild_.valid()) {
        ffaBotNavigationBuild_.wait();
        ffaBotNavigationBuild_={};
    }
    watchAimGeometry_.reset();++watchAimGeneration_;
    socket_.stop();
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto& entry:peers_)if(entry.second.connection)entry.second.connection->finishWeaponBehavior("worker_stop");
    if (battleRoyale_)
        ogbg::log::info("battle-royale", "Erangel worker stopped; humanPeak=" + std::to_string(battleRoyaleHumanPeak_));
    ogbg::log::info("match", "match stopped (" + std::to_string(datagramCount_) +
                                 " datagrams, " + std::to_string(byteCount_) + " bytes seen)");
    ogbg::log::endMatchLog();
}

std::string MatchHost::statusLine() const {
    if (!running_.load()) {
        return "no match running";
    }
    std::lock_guard<std::mutex> lock(mutex_);
    std::string text = "map=" + mapLabel_ + "\n"
                       "mode=" + modeLabel_ + "\n"
                       "listen=udp://0.0.0.0:" + std::to_string(port_) + "\n"
                       "peers=" + (peerAddress_.empty() ? std::string("-") : peerAddress_) + "\n"
                       "handshake: " + std::to_string(handshakePackets_) + " packets, " +
                       std::to_string(handshake_.peerCount()) + " peer(s) through\n"
                       "datagrams=" + std::to_string(datagramCount_) + " bytes=" +
                       std::to_string(byteCount_) + " captured-payload-shapes=" +
                       std::to_string(shapes_.size());
    for (const auto& named : peers_) {
        text += "\n" + named.first + ": ";
        if (named.second.connection) {
            text += named.second.connection->describe();
            if (named.second.login) {
                text += ", " + std::string(named.second.login->stageName());
                if (!named.second.login->playerName().empty()) {
                    text += ", name=" + named.second.login->playerName();
                }
            }
            if (named.second.connection->isClosed()) {
                text += " (closed)";
            }
        } else {
            text += "no connection";
        }
    }
    return text;
}

void MatchHost::logTraffic() {
    if (!running_.load()) {
        ogbg::log::info("match", "no match running");
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    loggedDatagrams_ = 0;
    ogbg::log::info("match", "datagram logging re-armed for the next " +
                                 std::to_string(kMaxLoggedDatagrams) + " packets");
}

bool MatchHost::sendRawToPeer(const std::vector<unsigned char>& bytes) {
    if (!running_.load()) {
        ogbg::log::warn("match", "no match running");
        return false;
    }
    sockaddr_in peer;
    std::string peerText;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!havePeer_) {
            ogbg::log::warn("match", "no client has contacted the game port yet");
            return false;
        }
        peer = peer_;
        peerText = peerAddress_;
    }
    return sendTo(peer, peerText, bytes);
}

bool MatchHost::sendRawTo(const std::string& address, const std::vector<unsigned char>& bytes) {
    if (!running_.load()) {
        ogbg::log::warn("match", "no match running");
        return false;
    }

    std::string host = address;
    std::string portText = std::to_string(port_);
    const std::size_t colon = address.rfind(':');
    if (colon != std::string::npos) {
        host = address.substr(0, colon);
        portText = address.substr(colon + 1);
    }

    sockaddr_in target{};
    target.sin_family = AF_INET;
    target.sin_addr.s_addr = INADDR_ANY;
    if (::inet_pton(AF_INET, host.c_str(), &target.sin_addr) != 1) {
        ogbg::log::warn("match", "not an IPv4 address: " + host);
        return false;
    }
    const long port = std::strtol(portText.c_str(), nullptr, 10);
    if (port < 1 || port > 65535) {
        ogbg::log::warn("match", "bad port in " + address);
        return false;
    }
    target.sin_port = htons(static_cast<unsigned short>(port));
    return sendTo(target, host + ":" + std::to_string(port), bytes);
}

bool MatchHost::sendTo(const sockaddr_in& target, const std::string& targetText,
                       const std::vector<unsigned char>& bytes) {
    if (!socket_.sendTo(bytes.data(), bytes.size(), target)) {
        ogbg::log::error("match", "sendto " + targetText + " failed: " +
                                      std::to_string(WSAGetLastError()));
        return false;
    }
    if(std::getenv("LITE_CPP_NET_TRACE"))ogbg::log::info("match", "sent " + std::to_string(bytes.size()) + " B to " + targetText +
                                 "\n                        " + hexDump(bytes));
    return true;
}

MatchHost::Peer* MatchHost::peerFor(const sockaddr_in& peer, const std::string& address) {
    const auto existing = peers_.find(address);
    if (existing != peers_.end()) {
        return &existing->second;
    }
    if (battleRoyale_ && battleRoyale_->phase() != BattleRoyaleRound::Phase::Waiting &&
        !battleRoyaleLateJoinWave_) return nullptr;

    // A connection may only exist for an address whose cookie was verified, because both packet
    // sequences - and therefore the peer's very first packet id - come out of that cookie.
    int serverSequence = 0;
    int clientSequence = 0;
    if (!handshake_.sequencesOf(address, serverSequence, clientSequence)) {
        return nullptr;
    }

    // A full match can accept one login candidate while an occupied seat is silent.
    // The seat is transferred only after the candidate proves the same identity.
    const auto capacity = static_cast<std::size_t>(maxPlayers_);
    if (erangelObserversEnabled_ && peers_.size() >= 2 * capacity) return nullptr;
    const bool rejoinOnly = !erangelObserversEnabled_ && peers_.size() >= capacity;
    if (rejoinOnly) {
        if (!continuousFfa_ || peers_.size() > capacity) return nullptr;
        const auto now = std::chrono::steady_clock::now();
        const auto silent = std::find_if(peers_.begin(), peers_.end(), [&](const auto& entry) {
            return !entry.second.rejoinIdentity.empty() &&
                   now - entry.second.lastPacket >= kFfaRejoinHandoff;
        });
        if (silent == peers_.end()) return nullptr;
    }

    Peer& entry = peers_[address];
    entry.id=nextPlayerId_++;
    entry.rejoinOnly = rejoinOnly;
    entry.lastPacket=std::chrono::steady_clock::now();
    entry.lateJoinAtTables=continuousFfa_&&!bodie::enabled()&&!testFfaRoundFinished_&&
        testFfaClockStart_!=std::chrono::steady_clock::time_point{}&&
        entry.lastPacket-testFfaClockStart_>=std::chrono::seconds(NativeTrainingStartup::testFfaWarmupSeconds());
    entry.connection = std::make_unique<net::UeNetConnection>(
        peer, address, [this](const unsigned char* data, std::size_t numBytes,
                              const sockaddr_in& target) {
            return socket_.sendDatagram(data, numBytes, target);
        });
    entry.connection->setPeriverkaSpawnReservation([this,&entry](std::size_t previous){
        return reservePeriverkaSpawn(entry,previous);
    });
    entry.connection->setFfaDeathBoxClaim([this, &peer=entry](std::uint64_t id,int slot,int amount,const auto& grant){
        const auto box=deathBoxes_.find(id);
        if(box==deathBoxes_.end())return false;
        if(box->second.loot.supplyDrop){
            const auto* player=battleRoyale_?battleRoyale_->player(peer.id):nullptr;
            if(!player||player->phase!=BattleRoyaleRound::PlayerPhase::Landed)return false;
        }
        return box->second.loot.take(slot,amount,grant);
    });
    if (battleRoyale_) entry.connection->setTestFfaItemClaim(
        [this, &entry](std::size_t id, std::uint64_t generation, int count, const std::function<bool()>& grant) {
            if (generation != 1 || id > UINT32_MAX) return false;
            bool reachedInventory = false;
            const auto instance = static_cast<std::uint32_t>(id);
            const bool collected = battleRoyale_->claimLoot(entry.id, instance, count, [&](const auto&) {
                    reachedInventory = true;
                    return grant();
                });
            if (collected && traceLocalLootAndVehicles_)
                ogbg::log::info("loot-stream", "claimed id=" + std::to_string(instance));
            if (!collected) {
                const auto found = battleRoyale_->loot().find(instance);
                const auto* player = battleRoyale_->player(entry.id);
                if (found != battleRoyale_->loot().end() && player && inventory::ammoDefinition(found->second.item)) {
                    const auto& p = player->position;
                    const auto& loot = found->second;
                    ogbg::log::info("ammo","Erangel ground pickup rejected; item="+std::to_string(loot.item)+
                        " horizontal="+std::to_string(std::hypot(p.x-loot.position.x,p.y-loot.position.y))+
                        " height="+std::to_string(p.z-loot.position.z)+" count="+std::to_string(count)+
                        " available="+std::to_string(loot.quantity)+" inventory="+std::to_string(reachedInventory));
                }
            }
            return collected;
        });
    else if(std::getenv("LITE_CPP_TEST_FFA_WORLD_LOOT"))entry.connection->setTestFfaItemClaim(
        [this,&entry](std::size_t spawner,std::uint64_t generation,int count,const std::function<bool()>& grant){
            if(spawner>=ffa::kPeriverkaRandomSpawners.size())return testFfaDrops_.claimIf(spawner,generation,count,grant);
            if(!testFfaLoot_)return false;
            const double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-testFfaLootStart_).count();
            const auto reward=testFfaLoot_->isRooftopReward(spawner)?testFfaLoot_->current(spawner):std::nullopt;
            if(!testFfaLoot_->claimIf(spawner,generation,elapsed,count,grant))return false;
            if(reward&&entry.login){
                for(auto& observer:peers_){
                    auto& peer=observer.second;
                    if(!peer.login||!peer.login->testFfaWorldReady()||!peer.connection)continue;
                    if(!peer.connection->sendFfaRewardPickupNotice(reward->itemId,entry.login->playerName()))
                        ogbg::log::warn("ffa-probe","rooftop pickup notice could not be queued");
                }
            }
            return true;
        });
    if (battleRoyale_) entry.connection->setBattleRoyaleDoorRequest(
        [this, &entry](const erangel::DoorKey& key, bool extra) {
            const auto* player = battleRoyale_->player(entry.id);
            const auto found = battleRoyaleDoors_.find(key);
            const auto now = std::chrono::steady_clock::now();
            if (!player || player->phase != BattleRoyaleRound::PlayerPhase::Landed ||
                found == battleRoyaleDoors_.end() || now < entry.battleRoyaleDoorReadyAt) return;
            auto& door = found->second;
            const auto& p = player->position;
            if (std::hypot(p.x - door.location.x, p.y - door.location.y, p.z - door.location.z) > 340.f)
                return;
            if (!door.toggle(extra, &p)) return;
            recordWatchDoor(key,door,"native_toggle",entry.id);
            entry.battleRoyaleDoorReadyAt = now + std::chrono::milliseconds(450);
            ogbg::log::info("battle-royale", "door state changed; open=" + std::to_string(door.open[extra]));
        });
    if (battleRoyale_) entry.connection->setBattleRoyaleDoorHit(
        [this, &entry](const erangel::DoorKey& key, bool extra, int item, const ffa::ReportedImpact& impact) {
            const auto* player = battleRoyale_->player(entry.id);
            const auto found = battleRoyaleDoors_.find(key);
            const auto* weapon = ffa::weaponDamageData(item);
            if (!player || player->phase != BattleRoyaleRound::PlayerPhase::Landed ||
                found == battleRoyaleDoors_.end() || !weapon) return;
            auto& door = found->second;
            const BattleRoyaleRound::Position point{impact.point[0], impact.point[1], impact.point[2]};
            if (std::hypot(point.x-door.location.x, point.y-door.location.y) > 240.f ||
                point.z < door.location.z-100.f || point.z > door.location.z+280.f) return;
            auto eye = player->position;
            eye.z += 58.f;
            const auto distance = std::hypot(point.x-eye.x, point.y-eye.y, point.z-eye.z);
            if (distance > 60000.f) return;
            const auto fraction = 1.f - (std::min)(1.f, 18.f / (std::max)(distance, 1.f));
            const BattleRoyaleRound::Position nearImpact{eye.x+(point.x-eye.x)*fraction,
                eye.y+(point.y-eye.y)*fraction, eye.z+(point.z-eye.z)*fraction};
            if (!battleRoyaleBots_.visible(battleRoyaleMap_, eye, nearImpact)) return;
            if (door.damage(extra, weapon->base)){
                recordWatchDoor(key,door,"broken_by_shot",entry.id);
                ogbg::log::info("battle-royale", "door broken by shot; " + key.second);
            }
        });
    if (battleRoyale_)
        entry.connection->setBattleRoyaleVehicleMotionConstraint(
        [this](const erangel::VehicleState& vehicle,const erangel::MapSpot& proposed,auto velocity) {
            std::vector<unsigned> riders;
            for(const auto& entry:battleRoyaleVehicles_)
                for(const auto id:entry.second.riders) if(id) riders.push_back(id);
            std::vector<erangel::VehiclePawnBody> pawns;
            for(const auto& [id,player]:battleRoyale_->players()) {
                if(player.phase!=BattleRoyaleRound::PlayerPhase::Landed || player.health<=0.f ||
                    std::find(riders.begin(),riders.end(),id)!=riders.end()) continue;
                float radius=40.f,halfHeight=88.f;
                if(const auto* bot=battleRoyaleBots_.bot(id)) {if(bot->swimming) continue;}
                else {
                    const auto peer=std::find_if(peers_.begin(),peers_.end(),
                        [id](const auto& p){return p.second.id==id;});
                    if(peer==peers_.end() || peer->second.erangelObserver) continue;
                    peer->second.connection->ffaCapsule(radius,halfHeight);
                    const auto motion=peer->second.connection->testRemoteMotion();
                    if(motion && motion->mode==erangel::kSwimmingMovement) continue;
                }
                pawns.push_back({player.position,radius,halfHeight,id});
            }
            const std::map<int,erangel::VehicleState> noOtherVehicles;
            return erangel::constrainVehicleMotion(vehicle,proposed,velocity,noOtherVehicles,pawns,
                [](auto,const auto&,const auto&)->std::optional<erangel::MapSpot> { return {}; });
        });
    if (battleRoyale_) entry.connection->setBattleRoyaleVehicleCoastCheck(
        [this](const erangel::VehicleState& vehicle,const training::VehicleCoast& coast) {
            if (!battleRoyaleMap_.hasFineTerrain() || battleRoyaleMap_.botBuildings.empty()) return false;
            return erangel::vehicleCoastPathSupported(vehicle.type,coast,
                [this](float x,float y){return battleRoyaleMap_.height(x,y);},
                [this,&vehicle](auto from,auto to) {
                    if (!battleRoyaleThrowableTerrain_.clearsBuildings(from,to) ||
                        !battleRoyaleThrowableTerrain_.clearsObstacles(from,to,110.f)) return false;
                    const float dx=to.x-from.x,dy=to.y-from.y;
                    const float segment=dx*dx+dy*dy;
                    for (const auto& candidate : battleRoyaleVehicles_) {
                        const auto& other=candidate.second;
                        const auto p=other.spot.location;
                        if (&other==&vehicle || std::abs(p.z-from.z)>200.f) continue;
                        const float progress=std::clamp(((p.x-from.x)*dx+(p.y-from.y)*dy)/segment,0.f,1.f);
                        if (std::hypot(p.x-from.x-progress*dx,p.y-from.y-progress*dy)<270.f) return false;
                    }
                    return true;
                });
        });
    if (battleRoyale_) entry.connection->setBattleRoyaleVehicleHitCheck(
        [this](int channel, const net::UeNetConnection::VehicleHitSource& source,
               const ffa::ReportedImpact& impact, auto received, auto rewind) {
            return battleRoyaleVehicleHits_.validate(channel, source, {650.f},
                {impact.origin[0],impact.origin[1],impact.origin[2]},
                {impact.point[0],impact.point[1],impact.point[2]}, received, rewind,
                std::chrono::steady_clock::now(), [this](auto from, auto to) {
                    return battleRoyaleThrowableTerrain_.weaponVisible(battleRoyaleMap_,from,to);
                });
        });
    // The original Erangel ocean actor is indexed from the unmodified map. Unknown
    // map water bodies stay disabled until their native actor/component paths
    // and exact executable have been validated with the original client.
    if (battleRoyale_ &&
            battleRoyaleMap_.hasFineTerrain() && battleRoyaleThrowableTerrain_.throwableCollisionPlacements()) {
        entry.connection->setWaterImpactProbe([this](std::uint32_t attack,const float (&position)[3],std::uint32_t view) {
            return impact::waterSurface(attack,position,view,erangel::kClientWaterlineZ,
                "/Game/Maps/PUBG_Forest/PUBG_Forest","PUBG_Forest","WaterPlane",
                [this](float x,float y) { return battleRoyaleMap_.nativeHeight(x,y); },
                [this](const float (&a)[3],const float (&b)[3]) {
                    const training::collision::Vec3 start{a[0],a[1],a[2]},end{b[0],b[1],b[2]};
                    return !battleRoyaleThrowableTerrain_.clearsSightObstacles(start,end) ||
                        battleRoyaleThrowableTerrain_.sweepStructures(start,end,0.f).hit;
                });
        });
    }
    if (battleRoyale_) entry.connection->setBattleRoyaleThrowableSweep(
        [this](auto from, auto to, float radius) {
            return battleRoyaleThrowableTerrain_.sweepThrowable(battleRoyaleMap_,from,to,radius);
        });
    if (battleRoyale_ && battleRoyaleThrowableTerrain_.throwableCollisionPlacements()) {
        entry.connection->setSchoolRoofProbes(
            [this](auto previous, auto current) {
                return battleRoyaleThrowableTerrain_.crossedSchoolRoof(previous, current);
            },
            [this](auto previous, auto current) {
                return battleRoyaleThrowableTerrain_.schoolRoofSupport(previous, current);
            });
    }
    if (battleRoyale_) entry.connection->setTerrainRecovery([this](auto position, float halfHeight, float radius) {
        const auto terrain = battleRoyaleMap_.hasNativeTerrain() ? battleRoyaleMap_.nativeHeight(position.x, position.y)
                                                               : battleRoyaleMap_.height(position.x, position.y);
        // Jumping or standing on a crate inside a real bunker must not become
        // a terrain teleport. Do not exempt open terrain or an XY footprint.
        if(terrain && std::isfinite(*terrain) && position.z-halfHeight<*terrain-60.f &&
            battleRoyaleThrowableTerrain_.enclosedWalkableFloor(position,halfHeight,radius))
            return std::optional<movement::TerrainRecovery>{};
        return movement::recoverBelowTerrain(position, halfHeight, terrain, erangel::kClientWaterlineZ,
            [&](float bottom, float top) {
                return battleRoyaleThrowableTerrain_.walkableSurface(position.x, position.y, bottom, top);
            });
    });
    if (battleRoyale_) entry.connection->setBattleRoyaleGroundHeight(
        [this](float x, float y, float referenceZ) -> std::optional<float> {
            auto floor = battleRoyaleMap_.botGroundHeight(x, y);
            if (const auto surface = battleRoyaleThrowableTerrain_.walkableSurface(
                    x, y, referenceZ - 180.f, referenceZ + 95.f)) {
                if (!floor || *surface > *floor) floor = surface;
            }
            if (const auto runway = erangel::preparationRunwayHeight(x, y)) {
                if (*runway <= referenceZ + 95.f && (!floor || *runway > *floor)) floor = runway;
            }
            return floor;
        });
    if (battleRoyale_) entry.connection->setBattleRoyaleVisibilityCheck(
        [this](training::collision::Vec3 from, training::collision::Vec3 to) {
            if (!battleRoyaleThrowableTerrain_.clearsSightObstacles(from, to)) return false;
            if (battleRoyaleThrowableTerrain_.sweepThrowable(battleRoyaleMap_, from, to, 0.f).hit) return false;
            const float distance = std::hypot(from.x - to.x, from.y - to.y);
            const int samples = (std::max)(2, static_cast<int>(std::ceil(distance / 400.f)));
            for (int i = 1; i < samples; ++i) {
                const float fraction = static_cast<float>(i) / samples;
                const auto surface = battleRoyaleMap_.botGroundHeight(
                    from.x + (to.x - from.x) * fraction,
                    from.y + (to.y - from.y) * fraction);
                const float lineZ = from.z + (to.z - from.z) * fraction;
                if (surface && *surface > lineZ + 12.f) return false;
            }
            return true;
        });
    if (battleRoyale_) entry.connection->setTestFfaDropRegister(
        [this, &entry](int item, int quantity, float x, float y, float z, float durability, int magazine,
                       int fireMode, std::uint16_t yaw) -> std::optional<std::size_t> {
            const auto id = nextBattleRoyaleDrop_;
            const BattleRoyaleRound::Position position{x, y, z};
            if (!erangel::withinWorld(position) ||
                !battleRoyale_->dropLoot(entry.id, {id, item, quantity, position, durability, magazine, fireMode, yaw}))
                return {};
            ++nextBattleRoyaleDrop_;
            entry.testFfaItemVisible[id] = 1;
            return id;
        });
    else if(std::getenv("LITE_CPP_TEST_FFA_WORLD_LOOT")&&std::getenv("LITE_CPP_TEST_FFA_SHARED_DROPS"))entry.connection->setTestFfaDropRegister(
        [this,&entry](int id,int quantity,float x,float y,float z,float durability,int magazine,int fireMode,std::uint16_t yaw)->std::optional<std::size_t>{
            auto drop=testFfaDrops_.add(id,quantity,x,y,z,durability,magazine,fireMode,yaw);
            if(!drop)return {};
            entry.testFfaItemVisible[drop->id]=drop->generation;
            ogbg::log::info("ffa-loot-probe","shared player drop registered; id="+std::to_string(drop->id)+" item="+std::to_string(id)+" count="+std::to_string(quantity));
            return drop->id;
        });
    entry.login = std::make_unique<LoginFlow>(*entry.connection,mapPath_,gameModeClass_,entry.lateJoinAtTables,port_);
    entry.login->setMatchId(matchId_);
    if(battleRoyale_||std::getenv("LITE_CPP_TEST_PERIVERKA_FFA"))entry.login->setFfaPlayerId(entry.id);
    if (battleRoyale_ && !battleRoyaleEntryKey_.empty()) entry.login->setErangelEntryCheck([this,&entry](
            const std::string& ticket, const std::string& observerTicket){
        if (!observerTicket.empty()) {
            if (!ticket.empty()) return std::string("Select either player or observer access.");
            return acceptErangelObserver(entry, observerTicket);
        }
        return acceptErangelEntry(entry,ticket);
    });
    if (continuousFfa_) {
        entry.login->setFfaJoinPhase([this,&entry]{
            entry.lateJoinAtTables=!bodie::enabled()&&!testFfaRoundFinished_&&
                testFfaClockStart_!=std::chrono::steady_clock::time_point{}&&
                std::chrono::steady_clock::now()-testFfaClockStart_>=
                    std::chrono::seconds(NativeTrainingStartup::testFfaWarmupSeconds());
            return entry.lateJoinAtTables;
        });
        entry.login->setLoginCheck([this, &entry](const std::string& identity) {
            if(!acceptFfaIdentity(entry, identity))return false;
            entry.login->setFfaPlayerId(entry.id);
            return true;
        });
    }
    LoginFlow* login = entry.login.get();
    entry.connection->setControlListener(
        [login](net::UeNetConnection& connection, net::UeNetConnection::MessageType type,
                net::BitReader& payload) { login->onControlMessage(connection, type, payload); });
    entry.connection->initSequences(clientSequence, serverSequence);
    return &entry;
}

void MatchHost::onPacket(const std::vector<unsigned char>& payload, const sockaddr_in& peer) {
    std::lock_guard<std::mutex> lock(mutex_);
    ++datagramCount_;
    byteCount_ += payload.size();

    const std::string peerText = peerToString(peer);
    peer_ = peer;
    havePeer_ = true;
    peerAddress_ = peerText;
    if (loggedPeerAddresses_.insert(peerText).second) {
        ogbg::log::info("match", "client datagrams from " + peerText);
    }

    const net::StatelessConnect::Result handshake = handshake_.incoming(payload, peer);
    using Kind = net::StatelessConnect::Result::Kind;

    if (handshake.kind == Kind::GameTraffic && !handshake_.passed(handshake.address)) {
        // Authoritative rule: nothing is accepted from an address that has not echoed a valid
        // cookie, no matter what the payload claims to be.
        ogbg::log::warn("match", "game traffic from " + handshake.address +
                                     " before the handshake passed - dropped");
        return;
    }

    if (handshake.kind != Kind::GameTraffic) {
        ++handshakePackets_;
        if (handshake.kind == Kind::Passed) {
            ogbg::log::info("match", "HANDSHAKE PASSED for " + handshake.address +
                                         " (our first packet id " +
                                         std::to_string(handshake.serverSequence &
                                                        (net::UeNetConnection::kMaxPacketId - 1)) +
                                         ", theirs " +
                                         std::to_string(handshake.clientSequence &
                                                        (net::UeNetConnection::kMaxPacketId - 1)) +
                                         ") - answering its control channel now");
            if(!peerFor(peer, handshake.address)&&continuousFfa_)handshake_.forget(handshake.address);
        }
    } else if (Peer* entry = peerFor(peer, handshake.address)) {
        entry->lastPacket=std::chrono::steady_clock::now();
        entry->connection->onDatagram(payload);
    }

    // Packet capture is diagnostic work, never part of normal game processing.
    // Sequence/timestamp bytes make almost every packet unique. Keeping all of
    // them used unbounded memory even when the logger discarded their output.
    if(!std::getenv("LITE_CPP_NET_TRACE")&&loggedDatagrams_>=kMaxLoggedDatagrams)return;
    if(loggedDatagrams_<kMaxLoggedDatagrams)++loggedDatagrams_;
    const std::string key(reinterpret_cast<const char*>(payload.data()), payload.size());
    const auto seen = shapes_.find(key);
    constexpr std::size_t maxCapturedShapes=256;
    if (seen == shapes_.end()&&shapes_.size()<maxCapturedShapes) {
        shapes_.emplace(key, 1);
    } else if(seen!=shapes_.end()) {
        ++seen->second;
    }
    ogbg::log::info("traffic", "#" + std::to_string(datagramCount_) + " " +
                                 std::to_string(payload.size()) + " B from " + peerText +
                                 "\n                        " + hexDump(payload));
}


void MatchHost::recordWatchBotCombat(unsigned id,const std::string& name){
    if(!watch::writer().enabled())return;
    if(watchRecordedMatch_!=matchId_){watchRecordedMatch_=matchId_;watchNextPlayer_.clear();watchKnownBots_.clear();watchNextWorld_={};}
    if(watchKnownBots_.insert(id).second)
        watch::emit("player",watch::Fields().integer("id",id).str("name",name).boolean("bot",true).str("collection","combat_events_only"));
}


void MatchHost::recordWatchDoor(const erangel::DoorKey& key,const erangel::Door& door,const char* reason,unsigned source) noexcept{
    try{
        if(!battleRoyale_||!watch::writer().enabled())return;
        auto fields=watch::Fields().str("tile",key.first).str("actor",key.second).integer("source",source)
            .str("reason",reason).integer("revision",door.revision)
            .raw("position","["+watch::number(door.location.x)+","+watch::number(door.location.y)+","+watch::number(door.location.z)+"]")
            .raw("open","["+std::to_string(door.open[0])+","+std::to_string(door.open[1])+"]")
            .raw("health","["+watch::number(door.health[0])+","+watch::number(door.health[1])+"]")
            .boolean("dynamic_collision_mesh_available",false);
        if(door.forward)fields.vec("forward",door.forward->data());else fields.raw("forward","null");
        watch::emit("door_state",fields);
    }catch(...){}
}
void MatchHost::recordWatchAimTargets(std::chrono::steady_clock::time_point now){
    using PlayerPhase=BattleRoyaleRound::PlayerPhase;
    if(!battleRoyale_||!watch::writer().enabled())return;
    if(watchAimMatch_!=matchId_){watchAimMatch_=matchId_;watchNextAimTargets_.clear();watchAimAcceptedHistory_.clear();watchAimCursor_=0;}
    const auto ms=watch::writer().relativeMs(now);
    struct Human {
        Peer* peer;erangel::HumanHitValidation::Pose pose;
        std::int64_t moveReceived=-1,acceptedVelocityDt=0;
        float clientMoveTime=0.f;bool hasMove=false,resolved=false,acceptedVelocityKnown=false;
        std::array<float,3> acceptedVelocity{};
    };
    std::vector<Human> humans;std::vector<watch::AimTargetPose> poses;
    for(auto& named:peers_){auto& peer=named.second;
        if(!peer.login||!peer.connection||peer.erangelObserver||peer.login->stage()!=LoginFlow::Stage::Joined||erangel::BotPopulation::isBotId(peer.id))continue;
        const auto* player=battleRoyale_->player(peer.id);
        if(!player||player->phase!=PlayerPhase::Landed||player->health<=0.f||!peer.connection->observerPlayerConnected())continue;
        auto pose=battleRoyaleHitPose(peer,player->position);auto anchor=pose.position;
        anchor.z+=(std::max)(0.f,pose.halfHeight-30.f);
        if(pose.peek&&!pose.prone&&!pose.riding){anchor.x-=std::sin(pose.yaw)*float(pose.peek)*35.f;anchor.y+=std::cos(pose.yaw)*float(pose.peek)*35.f;}
        watch::AimTargetPose target;target.id=peer.id;target.position={pose.position.x,pose.position.y,pose.position.z};
        target.anchor={anchor.x,anchor.y,anchor.z};
        Human human{&peer,pose};
        {
            auto& connection=*peer.connection;std::lock_guard<std::recursive_mutex> lock(connection.mutex_);
            std::copy_n(connection.remoteMotion_.velocity,3,target.reportedVelocity.begin());
            human.hasMove=connection.trainingHasClientMove_;human.clientMoveTime=connection.trainingClientTime_;
            human.resolved=connection.remoteMotion_.valid;
            if(connection.remoteMotionReceived_!=std::chrono::steady_clock::time_point{})human.moveReceived=watch::writer().relativeMs(connection.remoteMotionReceived_);
        }
        const auto previous=watchAimAcceptedHistory_.find(peer.id);
        if(previous!=watchAimAcceptedHistory_.end()){
            const auto dt=std::chrono::duration_cast<std::chrono::milliseconds>(now-previous->second.first).count();
            if(dt>0&&dt<=250){human.acceptedVelocityKnown=true;human.acceptedVelocityDt=dt;
                for(unsigned axis=0;axis<3;++axis)human.acceptedVelocity[axis]=(target.position[axis]-previous->second.second[axis])*1000.f/static_cast<float>(dt);
            }
        }
        watchAimAcceptedHistory_[peer.id]={now,target.position};
        humans.push_back(human);poses.push_back(target);
    }
    for(auto it=watchAimAcceptedHistory_.begin();it!=watchAimAcceptedHistory_.end();){
        const bool present=std::any_of(poses.begin(),poses.end(),[&](const auto& p){return p.id==it->first;});
        if(!present)it=watchAimAcceptedHistory_.erase(it);else ++it;
    }
    if(humans.empty())return;
    const bool geometry=battleRoyaleThrowableTerrain_.throwableCollisionPlacements()!=0;
    if(!watchAimGeometry_){
        const auto generation=watchAimGeneration_.load();
        watchAimGeometry_=std::make_unique<watch::AimGeometryWorker>(
            [this](const auto& from,const auto& to){return battleRoyaleThrowableTerrain_.visible(battleRoyaleMap_,
                {from[0],from[1],from[2]},{to[0],to[1],to[2]});},
            [this,generation](const std::string& match,const watch::Fields& value){
                if(generation!=watchAimGeneration_.load()||!watch::writer().enabled()||watch::writer().match()!=match)return;
                auto fields=value;fields.integer("geometry_generation",generation)
                    .signedInteger("emitted_server_ms",watch::writer().relativeMs());
                watch::emit("aim_targets",fields);
            },watchAimConfig_);
    }
    const auto cursor=watchAimCursor_%humans.size();watchAimCursor_=(cursor+1)%humans.size();
    for(std::size_t order=0;order<humans.size();++order){
        const auto index=(cursor+order)%humans.size();auto& human=humans[index];auto& peer=*human.peer;
        if(now<watchNextAimTargets_[peer.id])continue;
        watchNextAimTargets_[peer.id]=now+std::chrono::milliseconds(watchAimConfig_.intervalMs);
        auto& connection=*peer.connection;std::lock_guard<std::recursive_mutex> lock(connection.mutex_);
        const auto& source=poses[index];
        auto fields=connection.weaponBehaviorState(now);fields.integer("id",peer.id).integer("metadata_seq",connection.watchWeaponMetadataSequence_)
            .signedInteger("sample_server_ms",ms).integer("interval_ms",watchAimConfig_.intervalMs)
            .num("max_range_cm",watchAimConfig_.rangeCm).num("cone_deg",watchAimConfig_.coneDegrees)
            .raw("source_position",watch::vector(source.position.data())).raw("source_eye",watch::vector(source.anchor.data()))
            .str("anchor","accepted_capsule_eye_estimate_with_lean")
            .str("geometry_scope","server_static_collision_mesh_and_terrain")
            .boolean("dynamic_door_geometry",false).boolean("full_native_visibility",false)
            .num("source_capsule_radius",human.pose.radius).num("source_capsule_half_height",human.pose.halfHeight)
            .boolean("source_prone",human.pose.prone).boolean("source_riding",human.pose.riding)
            .str("last_visible_basis","last sampled clear ray to this capsule anchor, not client perception");
        const auto selected=connection.trainingHasClientView_?watch::selectAimTargets(peer.id,source.anchor,connection.trainingClientView_,poses,watchAimConfig_):watch::AimSelection{};
        watch::AimGeometryWorker::Job job;job.match=matchId_;job.source=peer.id;job.sampleMs=ms;job.captured=now;
        job.eye=source.anchor;job.fields=std::move(fields);
        for(const auto& candidate:selected.targets){
            const auto& target=poses[candidate.index];const auto& targetHuman=humans[candidate.index];
            auto row=watch::Fields().integer("id",target.id).raw("position",watch::vector(target.position.data()))
                .raw("anchor",watch::vector(target.anchor.data())).raw("reported_velocity",watch::vector(target.reportedVelocity.data()))
                .num("angle_deg",candidate.angleDegrees).num("distance_cm",candidate.distanceCm)
                .num("capsule_radius",targetHuman.pose.radius).num("capsule_half_height",targetHuman.pose.halfHeight)
                .num("lean",targetHuman.pose.peek).boolean("prone",targetHuman.pose.prone).boolean("riding",targetHuman.pose.riding);
            row.raw("client_move_time",targetHuman.hasMove?watch::number(targetHuman.clientMoveTime):"null")
                .boolean("move_resolved",targetHuman.resolved);
            if(targetHuman.moveReceived>=0)row.signedInteger("movement_received_ms",targetHuman.moveReceived)
                .signedInteger("movement_age_ms",ms-targetHuman.moveReceived);
            else row.raw("movement_received_ms","null").raw("movement_age_ms","null");
            if(targetHuman.acceptedVelocityKnown)row.vec("accepted_velocity_cm_s",targetHuman.acceptedVelocity.data())
                .signedInteger("accepted_velocity_dt_ms",targetHuman.acceptedVelocityDt);
            else row.raw("accepted_velocity_cm_s","null").raw("accepted_velocity_dt_ms","null");
            job.targets.push_back({target.id,target.anchor,std::move(row)});
        }
        job.coverage=!connection.trainingHasClientView_?"no_control_view":!geometry?"geometry_unavailable":selected.targets.empty()?"no_candidates":"complete";
        job.fields.integer("candidate_count",selected.candidateCount).integer("selected_count",selected.targets.size())
            .integer("geometry_placements",battleRoyaleThrowableTerrain_.throwableCollisionPlacements());
        watchAimGeometry_->submit(std::move(job));
    }
}

void MatchHost::recordPlayerWatch(){
    using namespace std::chrono;
    if(!watch::writer().enabled())return;
    const auto now=steady_clock::now();
    if(battleRoyale_){
        for(auto& named:peers_){auto& peer=named.second;
            if(!peer.login||!peer.connection||peer.erangelObserver||peer.login->stage()!=LoginFlow::Stage::Joined||erangel::BotPopulation::isBotId(peer.id))continue;
            peer.connection->bindPlayerWatch(peer.id,peer.login->playerName(),peer.login->playerWatchAccount(),false,true);
            if(const auto* player=battleRoyale_->player(peer.id)){
                const float accepted[3]={player->position.x,player->position.y,player->position.z};
                peer.connection->recordWeaponBehavior(accepted,static_cast<int>(player->phase));
            }
        }
        recordWatchAimTargets(now);
    }
    if(now<watchNextFrame_)return;watchNextFrame_=now+milliseconds(100);
    if(watchRecordedMatch_!=matchId_){watchRecordedMatch_=matchId_;watchNextPlayer_.clear();watchKnownBots_.clear();watchNextWorld_={};}
    std::string rows;rows.reserve(peers_.size()*240);
    for(auto& named:peers_){auto& peer=named.second;
        if(!peer.login||!peer.connection||peer.login->stage()!=LoginFlow::Stage::Joined)continue;
        const auto id=peer.id;
        peer.connection->bindPlayerWatch(id,peer.login->playerName(),peer.login->playerWatchAccount(),peer.erangelObserver,battleRoyale_.has_value());
        if(now<watchNextPlayer_[id])continue;
        watchNextPlayer_[id]=now+(peer.connection->playerWatchFast()?milliseconds(100):milliseconds(500));
        float accepted[3]{};const float* authoritative=nullptr;int phase=-1;
        if(battleRoyale_)if(const auto* p=battleRoyale_->player(id)){
            accepted[0]=p->position.x;accepted[1]=p->position.y;accepted[2]=p->position.z;authoritative=accepted;phase=int(p->phase);
        }
        auto row=peer.connection->playerWatchRow(id,authoritative,phase);
        if(!row.empty()){if(!rows.empty())rows+=',';rows+=row;}
    }
    watch::Fields frame;frame.raw("p","["+rows+"]");
    if(battleRoyale_&&now>=watchNextWorld_){
        watchNextWorld_=now+seconds(1);
        const auto z=battleRoyale_->zone();
        frame.raw("zone","["+watch::number(z.current.x)+","+watch::number(z.current.y)+","+watch::number(z.current.radius)+","+watch::number(z.next.x)+","+watch::number(z.next.y)+","+watch::number(z.next.radius)+"]");
        std::string vehicles;
        for(const auto& entry:battleRoyaleVehicles_){const auto& v=entry.second;if(!v.riders[0]&&!v.riders[1]&&!v.riders[2]&&!v.riders[3]&&!v.coast)continue;
            if(!vehicles.empty())vehicles+=',';
            vehicles+="["+std::to_string(entry.first)+","+watch::number(v.spot.location.x)+","+watch::number(v.spot.location.y)+","+watch::number(v.spot.location.z)+","+watch::number(v.spot.yaw)+","+watch::number(v.fuel)+","+watch::number(v.damage.body);
            for(auto id:v.riders)vehicles+=","+std::to_string(id);vehicles+="]";
        }
        frame.raw("vehicles","["+vehicles+"]");
    }
    if(!rows.empty()||frame.text.size()>6)watch::emit("frame",frame);
}
}  // namespace ogbg::game

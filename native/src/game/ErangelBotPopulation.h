#pragma once

#include "game/BotCover.h"
#include "game/ErangelBattleRoyale.h"
#include "game/ErangelBotLoadout.h"
#include "game/ErangelBotTerrain.h"
#include "game/ErangelPreparationTerrain.h"
#include "game/ErangelPreparationItems.h"
#include "game/FfaDamageModel.h"
#include "game/FfaDeathBoxLoot.h"
#include "game/FfaHitCandidate.h"
#include "game/PeriverkaBotDifficulty.h"
#include "game/TrainingBotAppearance.h"
#include "game/TrainingRifles.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>
#include <random>
#include <tuple>
#include <utility>
#include <vector>

namespace ogbg::game::erangel {

class BotPopulation {
    using Phase = BattleRoyaleRound::PlayerPhase;
    using Position = BattleRoyaleRound::Position;
    using Id = BattleRoyaleRound::PlayerId;
    using Zone = BattleRoyaleRound::ZoneState;
    using Area = std::pair<int, int>;
    static constexpr float kAreaSize = 6000.f;
    static constexpr float kSightRange = 10000.f;
    static constexpr float kHumanPursuitInterval = 300.f;
    static constexpr float kLandingLootTime = 22.f;
    static constexpr float kOpeningSeconds = 145.f;
    static constexpr float kOpeningEncounterRange = 2600.f;
    static constexpr float kZoneEncounterRange = 2500.f;
    static constexpr float kZoneCombatSpeed = 285.f;
    static constexpr float kZoneHealthReserveSeconds = 8.f;
    static constexpr float kSwimDepth = 150.f;
    static constexpr float kSwimCapsuleZ = kClientWaterlineZ + kSurfaceSwimCapsuleZ;
    // Distances are in centimeters. Increase the area searched before the final circles.
    struct EngagementRanges { float sight, pursuit; };
    static constexpr std::array<EngagementRanges, 3> kEarlyBotRanges{{
        {4000.f, 10500.f}, {6000.f, 26500.f}, {8500.f, 49000.f},
    }};
    struct LandingPlan {
        Position position;
        std::uint32_t weapon = 0;
    };

    struct CombatAnchor {
        Position position;
        bool descending;

        bool contains(Position bot) const {
            return descending ? inBotFightHemisphere(position, bot) : inBotFightRadius(position, bot);
        }
    };

public:
    using HumanDifficulty = std::map<Id,ffa::PeriverkaBotDifficulty::Settings>;
    static constexpr std::size_t kMaximumBots = kErangelPlayerLimit - 1;
    static constexpr std::size_t kMaximumParticipants = kErangelPlayerLimit;
    static constexpr std::size_t kNearbyActorLimit = 12;
    static constexpr Id kFirstBot = 0x200000;
    static constexpr std::size_t kPreparationBotLimit = std::size(kPreparationWeapons);
    static constexpr float kPreparationWalkSpeed = 245.f;
    static constexpr float kPreparationTurnSpeed = 2.5f;
    using PreparationTarget = std::pair<Id,Position>;

    struct PreparationMotion {
        Position position{};
        Position velocity{};
        float yaw = 0.f;
        const PreparationItem* tableWeapon = nullptr;
        Position pickupPoint{};
        std::array<Position,3> routes{};
        std::size_t routeIndex = 0;
        std::size_t routeLength = 0;
        float searchCoverAt = 0.f;
    };

    struct VehicleContact { Position velocity; float remaining; };

    struct Bot {
        Id id = 0;
        Position landing{};
        Position velocity{};
        Position destination{};
        float jumpAlongRoute = 0.f;
        float yaw = 0.f;
        float pitch = 0.f;
        std::int8_t peek = 0;
        float nextDecision = 0.f;
        float nextShot = 0.f;
        float visibleFireUntil = 0.f;
        float reloadAt = 0.f;
        float landedAt = 0.f;
        float firstPatrolAt = 0.f;
        float nextBotEngagementAt = 0.f;
        float engagementPauseUntil = 0.f;
        float coverUntil = 0.f;
        float avoidanceSign = 0.f;
        float avoidanceUntil = 0.f;
        float healAt = 0.f;
        float lastThreatAt = 0.f;
        float threatUntil = 0.f;
        Id target = 0;
        Id pursuingHuman = 0;
        Id threatenedBy = 0;
        std::uint32_t lootTarget = 0;
        std::uint32_t blockedLoot = 0;
        float retryLootAt = 0.f;
        unsigned shotsUntilPause = 0;
        std::uint32_t fireSequence = 0;
        std::uint32_t reloadSequence = 0;
        BotLoadout loadout;
        int firstAidKits = 0;
        unsigned kills = 0;
        bool hadGroundContact = false;
        bool swimming = false;
        bool rotatingToZone = false;
        std::optional<training::AvatarAppearance> appearance;
        std::optional<VehicleContact> vehicleContact;
        std::optional<PreparationMotion> preparation;
    };
    static ffa::DeathBoxLoot deathBoxInventory(const Bot& bot) {
        ffa::DeathBoxLoot loot;
        bot.loadout.appendTo(loot);
        if (bot.firstAidKits > 0) loot.items.push_back({601005, bot.firstAidKits});
        return loot;
    }

    struct Shot {
        Id shooter;
        Id target;
        int weapon;
        std::uint32_t attack;
        ffa::ReportedImpact impact;
        float damage = 0.f;
        float health = 0.f;
    };
    struct Counters {
        unsigned groundContacts = 0, gunsCollected = 0, ammunitionCollected = 0, reloads = 0;
        unsigned humanPursuits = 0;
        unsigned shots = 0, decisionsNear = 0, decisionsFar = 0, botHits = 0;
        unsigned botsKilledByBots = 0;
    };

    static std::size_t configuredCount() {
        const char* configured = std::getenv("LITE_CPP_ERANGEL_TEST_BOTS");
        if (!configured) return kMaximumBots;
        char* end = nullptr;
        const long count = std::strtol(configured, &end, 10);
        if (end == configured || *end != '\0' || count < 0 || count > static_cast<long>(kMaximumBots)) return 0;
        return static_cast<std::size_t>(count);
    }

    static std::size_t startingCount(std::size_t requested, std::size_t humanCount) {
        const auto available = kMaximumParticipants - (std::min)(humanCount, kMaximumParticipants);
        return (std::min)({requested, kMaximumBots, available});
    }

    static bool isBotId(Id id) { return id >= kFirstBot && id - kFirstBot < kMaximumBots; }

    std::optional<Id> replacementCandidate(const BattleRoyaleRound& round) const {
        std::vector<Position> humans;
        for (const auto& [id, player] : round.players()) {
            if (!isBotId(id) && player.phase != Phase::Eliminated && player.phase != Phase::WaitingForReinforcement)
                humans.push_back(player.position);
        }
        const auto engaged = [&](const Bot& bot) {
            const auto* opponent = round.player(bot.target);
            return (opponent && opponent->phase == Phase::Landed) ||
                bot.visibleFireUntil > elapsed_ || bot.threatUntil > elapsed_;
        };
        std::optional<Id> distant, idle;
        float distantDistance = 0.f, idleDistance = 0.f;
        for (const auto& bot : bots_) {
            const auto* player = round.player(bot.id);
            if (!player || player->phase == Phase::Eliminated) continue;
            float distance = (std::numeric_limits<float>::max)();
            for (const auto& human : humans)
                distance = (std::min)(distance, botCombatDistance(player->position, human));
            if (distance >= kBotFightRadius) {
                if (!distant || distance > distantDistance) {
                    distant = bot.id;
                    distantDistance = distance;
                }
                continue;
            }
            if (engaged(bot) || (idle && distance <= idleDistance)) continue;
            const bool underAttack = std::any_of(bots_.begin(), bots_.end(), [&](const Bot& other) {
                if (other.target != bot.id) return false;
                const auto* attacker = round.player(other.id);
                return attacker && attacker->phase == Phase::Landed;
            });
            if (!underAttack) {
                idle = bot.id;
                idleDistance = distance;
            }
        }
        return distant ? distant : idle;
    }

    void clear() {
        bots_.clear();
        dropSites_.clear();
        lootByArea_.clear();
        pursuedLoot_.clear();
        combatants_.clear();
        playerLandings_.clear();
        nextHumanPursuit_.clear();
        engagements_.clear();
        shots_.clear();
        preparationShots_.clear();
        terrain_ = {};
        walkableStructures_ = nullptr;
        counters_ = {};
        elapsed_ = 0.f;
        elapsedStep_ = 0.f;
        openingEnds_ = 0.f;
        preparationElapsed_ = 0.f;
        started_ = false;
        terrainReady_ = false;
        unrestrictedCombat_ = false;
        earlyBotRanges_ = kEarlyBotRanges.front();
    }

    void useWalkableStructures(const BotTerrain& terrain) { walkableStructures_ = &terrain; }

    void advancePreparation(std::size_t requested, std::size_t humanCount, const MapData& map,
                            float seconds, std::mt19937& random, const std::map<DoorKey,Door>& doors = {},
                            const std::vector<PreparationTarget>& humans = {}) {
        if (started_) return;
        const auto count = humanCount ? (std::min)(kPreparationBotLimit, startingCount(requested, humanCount)) : 0;
        if (count < bots_.size()) bots_.resize(count);
        if (!count) {
            preparationShots_.clear();
            preparationElapsed_ = 0.f;
            return;
        }
        initializeTerrain(map, doors);
        bots_.reserve(count);
        while (bots_.size() < count) {
            const auto slot = bots_.size();
            Bot bot;
            bot.id = kFirstBot + static_cast<Id>(slot);
            bot.appearance = training::randomBotAppearance(random);
            initializePreparation(bot, slot, map, random);
            bots_.push_back(bot);
        }
        if (!std::isfinite(seconds) || seconds <= 0.f) return;
        const float dt = (std::min)(seconds, .10f);
        preparationElapsed_ += dt;
        for (auto& bot : bots_)
            if (bot.preparation) moveDuringPreparation(bot, map, dt);
        auto targets = humans;
        for (const auto& bot : bots_)
            if (bot.preparation && bot.loadout.held().item)
                targets.emplace_back(bot.id, bot.preparation->position);
        for (auto& bot : bots_)
            if (bot.preparation && bot.loadout.held().item)
                fightDuringPreparation(bot, map, dt, random, targets);
    }

    float preparationElapsed() const { return preparationElapsed_; }

    std::size_t start(std::size_t requested, BattleRoyaleRound& round, const BattleRoyaleRound::Rules& rules,
                      const MapData& map, std::mt19937& random, const std::map<DoorKey,Door>& doors = {}) {
        const auto count = startingCount(requested, round.playerCount());
        if (!count || started_ || round.phase() != BattleRoyaleRound::Phase::Waiting) return 0;
        initializeTerrain(map, doors);
        routeStart_ = rules.flightStart;
        routeHeading_ = direction(rules.flightStart, rules.flightEnd);
        const float forced = alongRoute(round.forcedJumpPosition());
        for (const auto& [id, item] : round.loot()) {
            const auto& p = item.position;
            if (!terrain_.clearsBuildings(p, p)) continue;
            const auto floor = groundHeight(map,p.x, p.y);
            if (!floor || *floor < 80.f || !withinPickupHeight(*floor+kCapsuleHalfHeight,p.z)) continue;
            lootByArea_[area(p)].push_back(id);
            if (const auto* gun = training::rifle(item.item); gun && gun->ammoId) dropSites_.push_back({p,id});
        }
        const float firstExit = (std::min)(forced, alongRoute(round.manualJumpPosition()));
        const auto landingZone = rules.circleStages.empty() ? rules.initialCircle : rules.circleStages.front().target;
        std::uniform_real_distribution<float> stagger(.1f, .9f);
        std::vector<Position> landings;
        landings.reserve(count);
        bots_.resize(count);
        std::size_t registered = 0;
        for (std::size_t n = 0; n < count; ++n) {
            const float fraction = (static_cast<float>(n) + stagger(random)) / static_cast<float>(count);
            Bot bot;
            bot.appearance = bots_[n].appearance;
            if (!bot.appearance) bot.appearance = training::randomBotAppearance(random);
            const float exit = firstExit + (forced - firstExit) * (.03f + .92f*fraction);
            auto landing = pickLanding(exit,firstExit,forced,n,map,landings,&landingZone);
            if (!landing) landing = pickLanding(exit,firstExit,forced,n,map,landings,nullptr);
            if (!landing) landing = pickLanding(exit,firstExit,forced,n,map,landings,nullptr,1500.f);
            if (!landing) continue;
            bot.id = kFirstBot + static_cast<Id>(registered);
            bot.landing = landing->position;
            bot.lootTarget = landing->weapon;
            landings.push_back(bot.landing);
            bot.destination = bot.landing;
            bot.jumpAlongRoute = std::clamp(alongRoute(bot.landing) - 9000.f, firstExit, forced);
            bot.nextDecision = stagger(random);
            if (!round.join(bot.id)) break;
            bots_[registered++] = std::move(bot);
        }
        bots_.resize(registered);
        preparationShots_.clear();
        counters_ = {};
        started_ = true;
        return bots_.size();
    }

    void advance(BattleRoyaleRound& round, const MapData& map, float seconds, std::mt19937& random,
                 const std::vector<Id>& humans = {}, const HumanDifficulty& difficulty = {}) {
        if (bots_.empty() || !std::isfinite(seconds) || seconds <= 0.f ||
            round.phase() == BattleRoyaleRound::Phase::Finished) return;
        elapsedStep_ += seconds;
        if (elapsedStep_ < .125f) return;
        const float dt = (std::min)(std::exchange(elapsedStep_, 0.f), .25f);
        elapsed_ += dt;
        const auto zone = round.zone();
        unrestrictedCombat_ = zone.wave >= 4;
        earlyBotRanges_ = kEarlyBotRanges[std::clamp<std::size_t>(zone.wave, 1, kEarlyBotRanges.size()) - 1];
        updateCombatants(round, humans);
        if (!unrestrictedCombat_) updateHumanPursuits(round, humans);
        const float planeProgress = alongRoute(round.aircraftPosition());
        const BattleRoyaleRound::GroundHeight floor = [&](float x, float y) -> std::optional<float> {
            const auto land=groundHeight(map,x,y);
            float height=land.value_or(0.f);
            const auto roof=terrain_.roofHeight(x,y);
            if (roof>height) {
                const auto roofSurface=walkableStructures_?
                    walkableStructures_->walkableSurface(x,y,height,roof+50.f):std::nullopt;
                height=roofSurface.value_or(walkableStructures_ && walkableStructures_->throwableCollisionPlacements()
                    ? height : roof);
            }
            return requiresSwimming(height) ? kSwimCapsuleZ : height + kCapsuleHalfHeight;
        };
        for (auto& bot : bots_) {
            const auto* player = round.player(bot.id);
            if (!player || player->phase == Phase::Eliminated) continue;
            if (player->phase == Phase::Aboard) {
                if (planeProgress >= bot.jumpAlongRoute) round.jump(bot.id);
                continue;
            }
            const auto previous = player->position;
            bool aiming = false;
            bool touchedDown = false;
            const bool reacting = player->phase == Phase::Landed && bot.vehicleContact.has_value();
            if (reacting) {
                auto& reaction = *bot.vehicleContact;
                const float step = (std::min)(dt, reaction.remaining);
                moveOnGround(bot, round, map, previous, step, &reaction.velocity);
                reaction.remaining -= step;
                if (reaction.remaining <= 0.f) bot.vehicleContact.reset();
            } else if (player->phase != Phase::Landed) {
                const auto travel = direction(previous, bot.landing);
                const float scale = (std::min)(1.f, flatDistance(previous, bot.landing) / 1200.f);
                round.steer(bot.id, travel.x * scale, travel.y * scale);
                round.simulateAirbornePlayer(bot.id, dt, floor);
                if (player->phase == Phase::Landed) {
                    touchedDown = true;
                    const auto contact = player->position;
                    if (!terrain_.clearsBuildings(contact, contact) ||
                        !terrain_.clearsObstacles(contact, contact, 44.f) ||
                        !clearsStaticStructures(contact, contact, 34.f)) {
                        auto open = nearbyOutdoorLanding(map, contact);
                        if (!open) open = outdoorLandingAt(map, bot.landing);
                        if (open) {
                            round.setGroundPosition(bot.id, *open);
                            bot.destination = *open;
                        }
                    }
                    bot.nextDecision = elapsed_ + randomRange(random, .1f, .7f);
                }
            } else {
                if (!bot.hadGroundContact) {
                    ++counters_.groundContacts;
                    bot.landedAt = elapsed_;
                    // Spread the first proactive patrols over the early circles.
                    bot.firstPatrolAt = elapsed_ + randomRange(random, 35.f, 1100.f);
                    if (openingEnds_ == 0.f) openingEnds_ = elapsed_ + kOpeningSeconds;
                }
                if (const auto floor = map.botGroundHeight(previous.x, previous.y))
                    bot.swimming = requiresSwimming(*floor) && previous.z <= kClientWaterlineZ;
                if (!bot.loadout.landingKitIssued && elapsed_ >= bot.landedAt + kLandingKitSeconds)
                    bot.loadout.completeLandingKit(random);
                finishReload(bot, elapsed_);
                if (!bot.hadGroundContact || elapsed_ >= bot.nextDecision)
                    think(bot, round, map, zone, *player, random, difficulty);
                const auto* enemy = bot.target ? round.player(bot.target) : nullptr;
                const bool fighting = enemy && targetInRange(bot.target, previous, *enemy);
                if (!fighting) { bot.target = 0; bot.peek = 0; }
                if (fighting) bot.lastThreatAt = elapsed_;
                if (updateAid(bot,round,*player,fighting)) continue;
                if (fighting) aiming = engage(bot, map, previous, enemy->position, random, difficulty);
                if (!aiming || bot.rotatingToZone || elapsed_ < bot.coverUntil)
                    moveOnGround(bot, round, map, previous, dt);
            }
            const auto after = player->position;
            bot.velocity = touchedDown ? Position{} : Position{
                (after.x - previous.x) / dt, (after.y - previous.y) / dt, (after.z - previous.z) / dt};
            if (!aiming && std::hypot(bot.velocity.x, bot.velocity.y) > 10.f) {
                bot.yaw = std::atan2(bot.velocity.y, bot.velocity.x);
                bot.pitch = 0.f;
            }
        }
        for (auto& shot : shots_) {
            auto* target = find(shot.target);
            const auto* shooter = round.player(shot.shooter);
            if (!target || !shooter || shooter->phase != Phase::Landed || shot.damage != 0.f) continue;
            const auto hit = damageBot(round, shot.target, shot.weapon, "spine_03", shot.impact.distance, shot.shooter);
            if (!hit) continue;
            shot.damage = hit->first;
            shot.health = hit->second;
            ++counters_.botHits;
            if (hit->second == 0.f) {
                recordKill(shot.shooter);
                ++counters_.botsKilledByBots;
                // Give the winner time to reload, heal and loot before looking
                // for another bot. Incoming fire can still be answered.
                if (auto* winner = find(shot.shooter)) {
                    winner->nextBotEngagementAt = elapsed_ + (zone.wave >= 5
                        ? randomRange(random, 8.f, 22.f) : randomRange(random, 75.f, 130.f));
                }
            }
        }
    }

    std::optional<std::pair<float,float>> damageBot(BattleRoyaleRound& round, Id target, int weapon,
                                                    const std::string& bone, float distance, Id attacker = 0) {
        auto* victim = find(target);
        if (!victim) return std::nullopt;
        const bool head = bone == "Head" || bone == "neck_01";
        auto& armor = victim->loadout.gear[head ? 1 : 2];
        const auto hit = ffa::weaponDamage(weapon,bone,distance,armor.item,(std::max)(0.f,armor.durability));
        if (!hit) return std::nullopt;
        const auto applied = damageBotHealth(round,target,hit->healthDamage,attacker);
        if (applied && armor.item) {
            armor.durability = hit->durabilityAfter;
            if (armor.durability <= 0.f) armor = {};
        }
        return applied;
    }

    std::optional<std::pair<float,float>> damageBotHealth(BattleRoyaleRound& round, Id target,
                                                          float damage, Id attacker) {
        const auto* player = round.player(target);
        auto* victim = find(target);
        if (!victim || !player || player->phase != Phase::Landed ||
            round.phase() == BattleRoyaleRound::Phase::Finished || !std::isfinite(damage) || damage <= 0.f)
            return std::nullopt;
        const float after = (std::max)(0.f, player->health - damage);
        if (!round.setHealth(target, after)) return std::nullopt;
        if (attacker && attacker != target && after > 0.f) {
            victim->threatenedBy = attacker;
            victim->threatUntil = elapsed_ + 7.f;
            victim->nextDecision = (std::min)(victim->nextDecision, elapsed_ + .25f);
        }
        return std::make_pair(damage, after);
    }

    Id placeVehicleTestBot(BattleRoyaleRound& round, Id requested, Position position) {
        if (!withinWorld(position)) return 0;
        for (auto& bot : bots_) {
            if (requested && requested != bot.id) continue;
            const auto* player = round.player(bot.id);
            if (!player || player->phase != Phase::Landed || player->health <= 0.f) continue;
            if (!round.setGroundPosition(bot.id, position)) return 0;
            bot.destination = position;
            bot.velocity = {};
            bot.target = 0;
            bot.rotatingToZone = false;
            bot.hadGroundContact = true;
            bot.nextDecision = elapsed_ + 30.f;
            bot.nextShot = elapsed_ + 30.f;
            bot.coverUntil = elapsed_ + 30.f;
            return bot.id;
        }
        return 0;
    }

    void reactToVehicleContact(Id target, Position from, Position to, Position contact, float speed) {
        auto* bot = find(target);
        const float distance = flatDistance(from, to);
        if (!bot || distance < 1.f || !std::isfinite(speed) || speed < 20.f) return;
        const auto forward = direction(from, to);
        const float lateral = (contact.y - to.y) * forward.x - (contact.x - to.x) * forward.y;
        const float side = lateral > 0.f || (lateral == 0.f && (target & 1u)) ? 1.f : -1.f;
        const float strength = std::clamp(speed * .7f, 120.f, 950.f);
        constexpr float duration = .36f;
        // Guide surviving bots away from the vehicle's path during the short collision reaction.
        // Their ordinary ground and obstruction checks remain active for each displacement.
        bot->vehicleContact = VehicleContact{
            {strength * (.65f * forward.x - .76f * side * forward.y),
             strength * (.65f * forward.y + .76f * side * forward.x), 0.f}, duration};
        bot->peek = 0;
        bot->visibleFireUntil = elapsed_;
        bot->nextShot = (std::max)(bot->nextShot, elapsed_ + duration);
    }

    bool visible(const MapData& map, Position from, Position to) const {
        if (walkableStructures_ && walkableStructures_->throwableCollisionPlacements())
            return walkableStructures_->visible(map,from,to);
        return terrain_.visible(map, from, to);
    }

    bool weaponVisible(const MapData& map, Position from, Position to) const {
        if (walkableStructures_ && walkableStructures_->throwableCollisionPlacements())
            return walkableStructures_->weaponVisible(map, from, to);
        return terrain_.weaponVisible(map, from, to);
    }

    unsigned recordKill(Id id) {
        auto* killer = find(id);
        return killer ? ++killer->kills : 0;
    }

    const Bot* bot(Id id) const {
        return id >= kFirstBot && id - kFirstBot < bots_.size() ? &bots_[id - kFirstBot] : nullptr;
    }
    static std::string name(Id id) { return "Bot" + std::to_string(id - kFirstBot + 1); }

    template<class AlreadyVisible>
    std::vector<Id> nearby(const BattleRoyaleRound& round, const BattleRoyaleRound::Player& observer,
                           const AlreadyVisible& existing) const {
        using P = BattleRoyaleRound::PlayerPhase;
        const bool observerAir = observer.phase == P::Aboard || observer.phase == P::Falling || observer.phase == P::Parachuting;
        // Bounded nearest actors retain the existing twelve-bot presentation cap.
        return nearbyPositions(observer.position, observerAir ? 200000.f : 65000.f,
            observerAir ? 20000.f : 10000.f, 5000.f, existing, [&](const Bot& bot)
                               -> std::optional<Position> {
            const auto* target = round.player(bot.id);
            if (!target || (target->phase != P::Landed && target->phase != P::Falling &&
                            target->phase != P::Parachuting)) return std::nullopt;
            if (!observerAir && target->phase != P::Landed &&
                flatDistance(observer.position, target->position) > 65000.f) return std::nullopt;
            return target->position;
        }, observerAir);
    }

    template<class AlreadyVisible>
    std::vector<Id> nearbyDuringPreparation(Position origin, const AlreadyVisible& existing) const {
        return nearbyPositions(origin, 8500.f, 700.f, 480.f, existing, [](const Bot& bot)
                               -> std::optional<Position> {
            return bot.preparation ? std::optional{bot.preparation->position} : std::nullopt;
        });
    }

    const std::vector<Bot>& bots() const { return bots_; }
    const Counters& counters() const { return counters_; }
    float elapsed() const { return elapsed_; }
    std::vector<Shot> takeShots() { return std::exchange(shots_, {}); }
    std::vector<Shot> takePreparationShots() { return std::exchange(preparationShots_, {}); }

private:
    template<class AlreadyVisible, class Locate>
    std::vector<Id> nearbyPositions(Position origin, float radius, float margin, float preference,
                                    const AlreadyVisible& existing, const Locate& locate, bool spatialDistance = false) const {
        std::vector<std::pair<float,Id>> candidates;
        candidates.reserve(bots_.size());
        for (const auto& bot : bots_) {
            const auto position = locate(bot);
            if (!position) continue;
            const bool known = existing(bot.id);
            const float range = spatialDistance ? botCombatDistance(origin, *position) : flatDistance(origin, *position);
            if (range <= radius + (known ? margin : 0.f))
                candidates.emplace_back(range - (known ? preference : 0.f), bot.id);
        }
        const auto count = (std::min)(kNearbyActorLimit, candidates.size());
        std::partial_sort(candidates.begin(), candidates.begin() + count, candidates.end());
        std::vector<Id> result;
        result.reserve(count);
        for (std::size_t i = 0; i < count; ++i) result.push_back(candidates[i].second);
        return result;
    }

    void initializeTerrain(const MapData& map, const std::map<DoorKey,Door>& doors) {
        if (terrainReady_) return;
        terrain_.setBuildings(map.botBuildings, doors);
        terrainReady_ = true;
    }

    bool clearsStaticStructures(Position from, Position to, float radius = 34.f) const {
        if (!walkableStructures_ || !walkableStructures_->throwableCollisionPlacements()) return true;
        auto shoulderFrom = from, shoulderTo = to;
        shoulderFrom.z += 36.f;
        shoulderTo.z += 36.f;
        return !walkableStructures_->sweepStructures(from, to, radius).hit &&
               !walkableStructures_->sweepStructures(shoulderFrom, shoulderTo, radius).hit;
    }

    std::optional<Position> outdoorLandingAt(const MapData& map, Position point) const {
        const auto height = groundHeight(map,point.x, point.y);
        if (!height || *height <= 80.f) return std::nullopt;
        point.z = *height+kCapsuleHalfHeight;
        if (!terrain_.clearsBuildings(point, point) ||
            !terrain_.clearsObstacles(point, point, 44.f) ||
            !clearsStaticStructures(point, point, 36.f)) return std::nullopt;
        return point;
    }

    std::optional<Position> nearbyOutdoorLanding(const MapData& map, Position around) const {
        constexpr float diagonal = .7071068f;
        constexpr std::array<std::pair<float,float>,8> directions{{
            {1.f,0.f},{-1.f,0.f},{0.f,1.f},{0.f,-1.f},
            {diagonal,diagonal},{diagonal,-diagonal},{-diagonal,diagonal},{-diagonal,-diagonal}
        }};
        for (const auto radius : {250.f, 500.f, 1000.f, 2000.f, 4000.f, 8000.f}) {
            for (const auto& [x, y] : directions) {
                if (auto open = outdoorLandingAt(map, {around.x + radius*x, around.y + radius*y, around.z}))
                    return open;
            }
        }
        return std::nullopt;
    }

    std::optional<float> preparationFloor(const MapData& map, Position point) const {
        const auto runway = preparationRunwayHeight(point.x,point.y);
        const auto ground = map.botGroundHeight(point.x,point.y);
        auto floor = runway ? runway : ground;
        if (ground && floor) floor = (std::max)(*floor,*ground);
        if (!floor || *floor < 250.f || *floor > 650.f) return {};
        if (walkableStructures_) {
            if (const auto surface = walkableStructures_->walkableSurface(point.x,point.y,*floor-8.f,*floor+55.f))
                floor = (std::max)(*floor,*surface);
        }
        return *floor + kCapsuleHalfHeight;
    }

    void initializePreparation(Bot& bot, std::size_t slot, const MapData& map, std::mt19937& random) const {
        // Spread the five approaches across the existing weapon tables. The
        // pickup point is on the player-facing side, within the normal reach.
        const auto item = std::find_if(std::begin(kPreparationItems), std::end(kPreparationItems),
            [&](const PreparationItem& entry) { return entry.item.itemId == kPreparationWeapons[slot].itemId; });
        if (item == std::end(kPreparationItems)) return;
        const auto& p = item->position;
        const Position pickup{p[0] - 145.f, p[1] + 110.f, p[2]};
        Position start{pickup.x - 480.f, pickup.y + 500.f + randomRange(random, -55.f, 55.f), 0.f};
        auto floor = preparationFloor(map, start);
        if (!floor || !preparationFloor(map, pickup)) return;
        start.z = *floor;
        const auto heading = direction(start, pickup);
        bot.preparation = PreparationMotion{start, {}, std::atan2(heading.y,heading.x), &*item, pickup};
        auto& motion = *bot.preparation;
        const auto along = PreparationCover::local(pickup).x;
        if (slot % 2 == 0 && along < PreparationCover::panels.back()[1]) {
            const float gap = PreparationCover::nearestGap(along);
            motion.routes = {PreparationCover::world(gap,125.f), PreparationCover::world(gap,-125.f),
                             PreparationCover::world(along,-240.f)};
            motion.routeLength = 3;
        } else {
            motion.routes[0] = PreparationCover::world(along, 425.f+85.f*static_cast<float>(slot % 3));
            motion.routeLength = 1;
        }
    }

    void moveDuringPreparation(Bot& bot, const MapData& map, float dt) {
        auto& motion = *bot.preparation;
        const auto previous = motion.position;
        const bool armed = bot.loadout.held().item != 0;
        if (armed && motion.routeIndex == motion.routeLength) return;
        const auto destination = armed ? motion.routes[motion.routeIndex] : motion.pickupPoint;
        const auto heading = direction(previous, destination);
        const float distance = flatDistance(previous, destination);
        if (distance <= 10.125f) {
            motion.velocity = {};
            if (armed) {
                ++motion.routeIndex;
            } else {
                const auto& item = *motion.tableWeapon;
                const auto& p = item.position;
                const auto* weapon = training::rifle(item.item.itemId);
                if (weapon && std::hypot(previous.x-p[0],previous.y-p[1],previous.z-p[2]) <= 250.f &&
                    bot.loadout.collect({1, weapon->itemId, 1, {p[0],p[1],p[2]}})) {
                    // The table loadout is private to preparation, including its ammunition.
                    bot.loadout.ammunition[weapon->ammoId] = weapon->capacity * 3;
                }
            }
            return;
        }
        constexpr float acceleration = 360.f;
        const float speed = std::hypot(motion.velocity.x, motion.velocity.y);
        const float stoppingSpeed = std::sqrt(2.f * acceleration * (std::max)(0.f, distance-10.f));
        const float desired = (std::min)(stoppingSpeed, kPreparationWalkSpeed);
        const float nextSpeed = speed + std::clamp(desired-speed, -acceleration*dt, acceleration*dt);
        const float step = (std::min)(distance, nextSpeed * dt);
        Position next{previous.x + heading.x * step, previous.y + heading.y * step, previous.z};
        const auto floor = preparationFloor(map, next);
        if (!floor || std::abs(*floor - previous.z) > 28.f) {
            motion.velocity = {};
            return;
        }
        next.z = *floor;
        if (!walkDuringPreparation(map,previous,next)) {
            motion.velocity = {};
            return;
        }
        motion.position = next;
        motion.velocity = {heading.x*nextSpeed, heading.y*nextSpeed,(next.z-previous.z)/dt};
        bot.peek = 0;
        turnPreparation(motion,std::atan2(heading.y,heading.x),dt);
    }

    static float turnPreparation(PreparationMotion& motion, float desiredYaw, float dt) {
        const auto turn = std::remainder(desiredYaw-motion.yaw, static_cast<float>(kFullTurn));
        const auto limit = kPreparationTurnSpeed * dt;
        motion.yaw += std::clamp(turn,-limit,limit);
        return std::abs(turn);
    }

    bool walkDuringPreparation(const MapData& map, Position from, Position to) const {
        if (!terrain_.clearsBuildings(from,to)) return false;
        // Test torso and shoulders separately. The floor comes from the
        // downward sample, so the movement sweep cannot step onto a wall.
        auto shoulderFrom = from, shoulderTo = to;
        shoulderFrom.z += 36.f;
        shoulderTo.z += 36.f;
        if (!PreparationCover::clear(shoulderFrom,shoulderTo,34.f)) return false;
        return !walkableStructures_ ||
               (!walkableStructures_->sweepThrowable(map,from,to,34.f).hit &&
                !walkableStructures_->sweepThrowable(map,shoulderFrom,shoulderTo,34.f).hit);
    }

    std::optional<game::bot::AimOrigin> preparationAim(const MapData& map, Position eyes, Position target) const {
        const float from[]{eyes.x,eyes.y,eyes.z}, to[]{target.x,target.y,target.z};
        return game::bot::aimOrigin(from,to,[&](const float (&a)[3],const float (&b)[3]) {
            const Position start{a[0],a[1],a[2]}, end{b[0],b[1],b[2]};
            return PreparationCover::clear(start,end) && visible(map,start,end);
        });
    }

    bool findPreparationCover(Bot& bot, const MapData& map, Position target, std::mt19937& random) const {
        auto& motion = *bot.preparation;
        const auto here = PreparationCover::local(motion.position);
        const float side = here.y >= 0.f ? 1.f : -1.f;
        float best = 1400.f;
        std::optional<Position> cover;
        const auto consider = [&](Position position) {
            const float distance = flatDistance(motion.position,position);
            if (distance < 70.f || distance >= best) return;
            const auto floor = preparationFloor(map,position);
            if (!floor) return;
            position.z = *floor;
            if (!walkDuringPreparation(map,motion.position,position)) return;
            if (std::any_of(bots_.begin(),bots_.end(),[&](const Bot& other) {
                    return other.id != bot.id && other.preparation &&
                        flatDistance(other.preparation->position,position) < 120.f;
                })) return;
            auto eyes = position;
            eyes.z += 52.f;
            const auto aim = preparationAim(map,eyes,target);
            if (!aim || !aim->peek) return;
            const auto score = distance + randomRange(random, 0.f, 170.f);
            if (score < best) {
                best = score;
                cover = position;
            }
        };
        if (side*PreparationCover::local(target).y <= 0.f) {
            for (const auto& panel : PreparationCover::panels)
                for (float edge : panel)
                    for (float shift : {-42.f, -21.f, 0.f, 21.f, 42.f})
                        consider(PreparationCover::world(edge+shift,side*70.f));
        }
        if (!cover) {
            const auto toward = direction(motion.position,target);
            for (float offset : {-950.f, -600.f, -330.f, 330.f, 600.f, 950.f}) {
                for (float retreat : {0.f, 300.f}) {
                    const auto p = motion.position;
                    consider({p.x-toward.y*offset-toward.x*retreat,
                              p.y+toward.x*offset-toward.y*retreat,p.z});
                }
            }
        }
        if (!cover) return false;
        motion.routes[0] = *cover;
        motion.routeIndex = 0;
        motion.routeLength = 1;
        return true;
    }

    void fightDuringPreparation(Bot& bot, const MapData& map, float dt, std::mt19937& random,
                                const std::vector<PreparationTarget>& targets) {
        auto& motion = *bot.preparation;
        auto& gun = bot.loadout.held();
        const auto* weapon = training::rifle(gun.item);
        if (!weapon) return;
        auto& reserve = bot.loadout.ammunition[weapon->ammoId];
        if (reserve == 0) reserve = weapon->capacity * 2;
        finishReload(bot, preparationElapsed_);
        if (motion.routeIndex < motion.routeLength) return;
        if (preparationElapsed_ < bot.coverUntil) {
            if (preparationElapsed_ >= bot.visibleFireUntil) bot.peek = 0;
            return;
        }
        auto eyes = motion.position;
        eyes.z += 52.f;
        const auto inRange = [&](const PreparationTarget& target) {
            return target.first != bot.id && flatDistanceSquared(target.second,motion.position) <= 3000.f*3000.f;
        };
        if (preparationElapsed_ >= bot.nextDecision) {
            std::vector<Id> nearby;
            for (const auto& target : targets)
                if (inRange(target)) nearby.push_back(target.first);
            bot.target = nearby.empty() ? 0 : nearby[std::uniform_int_distribution<std::size_t>(0,nearby.size()-1)(random)];
            bot.nextDecision = preparationElapsed_ + randomRange(random,2.f,3.5f);
        }
        const auto candidate = std::find_if(targets.begin(),targets.end(),[&](const auto& target) {
            return target.first == bot.target && inRange(target);
        });
        if (candidate == targets.end()) {
            bot.peek = 0;
            return;
        }
        auto target = candidate->second;
        target.z += 35.f;
        const auto aim = preparationAim(map,eyes,target);
        if ((!aim || !aim->peek) && preparationElapsed_ >= motion.searchCoverAt) {
            motion.searchCoverAt = preparationElapsed_ + randomRange(random,3.f,5.f);
            if (findPreparationCover(bot,map,target,random)) {
                bot.coverUntil = preparationElapsed_ + .85f;
                return;
            }
        }
        if (!aim) {
            bot.peek = 0;
            return;
        }
        bot.peek = aim->peek;
        const Position from{aim->point[0],aim->point[1],aim->point[2]};
        const float dx = target.x-from.x, dy = target.y-from.y;
        const auto angle = turnPreparation(motion,std::atan2(dy,dx),dt);
        bot.pitch = std::atan2(target.z-from.z,std::hypot(dx,dy));
        if (!gun.magazine || bot.reloadAt > 0.f || angle > .13f || preparationElapsed_ < bot.nextShot) return;
        --gun.magazine;
        ++bot.fireSequence;
        bot.visibleFireUntil = preparationElapsed_ + .22f;
        bot.nextShot = preparationElapsed_ + randomRange(random,.45f,.8f);
        if (bot.peek) bot.coverUntil = preparationElapsed_ + randomRange(random,.9f,1.35f);
        // Put the effect at the front of the chest so the mesh does not hide it.
        const auto toward = direction(from,target);
        target.x -= toward.x*30.f;
        target.y -= toward.y*30.f;
        const auto attack = 0x60000000u + ((bot.id-kFirstBot) << 16) + (bot.fireSequence & 0xffffu);
        preparationShots_.push_back({bot.id,candidate->first,gun.item,attack,makeImpact(from,target)});
    }

    static float randomRange(std::mt19937& random, float low, float high) {
        return std::uniform_real_distribution<float>(low, high)(random);
    }

    static float flatDistance(Position a, Position b) { return std::hypot(a.x - b.x, a.y - b.y); }

    static float flatDistanceSquared(Position a, Position b) {
        const float x = a.x - b.x, y = a.y - b.y;
        return x*x + y*y;
    }

    static Position direction(Position from, Position to) {
        const float length = flatDistance(from, to);
        return length > 0.f ? Position{(to.x - from.x) / length, (to.y - from.y) / length, 0.f} : Position{};
    }

    static Area area(Position point) {
        return {static_cast<int>(point.x / kAreaSize), static_cast<int>(point.y / kAreaSize)};
    }

    Bot* find(Id id) { return id >= kFirstBot && id - kFirstBot < bots_.size() ? &bots_[id - kFirstBot] : nullptr; }

    float alongRoute(Position point) const {
        return (point.x - routeStart_.x) * routeHeading_.x + (point.y - routeStart_.y) * routeHeading_.y;
    }

    Position routePoint(float along) const {
        return {routeStart_.x + routeHeading_.x * along, routeStart_.y + routeHeading_.y * along, routeStart_.z};
    }

    std::optional<LandingPlan> pickLanding(float scheduledExit, float firstExit, float forcedExit, std::size_t slot,
                         const MapData& map, const std::vector<Position>& landings, const BattleRoyaleRound::Circle* zone,
                         float minimumSpacing = 5000.f) const {
        constexpr float maximumGlide = 100000.f;
        constexpr float preferredSpacing = 11000.f;
        const auto scheduled = routePoint(scheduledExit);
        const auto spacing = [&](Position candidate) {
            float nearest = (std::numeric_limits<float>::max)();
            for (const auto& previous : landings)
                nearest = (std::min)(nearest, flatDistanceSquared(previous,candidate));
            return nearest;
        };
        const auto reachable = [&](Position candidate) {
            if (zone && flatDistance(candidate,{zone->x,zone->y,0.f}) > zone->radius) return false;
            const auto exit = std::clamp(alongRoute(candidate)-9000.f,firstExit,forcedExit);
            return flatDistanceSquared(routePoint(exit),candidate) <= maximumGlide*maximumGlide;
        };
        // Select separate landing positions. The authored gun marker can be up to 11 m
        // from where the bot lands and must not be treated as an unused second position.
        std::optional<LandingPlan> best;
        unsigned bestGroup = 2;
        float bestCost = (std::numeric_limits<float>::max)();
        for (const auto& site : dropSites_) {
            const auto landing = site.position;
            const float away = spacing(landing);
            if (away < minimumSpacing*minimumSpacing || !reachable(landing)) continue;
            const unsigned group = away >= preferredSpacing*preferredSpacing ? 0 : 1;
            const auto exit = std::clamp(alongRoute(landing)-9000.f,firstExit,forcedExit);
            const auto jump = routePoint(exit);
            const float side = routeHeading_.x*(landing.y-jump.y)-routeHeading_.y*(landing.x-jump.x);
            const float sidePenalty = (side >= 0.f) == (slot % 2 == 0) ? 0.f : 2500.f;
            const float cost = flatDistance(scheduled,landing)+.18f*flatDistance(jump,landing)+sidePenalty;
            if (group < bestGroup || (group == bestGroup && cost < bestCost)) {
                best = site;
                bestGroup = group;
                bestCost = cost;
            }
        }
        if (best) {
            const auto marker = best->position;
            const auto towardPlane = direction(marker,scheduled);
            for (const float offset : {1100.f,550.f}) {
                const Position beside{marker.x+towardPlane.x*offset,marker.y+towardPlane.y*offset,marker.z};
                const auto surface = outdoorLandingAt(map,beside);
                if (surface && std::abs(surface->z-kCapsuleHalfHeight-marker.z) < 280.f &&
                    spacing(*surface) >= minimumSpacing*minimumSpacing && reachable(*surface) &&
                    terrain_.clearsBuildings(*surface,marker)) return LandingPlan{*surface,best->weapon};
            }
            if (auto surface = outdoorLandingAt(map,marker)) return LandingPlan{*surface,best->weapon};
        }

        // Some stretches of the flight corridor have very few outdoor gun markers.
        // Use reachable, empty terrain on either side instead of piling up on one gun.
        float farthest = -1.f;
        std::optional<Position> fallback;
        const float side = slot % 2 ? -1.f : 1.f;
        for (const float forward : {0.f,-11000.f,11000.f,-33000.f,33000.f,-60000.f,60000.f}) {
            const auto base = routePoint(std::clamp(scheduledExit+forward,firstExit,forcedExit));
            for (const float across : {0.f,11000.f,-11000.f,22000.f,-22000.f,44000.f,-44000.f,70000.f,-70000.f}) {
                const auto candidate = outdoorLandingAt(map,{base.x-side*routeHeading_.y*across,
                                                              base.y+side*routeHeading_.x*across,base.z});
                if (!candidate || !reachable(*candidate)) continue;
                const float away = spacing(*candidate);
                if (away >= preferredSpacing*preferredSpacing) return LandingPlan{*candidate};
                if (away > farthest) { fallback = candidate; farthest = away; }
            }
        }
        if (fallback && farthest >= minimumSpacing*minimumSpacing) return LandingPlan{*fallback};
        // A scheduled exit can be over a long channel. Search the rest of the
        // ejection corridor before considering a closer site or skipping this bot.
        for (float along=firstExit; along<=forcedExit; along+=10000.f) {
            const auto candidate=nearbyOutdoorLanding(map,routePoint(along));
            if (!candidate || !reachable(*candidate)) continue;
            const float away=spacing(*candidate);
            if (away>=preferredSpacing*preferredSpacing) return LandingPlan{*candidate};
            if (away>farthest) { fallback=candidate; farthest=away; }
        }
        if (fallback && farthest >= minimumSpacing*minimumSpacing) return LandingPlan{*fallback};
        return std::nullopt;
    }

    void updateCombatants(const BattleRoyaleRound& round, const std::vector<Id>& humans) {
        combatants_.clear();
        pursuedLoot_.clear();
        engagements_.clear();
        humanCombatPositions_.clear();
        const auto add = [&](Id id) {
            const auto* player = round.player(id);
            if (!player || player->phase != Phase::Landed) return;
            if (!isBotId(id)) {
                if (!player->reinforcement) playerLandings_.try_emplace(id,elapsed_);
                humanCombatPositions_.push_back({player->position,false});
            }
            if (!inWater(id, player->position)) combatants_[area(player->position)].push_back(id);
        };
        for (const auto id : humans) {
            const auto* player = round.player(id);
            if (player && player->descendingReinforcement()) {
                humanCombatPositions_.push_back({player->position,true});
            } else add(id);
        }
        for (const auto& bot : bots_) {
            add(bot.id);
            const auto* player = round.player(bot.id);
            if (!player || player->phase == Phase::Eliminated) continue;
            if (bot.lootTarget) pursuedLoot_.emplace(bot.lootTarget,bot.id);
            if (player->phase == Phase::Landed && bot.target) ++engagements_[bot.target];
        }
    }

    static bool hasLoadedWeapon(const Bot& bot) {
        return std::any_of(bot.loadout.guns.begin(),bot.loadout.guns.end(),
            [](const BotLoadout::Gun& gun) { return gun.magazine > 0; });
    }

    void updateHumanPursuits(const BattleRoyaleRound& round, const std::vector<Id>& humans) {
        for (auto& bot : bots_) {
            if (!bot.pursuingHuman) continue;
            const auto* hunter = round.player(bot.id);
            const auto* human = round.player(bot.pursuingHuman);
            if (!hunter || hunter->phase != Phase::Landed || bot.swimming ||
                !human || human->phase != Phase::Landed || !inBotFightRadius(human->position,hunter->position)) {
                if (bot.target == bot.pursuingHuman) bot.target = 0;
                bot.pursuingHuman = 0;
            }
        }

        for (const auto id : humans) {
            const auto* human = round.player(id);
            if (!human || human->phase != Phase::Landed) continue;
            auto& next = nextHumanPursuit_.try_emplace(id,elapsed_+kHumanPursuitInterval).first->second;
            if (elapsed_ < next || inWater(id, human->position)) continue;
            const auto engaged = engagements_.find(id);
            if (engaged != engagements_.end() && engaged->second != 0) continue;
            if (std::any_of(bots_.begin(),bots_.end(),[&](const Bot& bot) { return bot.pursuingHuman == id; }))
                continue;
            Bot* choice = nullptr;
            float best = kBotFightRadius;
            for (auto& bot : bots_) {
                const auto* player = round.player(bot.id);
                if (!player || player->phase != Phase::Landed || bot.swimming ||
                    bot.target || bot.pursuingHuman || !hasLoadedWeapon(bot)) continue;
                const float distance = botCombatDistance(human->position,player->position);
                if (distance > best) continue;
                choice = &bot;
                best = distance;
            }
            if (!choice) continue;
            choice->pursuingHuman = id;
            choice->nextDecision = elapsed_;
            next = elapsed_+kHumanPursuitInterval;
            ++counters_.humanPursuits;
        }
    }

    bool canFightAnotherBot(Position first, Position second) const {
        return std::any_of(humanCombatPositions_.begin(), humanCombatPositions_.end(),
            [&](const CombatAnchor& human) { return human.contains(first) && human.contains(second); });
    }

    bool readyToFindBot(const Bot& bot) const {
        return elapsed_ >= bot.nextBotEngagementAt &&
            (unrestrictedCombat_ || elapsed_ >= bot.firstPatrolAt);
    }

    float humanDistance(Position here) const {
        float distance = 1e9f;
        for (const auto& human : humanCombatPositions_) {
            if (!human.descending || here.z <= human.position.z)
                distance = (std::min)(distance, botCombatDistance(here, human.position));
        }
        return distance;
    }

    bool targetInRange(Id id, Position here, const BattleRoyaleRound::Player& enemy) const {
        if (enemy.phase != Phase::Landed || std::abs(enemy.position.z - here.z) > 1400.f) return false;
        const float distance = flatDistance(here, enemy.position);
        if (distance >= kSightRange) return false;
        return unrestrictedCombat_ || !isBotId(id) || distance < earlyBotRanges_.sight ||
            canFightAnotherBot(here, enemy.position);
    }

    std::optional<game::bot::AimOrigin> shootingOrigin(const MapData& map, Position from, Position target) const {
        const float eye[]{from.x,from.y,from.z};
        const float point[]{target.x,target.y,target.z};
        return game::bot::aimOrigin(eye,point,[&](const float (&a)[3],const float (&b)[3]){
            return visible(map,{a[0],a[1],a[2]},{b[0],b[1],b[2]});
        });
    }

    Id chooseTarget(const Bot& bot, const BattleRoyaleRound& round, const MapData& map, Position here) const {
        Id best = 0;
        float bestScore = kSightRange;
        const bool opening = elapsed_ < openingEnds_;
        const bool justLanded = elapsed_ - bot.landedAt < kLandingLootTime;
        auto eyes = here;
        eyes.z += 58.f;
        const float forwardX = std::cos(bot.yaw), forwardY = std::sin(bot.yaw);
        constexpr float cosHalfView = .422618f; // A 130-degree view cone.
        const auto consider = [&](Id id) {
            if (id == bot.id) return;
            const auto* candidate = round.player(id);
            if (!candidate || !targetInRange(id, here, *candidate)) return;
            auto torso = candidate->position;
            const float distance = flatDistance(here, torso);
            if (distance < 80.f) return;
            const bool otherBot = isBotId(id);
            if (bot.rotatingToZone && (!otherBot || distance > kZoneEncounterRange)) return;
            const bool defending = id == bot.threatenedBy && elapsed_ < bot.threatUntil;
            const bool held = id == bot.target;
            const bool pursuing = !unrestrictedCombat_ && id == bot.pursuingHuman;
            if (otherBot && !held && !defending) {
                const bool canStart = bot.rotatingToZone ? elapsed_ >= bot.nextBotEngagementAt :
                    readyToFindBot(bot) || (!unrestrictedCombat_ && canFightAnotherBot(here, torso));
                if (!canStart) return;
            }
            if (!bot.rotatingToZone && !unrestrictedCombat_ && bot.pursuingHuman && !pursuing && !defending) return;
            if (!unrestrictedCombat_ && !otherBot) {
                const auto engaged = engagements_.find(id);
                if (!held && engaged != engagements_.end() && engaged->second > 0) return;
                if (!pursuing && std::any_of(bots_.begin(),bots_.end(),
                        [&](const Bot& other) { return other.pursuingHuman == id; })) return;
            }
            if (!defending && !pursuing) {
                if (justLanded || (otherBot && opening && distance > kOpeningEncounterRange)) return;
                if (const auto arrived = playerLandings_.find(id);
                    arrived != playerLandings_.end() && elapsed_ - arrived->second < 8.f) return;
                const auto engaged = engagements_.find(id);
                if (!unrestrictedCombat_ && !held && otherBot &&
                    engaged != engagements_.end() && engaged->second >= 2u) return;
                const float ahead = (torso.x - here.x)*forwardX + (torso.y - here.y)*forwardY;
                if (otherBot && !held && !bot.rotatingToZone && distance > 400.f && ahead < distance*cosHalfView) return;
            }
            const float score = pursuing ? -1.f : distance * (defending ? .45f : held ? .75f : 1.f);
            if (score >= bestScore) return;
            torso.z += 38.f;
            if (!shootingOrigin(map,eyes,torso)) return;
            best = id;
            bestScore = score;
        };
        const auto [x,y] = area(here);
        constexpr int cells = static_cast<int>(kSightRange / kAreaSize) + 1;
        for (int ox = -cells; ox <= cells; ++ox) {
            for (int oy = -cells; oy <= cells; ++oy) {
                const auto found = combatants_.find({x + ox, y + oy});
                if (found == combatants_.end()) continue;
                for (const auto id : found->second) consider(id);
            }
        }
        return best;
    }

    bool engage(Bot& bot, const MapData& map, Position here, Position target, std::mt19937& random,
                const HumanDifficulty& difficulty) {
        target.z += 38.f;
        const auto shot = shootingOrigin(map,{here.x,here.y,here.z+58.f},target);
        const float distance = shot ? std::hypot(target.x-shot->point[0],target.y-shot->point[1],
                                                 target.z-shot->point[2]) : 0.f;
        if (distance < 80.f || distance > kSightRange) {
            bot.peek = 0;
            bot.target = 0;
            return false;
        }
        bot.peek = shot->peek;
        const float dx = target.x - shot->point[0], dy = target.y - shot->point[1], dz = target.z - shot->point[2];
        bot.yaw = std::atan2(dy, dx);
        bot.pitch = std::atan2(dz, std::hypot(dx, dy));
        switchGun(bot,bot.loadout.selectFor(distance));
        auto& gun = bot.loadout.held();
        if (elapsed_ < bot.nextShot || elapsed_ < bot.engagementPauseUntil || !gun.magazine || bot.reloadAt > 0.f)
            return true;
        --gun.magazine;
        ++bot.fireSequence;
        ++counters_.shots;
        bot.nextShot = elapsed_ + randomRange(random, .75f, 1.5f);
        bot.visibleFireUntil = elapsed_ + .23f;
        if (bot.shotsUntilPause <= 1) {
            bot.shotsUntilPause = std::uniform_int_distribution<unsigned>(2,4)(random);
            bot.engagementPauseUntil = elapsed_ + randomRange(random, 2.1f, 4.2f);
            if (!bot.rotatingToZone) {
                bot.coverUntil = bot.engagementPauseUntil;
                chooseCover(bot, map, here, target, random);
            }
        } else --bot.shotsUntilPause;
        const auto adaptive = difficulty.find(bot.target);
        const float erangelAccuracy = (std::max)(.17f, .55f - distance/17000.f);
        const float accuracy = adaptive == difficulty.end() ? erangelAccuracy :
            erangelAccuracy * adaptive->second.hitChanceAt(distance);
        if (randomRange(random, 0.f, 1.f) > accuracy) {
            bot.yaw += ffa::PeriverkaBotDifficulty::missYaw(std::hypot(dx,dy),40.f,randomRange(random,-1.f,1.f));
            return true;
        }
        const auto& origin = shot->point;
        const auto attack = 0x40000000u + ((bot.id - kFirstBot) << 16) + (bot.fireSequence & 0xffffu);
        shots_.push_back({bot.id,bot.target,gun.item,attack,makeImpact({origin[0],origin[1],origin[2]},target)});
        return true;
    }

    static ffa::ReportedImpact makeImpact(Position start, Position hit) {
        ffa::ReportedImpact impact;
        const float origin[]{start.x,start.y,start.z};
        const float point[]{hit.x,hit.y,hit.z};
        impact.distance = std::hypot(hit.x-start.x,hit.y-start.y,hit.z-start.z);
        const float distance = (std::max)(1.f,impact.distance);
        for (std::size_t axis = 0; axis < 3; ++axis) {
            impact.origin[axis] = origin[axis];
            impact.location[axis] = impact.point[axis] = point[axis];
            impact.direction[axis] = (point[axis]-origin[axis])/distance;
            impact.normal[axis] = -impact.direction[axis];
        }
        return impact;
    }

    void chooseCover(Bot& bot, const MapData& map, Position here, Position target, std::mt19937& random) const {
        const auto toward = direction(here, target);
        const float side = randomRange(random, 0.f, 1.f) > .5f ? 1.f : -1.f;
        bot.destination = here;
        std::optional<Position> fallback;
        for (float directionSign : {side,-side}) {
            for (float distance : {550.f, 850.f}) {
                auto point = Position{here.x - toward.y*distance*directionSign - toward.x*230.f,
                                      here.y + toward.x*distance*directionSign - toward.y*230.f, here.z};
                const auto floor = groundHeight(map,point.x, point.y);
                if (!floor || *floor < 70.f || std::abs(*floor + 88.f - here.z) > 180.f) continue;
                point.z = *floor + 88.f;
                if (!terrain_.clearsBuildings(here,point) ||
                    !terrain_.clearsObstacles(here,point,34.f) ||
                    !clearsStaticStructures(here,point,34.f)) continue;
                auto eye = point;
                eye.z += 52.f;
                if (!visible(map, target, eye)) {
                    bot.destination = point;
                    return;
                }
                if (!fallback) fallback = point;
            }
        }
        if (fallback) bot.destination = *fallback;
    }

    void switchGun(Bot& bot, BotLoadout::Slot slot) const {
        if (bot.loadout.active == slot) return;
        bot.loadout.active = slot;
        bot.reloadAt = 0.f;
        bot.visibleFireUntil = 0.f;
        bot.nextShot = (std::max)(bot.nextShot,elapsed_+.45f);
    }

    void finishReload(Bot& bot, float now) {
        auto& kit = bot.loadout;
        if (!bot.target && !bot.reloadAt) {
            // Chamber newly looted guns between encounters, including the back slot.
            for (auto slot : {kit.active,BotLoadout::Close,BotLoadout::Long,BotLoadout::Sidearm}) {
                const auto& gun = kit.guns[slot];
                const auto* spec = training::rifle(gun.item);
                if (spec && gun.magazine == 0 && kit.reserveFor(spec->ammoId) > 0) {
                    switchGun(bot,slot);
                    break;
                }
            }
        }
        auto& gun = kit.held();
        const auto* weapon = training::rifle(gun.item);
        if (!weapon) return;
        if (bot.reloadAt > 0.f) {
            if (now < bot.reloadAt) return;
            const auto load = (std::min)(kit.reserveFor(weapon->ammoId),weapon->capacity-gun.magazine);
            gun.magazine += load;
            kit.ammunition[weapon->ammoId] -= load;
            bot.reloadAt = 0.f;
            ++counters_.reloads;
        }
        if (!gun.magazine && kit.reserveFor(weapon->ammoId) > 0) {
            bot.reloadAt = now + (std::max)(1.f, training::weaponReloadDuration(gun.item,false));
            ++bot.reloadSequence;
        }
    }

    void releaseLoot(Bot& bot) {
        const auto reservation = pursuedLoot_.find(bot.lootTarget);
        if (reservation != pursuedLoot_.end() && reservation->second == bot.id)
            pursuedLoot_.erase(reservation);
        bot.lootTarget = 0;
    }

    bool seekLoot(Bot& bot, BattleRoyaleRound& round, const MapData& map, Position here) {
        const auto needs = [&](const BattleRoyaleRound::Loot& loot) {
            return (loot.item == 601005 && bot.firstAidKits < 2) || bot.loadout.needs(loot);
        };
        const auto selected = round.loot().find(bot.lootTarget);
        if (selected == round.loot().end() || !needs(selected->second) ||
            !terrain_.clearsBuildings(here,selected->second.position) ||
            !terrain_.clearsObstacles(here,{selected->second.position.x,selected->second.position.y,here.z},34.f)) {
            releaseLoot(bot);
        }

        if (!bot.lootTarget) {
            const auto& held = bot.loadout.held();
            const auto* gun = training::rifle(held.item);
            const bool needsAmmo = gun && held.magazine == 0 && bot.loadout.reserveFor(gun->ammoId) == 0;
            const bool unarmed = !gun;
            const float searchRadius = unarmed || needsAmmo ? 12000.f : 5500.f;
            const auto low = area({here.x-searchRadius,here.y-searchRadius,here.z});
            const auto high = area({here.x+searchRadius,here.y+searchRadius,here.z});
            float best = searchRadius;
            unsigned bestPriority = 2;
            for (int x = low.first; x <= high.first; ++x) {
                for (int y = low.second; y <= high.second; ++y) {
                    const auto tile = lootByArea_.find({x,y});
                    if (tile == lootByArea_.end()) continue;
                    for (const auto id : tile->second) {
                        const auto found = round.loot().find(id);
                        if (found == round.loot().end() || pursuedLoot_.count(id) ||
                            (id == bot.blockedLoot && elapsed_ < bot.retryLootAt)) continue;
                        const auto& loot = found->second;
                        if (!needs(loot)) continue;
                        const unsigned priority = (unarmed && training::rifle(loot.item)) ||
                            (needsAmmo && loot.item == gun->ammoId) ? 0u : 1u;
                        const float distance = flatDistance(here,loot.position);
                        if (distance >= searchRadius || priority > bestPriority ||
                            (priority == bestPriority && distance >= best)) continue;
                        if (!terrain_.clearsBuildings(here,loot.position)) continue;
                        const auto floor = groundHeight(map,loot.position.x,loot.position.y);
                        if (!floor || *floor <= 0.f || !withinPickupHeight(*floor+kCapsuleHalfHeight,loot.position.z))
                            continue;
                        const Position lootStand{loot.position.x,loot.position.y,*floor+kCapsuleHalfHeight};
                        if (!terrain_.clearsObstacles(here,lootStand,34.f) ||
                            !clearsStaticStructures(here,lootStand,34.f)) continue;
                        bestPriority = priority;
                        best = distance;
                        bot.lootTarget = id;
                    }
                }
            }
        }
        if (!bot.lootTarget) return false;
        const auto id = bot.lootTarget;
        const auto& loot = round.loot().at(id);
        bot.destination = loot.position;
        pursuedLoot_[id] = bot.id;
        if (flatDistance(here,loot.position) > 185.f) return true;

        if (!round.claimLoot(bot.id,id,0,[&](const BattleRoyaleRound::Loot& item) {
            if (item.item == 601005) {
                bot.firstAidKits += item.quantity;
                return true;
            }
            if (!bot.loadout.collect(item)) return false;
            if (training::rifle(item.item)) ++counters_.gunsCollected;
            else if (item.item / 100000 == 3) ++counters_.ammunitionCollected;
            return true;
        })) {
            // We may still be above or below the marker at the edge of pickup range.
            if (flatDistance(here,loot.position) > 28.f) return true;
            bot.blockedLoot = id;
            bot.retryLootAt = elapsed_ + 8.f;
        }
        releaseLoot(bot);
        return true;
    }

    static bool withinPickupHeight(float capsule, float item) {
        const float below = capsule-item;
        return below >= -105.f && below <= 155.f;
    }

    bool updateAid(Bot& bot, BattleRoyaleRound& round, const BattleRoyaleRound::Player& player, bool fighting) {
        if (bot.healAt > 0.f) {
            if (fighting || elapsed_ < bot.threatUntil || bot.swimming) bot.healAt = 0.f;
            else if (elapsed_ >= bot.healAt) {
                --bot.firstAidKits;
                round.setHealth(bot.id,(std::max)(player.health,75.f));
                bot.healAt = 0.f;
            }
        } else if (bot.firstAidKits > 0 && !fighting && !bot.swimming &&
                   player.health > 0.f && player.health <= 55.f &&
                   elapsed_ >= bot.threatUntil && elapsed_ > bot.lastThreatAt + 3.f &&
                   flatDistance(player.position,bot.destination) < 450.f) {
            bot.healAt = elapsed_ + 6.f;
        }
        if (bot.healAt <= 0.f) return false;
        bot.velocity = {};
        bot.peek = 0;
        return true;
    }

    void think(Bot& bot, BattleRoyaleRound& round, const MapData& map, const Zone& zone,
               const BattleRoyaleRound::Player& player,
               std::mt19937& random, const HumanDifficulty& difficulty) {
        const auto here = player.position;
        bot.hadGroundContact = true;
        const float range = humanDistance(here);
        const bool activeNearby = range < 60000.f || bot.target;
        if (activeNearby) ++counters_.decisionsNear; else ++counters_.decisionsFar;
        const float delay = activeNearby ? .30f : range < 150000.f ? .70f : 1.6f;
        bot.nextDecision = elapsed_ + delay * randomRange(random,.8f,1.25f);
        const Position nextCenter{zone.next.x,zone.next.y,0.f};
        const float travel = (std::max)(0.f, flatDistance(here,nextCenter) - zone.next.radius*.96f);
        // Leave enough time to reach the upcoming circle at normal walking
        // speed. During a generous warning, use the current playable area.
        const auto& safe = zone.warning && zone.warningDuration - zone.warningElapsed > 30. + travel/340.f
            ? zone.current : zone.next;
        const Position center{safe.x,safe.y,0.f};
        const auto fromCenter = flatDistance(here,center);
        bool canFight = !bot.swimming;
        if (fromCenter > safe.radius*.96f) {
            bot.coverUntil = 0.f;
            bot.healAt = 0.f;
            const auto inward = direction(here,center);
            const float distance = fromCenter-safe.radius*.9f;
            const Position inside{here.x+inward.x*distance,here.y+inward.y*distance,here.z};
            if (!bot.rotatingToZone || flatDistance(here,bot.destination) < 900.f ||
                flatDistance(bot.destination,inside) > flatDistance(here,inside)+1500.f)
                bot.destination = zoneWaypoint(map,here,inside);
            bot.rotatingToZone = true;
            const float outsideBlue = flatDistance(here, {zone.current.x,zone.current.y,0.f}) - zone.current.radius;
            if (outsideBlue > 0.f && zone.damagePerSecond > 0.f) {
                const float damageAtCombatPace =
                    (outsideBlue / kZoneCombatSpeed + kZoneHealthReserveSeconds) * zone.damagePerSecond;
                canFight = canFight && player.health > damageAtCombatPace;
            }
        } else if (bot.rotatingToZone) {
            bot.rotatingToZone = false;
            bot.destination = here;
        }
        if (bot.swimming && !bot.rotatingToZone) bot.destination = bot.landing;
        if (canFight && elapsed_ < bot.coverUntil) return;
        const auto lastTarget = bot.target;
        const bool canShoot = hasLoadedWeapon(bot);
        bot.target = canShoot && canFight ? chooseTarget(bot, round, map, here) : 0;
        if (bot.target != lastTarget) {
            if (lastTarget && engagements_[lastTarget] > 0) --engagements_[lastTarget];
            if (bot.target) {
                ++engagements_[bot.target];
                bot.nextShot = elapsed_ + randomRange(random,.65f,1.5f);
                const auto adaptive = difficulty.find(bot.target);
                if (adaptive != difficulty.end())
                    bot.nextShot += std::chrono::duration<float>(adaptive->second.reactionDelay).count();
                bot.shotsUntilPause = std::uniform_int_distribution<unsigned>(2,4)(random);
                if (!bot.rotatingToZone) bot.destination = here;
            }
        }
        if (bot.swimming || bot.rotatingToZone || bot.target) {
            releaseLoot(bot);
            return;
        }
        if (const auto* human = !unrestrictedCombat_ && canShoot ? round.player(bot.pursuingHuman) : nullptr) {
            releaseLoot(bot);
            bot.destination = human->position;
            return;
        }
        if (unrestrictedCombat_ && canShoot && seekEnemy(bot,round,map,here,safe)) {
            releaseLoot(bot);
            return;
        }
        if (seekLoot(bot,round,map,here)) return;
        if (!unrestrictedCombat_ && canShoot && readyToFindBot(bot) &&
            seekEnemy(bot, round, map, here, safe, earlyBotRanges_.pursuit)) return;
        if (flatDistance(bot.destination,here) > 350.f && bot.destination.x != safe.x) return;
        for (int sample = 0; sample < 4; ++sample) {
            const float angle = randomRange(random,-3.14159f,3.14159f);
            const float length = randomRange(random,2500.f,9000.f);
            Position candidate{here.x + length*std::cos(angle), here.y + length*std::sin(angle), here.z};
            const auto floor = groundHeight(map,candidate.x,candidate.y);
            if (!floor || *floor <= 70.f || flatDistance(center,candidate) > safe.radius) continue;
            candidate.z = *floor + kCapsuleHalfHeight;
            if (terrain_.clearsBuildings(here,candidate) &&
                terrain_.clearsObstacles(here,candidate,34.f) &&
                clearsStaticStructures(here,candidate,34.f)) {
                bot.destination = candidate;
                return;
            }
        }
    }

    bool seekEnemy(Bot& bot, const BattleRoyaleRound& round, const MapData& map,
                   Position here, const BattleRoyaleRound::Circle& safe,
                   float searchRange = std::numeric_limits<float>::infinity()) const {
        const BattleRoyaleRound::Player* closest = nullptr;
        float nearest = searchRange;
        for (const auto& [id, player] : round.players()) {
            if (id == bot.id || player.phase != Phase::Landed || inWater(id, player.position)) continue;
            if (isBotId(id) ? !readyToFindBot(bot) : !unrestrictedCombat_) continue;
            const float distance = flatDistance(here,player.position);
            if (distance >= nearest || flatDistance(player.position,{safe.x,safe.y,0.f}) > safe.radius)
                continue;
            closest = &player;
            nearest = distance;
        }
        if (!closest) return false;
        if (flatDistance(here,bot.destination) < 900.f ||
            flatDistance(bot.destination,closest->position) >= nearest)
            bot.destination = zoneWaypoint(map,here,closest->position);
        return true;
    }

    Position zoneWaypoint(const MapData& map, Position here, Position goal) const {
        const float distance = flatDistance(here,goal);
        const float heading = std::atan2(goal.y-here.y,goal.x-here.x);
        Position bestPoint = goal;
        float bestScore = 0.f;
        for (const float span : {8400.f,2800.f}) {
            const float step = (std::min)(distance,span);
            for (const float turn : {0.f,.48f,-.48f,.93f,-.93f,1.35f,-1.35f}) {
                const float yaw = heading+turn;
                const Position point{here.x+step*std::cos(yaw),here.y+step*std::sin(yaw),here.z};
                if (!terrain_.clearsBuildings(here,point) ||
                    !terrain_.clearsObstacles(here,point,34.f)) continue;
                int water = 0;
                bool passable = true;
                auto lastHeight = map.botGroundHeight(here.x,here.y).value_or(0.f);
                for (int index=1;index<=8;++index) {
                    const float fraction = static_cast<float>(index)/8.f;
                    const auto height = map.botGroundHeight(here.x+(point.x-here.x)*fraction,
                                                            here.y+(point.y-here.y)*fraction);
                    if (!height || std::abs(*height-lastHeight) > (std::max)(75.f,step*.14f)) {
                        passable = false;
                        break;
                    }
                    if (requiresSwimming(*height)) ++water;
                    lastHeight = *height;
                }
                if (!passable) continue;
                const float score = (distance-flatDistance(point,goal))/(1.f+.75f*water);
                if (score > bestScore) {
                    bestScore = score;
                    bestPoint = point;
                }
            }
            if (bestScore > step*.7f) break;
        }
        return bestPoint;
    }

    bool clearsOtherPlayers(Id self, const BattleRoyaleRound& round, Position here, Position step) const {
        constexpr float clearance = 96.f;
        // The spatial index is from the start of this tick. Include one maximum stride
        // when looking up cells; read each pawn's current authoritative position below.
        constexpr float lookup = clearance+105.f;
        const auto low = area({step.x-lookup,step.y-lookup,step.z});
        const auto high = area({step.x+lookup,step.y+lookup,step.z});
        for (int x=low.first; x<=high.first; ++x) {
            for (int y=low.second; y<=high.second; ++y) {
                const auto cell=combatants_.find({x,y});
                if (cell==combatants_.end()) continue;
                for (const auto id : cell->second) {
                    if (id==self) continue;
                    const auto* other=round.player(id);
                    if (!other || other->phase!=Phase::Landed || std::abs(other->position.z-step.z)>160.f) continue;
                    const float after=flatDistanceSquared(step,other->position);
                    if (after<clearance*clearance && after<=flatDistanceSquared(here,other->position)) return false;
                }
            }
        }
        return true;
    }

    static bool requiresSwimming(float floor) { return kClientWaterlineZ - floor > kSwimDepth; }

    bool inWater(Id id, Position position) const {
        if (const auto* actor = bot(id)) return actor->swimming;
        return position.z < kClientWaterlineZ - 62.f;
    }

    void moveOnGround(Bot& bot, BattleRoyaleRound& round, const MapData& map, Position here, float seconds, const Position* contactVelocity = nullptr) {
        const auto travel = contactVelocity ? direction(Position{},*contactVelocity) : direction(here,bot.destination);
        const float distance = contactVelocity ? 10000.f : flatDistance(here,bot.destination);
        const float speed = contactVelocity ? std::hypot(contactVelocity->x,contactVelocity->y) :
            bot.swimming ? 200.f : bot.rotatingToZone ? (bot.target ? kZoneCombatSpeed : 565.f) :
            bot.target ? 240.f : 420.f;
        const float stride = (std::min)(distance,speed*seconds);
        if (stride < 1.f) return;
        const float preferredSide = elapsed_ < bot.avoidanceUntil && bot.avoidanceSign != 0.f
            ? bot.avoidanceSign : ((bot.id & 1u) ? 1.f : -1.f);
        const std::array<std::pair<float,float>,13> angles{{
            {1.f,0.f},
            {.927f, .375f * preferredSide}, {.927f, -.375f * preferredSide},
            {.707f, .707f * preferredSide}, {.707f, -.707f * preferredSide},
            {.375f, .927f * preferredSide}, {.375f, -.927f * preferredSide},
            {0.f,   1.f   * preferredSide}, {0.f,   -1.f   * preferredSide},
            {-.423f,.906f * preferredSide}, {-.423f,-.906f * preferredSide},
            {-.788f,.616f * preferredSide}, {-.788f,-.616f * preferredSide}
        }};
        const bool startedInBuilding = !terrain_.clearsBuildings(here, here);
        const bool startedInObstacle = !terrain_.clearsObstacles(here, here, 34.f);
        const bool startedInStructure = !clearsStaticStructures(here, here, 34.f);
        for (std::size_t idx = 0; idx < angles.size(); ++idx) {
            const auto [cosine, sine] = angles[idx];
            const float dx = stride*(travel.x*cosine - travel.y*sine);
            const float dy = stride*(travel.y*cosine + travel.x*sine);
            struct Step { Position position; bool swimming; };
            const auto contact = [&](float fraction) -> std::optional<Step> {
                Position point{here.x+dx*fraction,here.y+dy*fraction,here.z};
                const auto ground = groundHeight(map,point.x,point.y);
                if (!ground) return {};
                const bool swimming = requiresSwimming(*ground);
                if (swimming && !bot.swimming && !bot.rotatingToZone) return {};
                point.z = swimming ? kSwimCapsuleZ : *ground + kCapsuleHalfHeight;
                return Step{point, swimming};
            };
            auto step = contact(1.f);
            if (!step) continue;
            if (!bot.swimming && !step->swimming) {
                const auto halfway = contact(.5f);
                constexpr float maxGrade = 1.2f;
                constexpr float maxStepHeight = 42.f;
                const float allowed = (std::max)(maxStepHeight,stride*.5f*maxGrade);
                if (!halfway || halfway->swimming || std::abs(halfway->position.z-here.z) > allowed ||
                    std::abs(step->position.z-halfway->position.z) > allowed) continue;
                const float surfaceDistance = std::hypot(stride,step->position.z-here.z);
                if (surfaceDistance > stride+4.f) step = contact(stride/surfaceDistance);
                if (!step) continue;
            } else if (std::abs(step->position.z-here.z) > 160.f) continue;

            if (!startedInBuilding && !terrain_.clearsBuildings(here, step->position)) continue;
            if (!startedInObstacle) {
                if (!terrain_.clearsObstacles(here, step->position, 34.f)) continue;
            } else if (!terrain_.clearsObstacles(step->position, step->position, 22.f)) continue;
            if (!startedInStructure) {
                if (!clearsStaticStructures(here, step->position, 34.f)) continue;
            } else if (!clearsStaticStructures(step->position, step->position, 28.f)) continue;
            if (!clearsOtherPlayers(bot.id,round,here,step->position)) continue;

            if (idx > 0 && sine != 0.f) {
                bot.avoidanceSign = sine > 0.f ? 1.f : -1.f;
                bot.avoidanceUntil = elapsed_ + 2.5f;
            }
            if (round.setGroundPosition(bot.id,step->position)) bot.swimming = step->swimming;
            return;
        }
        bot.avoidanceSign = -preferredSide;
        bot.avoidanceUntil = elapsed_ + 2.5f;
        if (bot.lootTarget) {
            bot.blockedLoot = bot.lootTarget;
            bot.retryLootAt = elapsed_ + 8.f;
            releaseLoot(bot);
        }
        bot.destination = here;
    }

    static constexpr float kCapsuleHalfHeight=88.f;

    std::optional<float> groundHeight(const MapData& map,float x,float y) const {
        auto floor=map.botGroundHeight(x,y);
        if (!floor || requiresSwimming(*floor) || !walkableStructures_) return floor;
        if (const auto surface=walkableStructures_->walkableSurface(x,y,*floor-10.f,*floor+80.f))
            floor=(std::max)(*floor,*surface);
        return floor;
    }

    BotTerrain terrain_;
    const BotTerrain* walkableStructures_ = nullptr;
    std::vector<Bot> bots_;
    std::vector<LandingPlan> dropSites_;
    std::map<Area,std::vector<std::uint32_t>> lootByArea_;
    std::map<std::uint32_t,Id> pursuedLoot_;
    std::map<Area,std::vector<Id>> combatants_;
    std::vector<CombatAnchor> humanCombatPositions_;
    std::map<Id,float> playerLandings_;
    std::map<Id,float> nextHumanPursuit_;
    std::map<Id,unsigned> engagements_;
    std::vector<Shot> shots_;
    std::vector<Shot> preparationShots_;
    Counters counters_;
    Position routeStart_{};
    Position routeHeading_{};
    float elapsed_ = 0.f;
    float elapsedStep_ = 0.f;
    float openingEnds_ = 0.f;
    float preparationElapsed_ = 0.f;
    bool started_ = false;
    bool terrainReady_ = false;
    bool unrestrictedCombat_ = false;
    EngagementRanges earlyBotRanges_ = kEarlyBotRanges.front();
};

}

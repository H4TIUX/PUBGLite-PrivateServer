#include "../core/PlayerWatch.h"
#include "game/BattleRoyaleRound.h"
#include "game/ErangelBotPopulation.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <stdexcept>
#include <utility>

namespace ogbg::game {

namespace {
float blend(float start, float end, double fraction) {
    return static_cast<float>(start + (end - static_cast<double>(start)) * fraction);
}

bool positive(double value) {
    return std::isfinite(value) && value > 0;
}

bool validCircle(BattleRoyaleRound::Circle circle) {
    return std::isfinite(circle.x) && std::isfinite(circle.y) &&
           std::isfinite(circle.radius) && circle.radius >= 0;
}
}

BattleRoyaleRound::BattleRoyaleRound(Rules rules) : rules_(std::move(rules)) {
    if (!finite(rules_.flightStart) || !finite(rules_.flightEnd) ||
        !positive(rules_.flightSeconds) || !rules_.minimumPlayers ||
        !std::isfinite(rules_.manualJumpFraction) || rules_.manualJumpFraction < 0 ||
        !positive(rules_.forcedJumpFraction) || rules_.forcedJumpFraction > 1 ||
        rules_.manualJumpFraction >= rules_.forcedJumpFraction ||
        !positive(rules_.freeFallSpeed) || !positive(rules_.parachuteSpeed) ||
        !positive(rules_.steeringSpeed) || !positive(rules_.automaticParachuteHeight) ||
        !positive(rules_.reinforcementInterval) || rules_.maximumPlayers < rules_.minimumPlayers ||
        !validCircle(rules_.initialCircle)) {
        throw std::invalid_argument("Invalid battle royale rules");
    }

    std::random_device random;
    const auto upper = static_cast<unsigned>(random());
    const auto lower = static_cast<unsigned>(random());
    char id[24];
    std::snprintf(id, sizeof(id), "Battle-%08X%08X", upper, lower);
    battleId_ = id;

    auto previous = rules_.initialCircle;
    for (const auto& stage : rules_.circleStages) {
        if (!validCircle(stage.target) || !std::isfinite(stage.holdSeconds) || stage.holdSeconds < 0 ||
            !positive(stage.shrinkSeconds) || !std::isfinite(stage.damagePerSecond) || stage.damagePerSecond < 0 ||
            std::hypot(stage.target.x - previous.x, stage.target.y - previous.y) +
                stage.target.radius > previous.radius) {
            throw std::invalid_argument("Invalid safe-circle progression");
        }
        previous = stage.target;
    }
    if (rules_.lateJoinThroughWave) {
        lateJoinClosesAt_ = rules_.circleStages.empty() ? std::numeric_limits<double>::infinity() : rules_.flightSeconds;
        const auto phases = (std::min)(rules_.lateJoinThroughWave, rules_.circleStages.size());
        for (std::size_t i = 0; i < phases; ++i) {
            const auto& stage = rules_.circleStages[i];
            lateJoinClosesAt_ += stage.holdSeconds + stage.shrinkSeconds;
        }
    }
}

bool BattleRoyaleRound::finite(Position p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

bool BattleRoyaleRound::join(PlayerId id) {
    if (!id || phase_ != Phase::Waiting || players_.size() >= rules_.maximumPlayers) return false;
    return players_.emplace(id, Player{PlayerPhase::Aboard, rules_.flightStart}).second;
}

bool BattleRoyaleRound::enableReturn(PlayerId id) {
    const auto found = players_.find(id);
    if (found == players_.end() || found->second.returned) return false;
    found->second.mayReturn = true;
    return true;
}

bool BattleRoyaleRound::lateJoinAvailable() const {
    return lateJoinAvailableAfter(0.);
}

bool BattleRoyaleRound::lateJoinAvailableAfter(double startupSeconds) const {
    return (phase_ == Phase::Flight || phase_ == Phase::Playing) &&
        elapsed_ + startupSeconds < lateJoinClosesAt_;
}

bool BattleRoyaleRound::canQueueReinforcement(PlayerId id, bool returning, std::optional<PlayerId> replacement) const {
    if (!id || !lateJoinAvailable()) return false;
    if (replacement) {
        const auto* seat = player(*replacement);
        if (*replacement == id || !seat || seat->phase == PlayerPhase::Eliminated) return false;
    } else if (aliveCount() >= rules_.maximumPlayers) return false;
    const auto found = players_.find(id);
    if (!returning) return found == players_.end();
    return found != players_.end() && found->second.phase == PlayerPhase::Eliminated &&
        found->second.mayReturn && !found->second.returned;
}

bool BattleRoyaleRound::queueReinforcement(PlayerId id, bool returning, std::optional<PlayerId> replacement) {
    if (!canQueueReinforcement(id,returning,replacement)) return false;
    Player pending{PlayerPhase::WaitingForReinforcement,rules_.flightStart};
    pending.reinforcement = true;
    pending.mayReturn = true;
    pending.returned = returning;
    players_.insert_or_assign(id,pending);
    if (replacement) players_.erase(*replacement);
    if (nextReinforcement_ <= elapsed_) {
        const double interval = rules_.reinforcementInterval;
        const double planeAvailableAt = reinforcementFlight_ ? reinforcementFlight_->endTime : rules_.flightSeconds;
        const double nextCycle = std::floor(elapsed_ / interval) + 1;
        nextReinforcement_ = (std::max)(nextCycle, std::ceil(planeAvailableAt / interval)) * interval;

        // Extend the last full cycle to the closing boundary to avoid a short extra flight.
        if (lateJoinClosesAt_ - nextReinforcement_ < interval)
            nextReinforcement_ = lateJoinClosesAt_;
    }
    return true;
}

int BattleRoyaleRound::reinforcementCountdown() const {
    return nextReinforcement_ > elapsed_ ? static_cast<int>(std::ceil(nextReinforcement_ - elapsed_)) : 0;
}

std::optional<BattleRoyaleRound::ReinforcementFlight> BattleRoyaleRound::plannedReinforcementFlight() const {
    if (nextReinforcement_ <= elapsed_) return std::nullopt;
    return reinforcementRoute(nextReinforcement_);
}

bool BattleRoyaleRound::leave(PlayerId id) {
    if (phase_ == Phase::Waiting) return players_.erase(id) != 0;
    const auto found = players_.find(id);
    if (found != players_.end() && found->second.phase != PlayerPhase::Eliminated)
        found->second.mayReturn = false;
    return eliminate(id);
}

bool BattleRoyaleRound::start() {
    if (phase_ != Phase::Waiting || players_.size() < rules_.minimumPlayers) return false;
    startingPlayerCount_ = players_.size();
    phase_ = Phase::Flight;
    return true;
}

const BattleRoyaleRound::Player* BattleRoyaleRound::player(PlayerId id) const {
    const auto found = players_.find(id);
    return found == players_.end() ? nullptr : &found->second;
}

std::size_t BattleRoyaleRound::aliveCount() const {
    return std::count_if(players_.begin(), players_.end(), [](const auto& entry) {
        return entry.second.phase != PlayerPhase::Eliminated;
    });
}

std::size_t BattleRoyaleRound::aboardCount() const {
    if (phase_ != Phase::Flight && !reinforcementFlight_) return 0;
    return std::count_if(players_.begin(), players_.end(), [](const auto& entry) {
        return entry.second.phase == PlayerPhase::Aboard;
    });
}

BattleRoyaleRound::Position BattleRoyaleRound::aircraftPosition() const {
    return flightPosition((std::min)(elapsed_ / rules_.flightSeconds, 1.0));
}

BattleRoyaleRound::Position BattleRoyaleRound::manualJumpPosition() const {
    return flightPosition(rules_.manualJumpFraction);
}

BattleRoyaleRound::Position BattleRoyaleRound::forcedJumpPosition() const {
    return flightPosition(rules_.forcedJumpFraction);
}

BattleRoyaleRound::Position BattleRoyaleRound::flightPosition(double progress) const {
    return {blend(rules_.flightStart.x, rules_.flightEnd.x, progress),
            blend(rules_.flightStart.y, rules_.flightEnd.y, progress),
            blend(rules_.flightStart.z, rules_.flightEnd.z, progress)};
}

bool BattleRoyaleRound::jump(PlayerId id) {
    const auto found = players_.find(id);
    if (found == players_.end() || found->second.phase != PlayerPhase::Aboard) return false;
    if (found->second.reinforcement) {
        if (!reinforcementFlight_ || elapsed_ >= reinforcementFlight_->endTime) return false;
        found->second.position = reinforcementFlight_->position;
    } else {
        if (phase_ != Phase::Flight || elapsed_ < rules_.manualJumpFraction * rules_.flightSeconds ||
            elapsed_ >= rules_.forcedJumpFraction * rules_.flightSeconds) return false;
        found->second.position = aircraftPosition();
    }
    found->second.phase = PlayerPhase::Falling;
    return true;
}

BattleRoyaleRound::Player* BattleRoyaleRound::airbornePlayer(PlayerId id) {
    const auto found = players_.find(id);
    if (found == players_.end()) return nullptr;
    auto& player = found->second;
    return player.phase == PlayerPhase::Falling || player.phase == PlayerPhase::Parachuting ? &player : nullptr;
}

bool BattleRoyaleRound::deployParachute(PlayerId id) {
    auto* player = airbornePlayer(id);
    if (!player || player->phase != PlayerPhase::Falling) return false;
    player->phase = PlayerPhase::Parachuting;
    return true;
}

bool BattleRoyaleRound::steer(PlayerId id, float x, float y) {
    auto* player = airbornePlayer(id);
    if (!player || !std::isfinite(x) || !std::isfinite(y)) return false;
    const double length = (std::max)(1.0, std::hypot(static_cast<double>(x), static_cast<double>(y)));
    player->steerX = static_cast<float>(x / length);
    player->steerY = static_cast<float>(y / length);
    return true;
}

bool BattleRoyaleRound::updateAirbornePosition(PlayerId id, Position position, float seconds, bool groundContact) {
    auto* player = airbornePlayer(id);
    if (!player || !finite(position) || !positive(seconds) || seconds > kAirborneSampleWindow) return false;
    const auto previous = player->position;
    const auto horizontal = std::hypot(position.x - previous.x, position.y - previous.y);
    const auto vertical = previous.z - position.z;
    const float horizontalLimit = rules_.steeringSpeed * seconds + 800.f;
    // The client can continue its freefall velocity during the deployment
    // animation. Use the airborne speed limit until contact is confirmed.
    const float descentLimit = rules_.freeFallSpeed * seconds + 1200.f;
    if (horizontal > horizontalLimit || vertical < -200.f || vertical > descentLimit) return false;
    if (groundContact && player->phase != PlayerPhase::Parachuting) return false;
    player->position = position;
    if (groundContact) player->phase = PlayerPhase::Landed;
    return true;
}

bool BattleRoyaleRound::simulateAirbornePlayer(PlayerId id, float seconds, const GroundHeight& groundHeight) {
    auto* player = airbornePlayer(id);
    if (!player || !positive(seconds) || seconds > 0.25f || !groundHeight) return false;
    advancePlayer(*player, seconds, groundHeight);
    return true;
}

bool BattleRoyaleRound::setGroundPosition(PlayerId id, Position position) {
    const auto found = players_.find(id);
    if (phase_ == Phase::Finished || found == players_.end() ||
        found->second.phase != PlayerPhase::Landed || !finite(position)) return false;
    found->second.position = position;
    return true;
}

bool BattleRoyaleRound::setHealth(PlayerId id, float health) {
    if (!std::isfinite(health) || health < 0.f || health > 100.f) return false;
    if (health == 0.f) return eliminate(id);
    const auto found = players_.find(id);
    if (phase_ == Phase::Finished || found == players_.end() ||
        found->second.phase != PlayerPhase::Landed) return false;
    found->second.health = health;
    return true;
}

bool BattleRoyaleRound::syncPawnHealth(PlayerId id, float health) {
    const auto* current = player(id);
    if (!current || current->phase != PlayerPhase::Landed || !std::isfinite(health) ||
        health < 0.f || health > 100.f) return false;
    // The pawn already includes item use and weapon damage. Zone damage is
    // delivered in batches, so only its unacknowledged portion is still owed.
    const float effective = (std::max)(0.f, health - current->pendingZoneDamage);
    return effective == 0.f ? eliminate(id, health > 0.f) : setHealth(id, effective);
}

void BattleRoyaleRound::acknowledgeZoneDamage(PlayerId id) {
    const auto it = players_.find(id);
    if (it != players_.end()) it->second.pendingZoneDamage = 0.f;
}

bool BattleRoyaleRound::eliminate(PlayerId id, bool byZone) {
    const auto found = players_.find(id);
    if (phase_ == Phase::Waiting || phase_ == Phase::Finished || found == players_.end() ||
        found->second.phase == PlayerPhase::Eliminated) return false;
    // An eliminated participant cannot become the winner merely because it
    // was processed last in a simultaneous damage batch.
    found->second.rank = static_cast<int>(damageBatchDepth_ ? (std::max)(std::size_t(2), aliveCount()) : aliveCount());
    found->second.survivalSeconds = static_cast<float>(elapsed_);
    found->second.health = 0;
    found->second.phase = PlayerPhase::Eliminated;
    eliminations_.push_back({id, byZone});
    if(!erangel::BotPopulation::isBotId(id)) watch::emit("death",watch::Fields().integer("id",id).num("rank",found->second.rank).num("round_seconds",elapsed_).boolean("zone",byZone).str("source","round_authority"));
    updateWinner();
    return true;
}

bool BattleRoyaleRound::addLoot(Loot loot) {
    if (phase_ != Phase::Waiting || !loot.instance || loot.item <= 0 ||
        loot.quantity <= 0 || !finite(loot.position)) return false;
    return loot_.emplace(loot.instance, loot).second;
}

bool BattleRoyaleRound::dropLoot(PlayerId id, Loot loot) {
    const auto* holder = player(id);
    if (phase_ == Phase::Finished || !holder || holder->phase != PlayerPhase::Landed ||
        !loot.instance || loot.item <= 0 || loot.quantity <= 0 || !finite(loot.position)) return false;
    const auto& origin = holder->position;
    if (std::hypot(origin.x - loot.position.x, origin.y - loot.position.y, origin.z - loot.position.z) > 480.f)
        return false;
    return loot_.emplace(loot.instance, loot).second;
}
std::optional<BattleRoyaleRound::Loot> BattleRoyaleRound::collectLoot(PlayerId id, std::uint32_t instance) {
    std::optional<Loot> collected;
    if (!claimLoot(id, instance, 0, [&](const Loot& loot) {
        collected = loot;
        return true;
    })) return std::nullopt;
    return collected;
}

bool BattleRoyaleRound::withinPickupReach(const Position& pawn, const Position& item) {
    const float belowPawn = pawn.z - item.z;
    return belowPawn <= 155.f && belowPawn >= -105.f &&
        std::hypot(pawn.x - item.x, pawn.y - item.y) <= 250.f;
}

bool BattleRoyaleRound::claimLoot(PlayerId id, std::uint32_t instance, int quantity,
                                 const std::function<bool(const Loot&)>& grant) {
    const auto* collector = player(id);
    const auto entry = loot_.find(instance);
    if (phase_ == Phase::Finished || !collector || collector->phase != PlayerPhase::Landed ||
        entry == loot_.end() || quantity < 0 || !grant) return false;
    auto loot = entry->second;
    const auto position = collector->position;
    if (!withinPickupReach(position, loot.position)) return false;
    if (quantity > loot.quantity) return false;
    if (quantity) loot.quantity = quantity;
    if (!grant(loot)) return false;
    entry->second.quantity -= loot.quantity;
    if (entry->second.quantity == 0) loot_.erase(entry);
    return true;
}

BattleRoyaleRound::ZoneState BattleRoyaleRound::zone() const {
    return zoneAt(elapsed_);
}

BattleRoyaleRound::ZoneState BattleRoyaleRound::zoneAt(double elapsed) const {
    auto circle = rules_.initialCircle;
    ZoneState result{circle, circle, circle};
    if (elapsed < rules_.flightSeconds) return result;
    double time = elapsed - rules_.flightSeconds;
    for (const auto& stage : rules_.circleStages) {
        result.previous = circle;
        result.current = circle;
        result.next = stage.target;
        ++result.wave;
        result.warningDuration = stage.holdSeconds;
        result.warningElapsed = (std::min)(time, stage.holdSeconds);
        result.releaseDuration = stage.shrinkSeconds;
        if (time < stage.holdSeconds) {
            result.warning = true;
            return result;
        }
        time -= stage.holdSeconds;
        result.damagePerSecond = stage.damagePerSecond;
        if (time < stage.shrinkSeconds) {
            const double fraction = time / stage.shrinkSeconds;
            result.current = {blend(circle.x, stage.target.x, fraction),
                              blend(circle.y, stage.target.y, fraction),
                              blend(circle.radius, stage.target.radius, fraction)};
            result.releaseElapsed = time;
            result.releasing = true;
            return result;
        }
        time -= stage.shrinkSeconds;
        circle = stage.target;
    }
    result.current = circle;
    result.releaseElapsed = result.releaseDuration;
    result.complete = !rules_.circleStages.empty();
    return result;
}

BattleRoyaleRound::Circle BattleRoyaleRound::safeCircle() const {
    return zone().current;
}

void BattleRoyaleRound::advancePlayer(Player& player, float seconds, const GroundHeight& groundHeight) {
    if (player.phase == PlayerPhase::Aboard) {
        if (!player.reinforcement) player.position = aircraftPosition();
        return;
    }
    if (player.phase != PlayerPhase::Falling && player.phase != PlayerPhase::Parachuting) return;

    const float x = player.position.x + player.steerX * rules_.steeringSpeed * seconds;
    const float y = player.position.y + player.steerY * rules_.steeringSpeed * seconds;
    if (!std::isfinite(x) || !std::isfinite(y)) return;
    const auto floor = groundHeight(x, y);
    // Keep the last known position when the terrain provider cannot resolve a tile.
    if (!floor || !std::isfinite(*floor)) return;
    float z = player.position.z;
    if (player.phase == PlayerPhase::Falling) {
        const float untilParachute = (std::max)(0.f, z - *floor - rules_.automaticParachuteHeight) /
                                     rules_.freeFallSpeed;
        const float freeFall = (std::min)(seconds, untilParachute);
        z -= freeFall * rules_.freeFallSpeed;
        seconds -= freeFall;
        if (untilParachute <= freeFall) player.phase = PlayerPhase::Parachuting;
    }
    if (player.phase == PlayerPhase::Parachuting) z -= seconds * rules_.parachuteSpeed;
    if (z <= *floor) {
        z = *floor;
        player.phase = PlayerPhase::Landed;
    }
    player.position = {x, y, z};
}

void BattleRoyaleRound::advance(double seconds, const GroundHeight& groundHeight) {
    constexpr double maximumCatchUpSeconds = 3600;
    if ((phase_ != Phase::Flight && phase_ != Phase::Playing) || !positive(seconds) ||
        seconds > maximumCatchUpSeconds || !groundHeight) return;
    const auto forcedJumpTime = rules_.flightSeconds * rules_.forcedJumpFraction;
    while (seconds > 0 && phase_ != Phase::Finished) {
        const double previousElapsed = elapsed_;
        double step = (std::min)(seconds, 0.25);
        if (phase_ == Phase::Flight) step = (std::min)(step, rules_.flightSeconds - elapsed_);
        if (phase_ == Phase::Flight && elapsed_ < forcedJumpTime)
            step = (std::min)(step, forcedJumpTime - elapsed_);
        if (nextReinforcement_>elapsed_) step=(std::min)(step,nextReinforcement_-elapsed_);
        const auto currentZone = zone();
        const bool safeAreaClosed = currentZone.complete && currentZone.current.radius == 0.f &&
                                    currentZone.damagePerSecond > 0.f;
        std::size_t remaining = currentZone.damagePerSecond > 0.f ? aliveCount() : 0;
        elapsed_ += step;
        for (auto& [id, player] : players_) {
            if (player.phase == PlayerPhase::Landed && currentZone.damagePerSecond > 0.f &&
                (remaining > 1 || players_.size() == 1) &&
                (safeAreaClosed || std::hypot(player.position.x - currentZone.current.x,
                                             player.position.y - currentZone.current.y) > currentZone.current.radius)) {
                const float before = player.health;
                player.health = (std::max)(0.f, before - static_cast<float>(step) * currentZone.damagePerSecond);
                player.pendingZoneDamage += before - player.health;
                if (player.health == 0) {
                    player.rank = static_cast<int>(remaining--);
                    player.survivalSeconds = static_cast<float>(elapsed_);
                    player.phase = PlayerPhase::Eliminated;
                    eliminations_.push_back({id, true, before - player.health});
                    if(!erangel::BotPopulation::isBotId(id)) watch::emit("death",watch::Fields().integer("id",id).num("rank",player.rank).num("round_seconds",elapsed_).boolean("zone",true).str("source","round_authority"));
                }
            }
            advancePlayer(player, static_cast<float>(step), groundHeight);
        }
        if (phase_ == Phase::Flight && elapsed_ >= forcedJumpTime && previousElapsed < forcedJumpTime) {
            const auto end = forcedJumpPosition();
            for (auto& [id, player] : players_) {
                if (player.phase != PlayerPhase::Aboard || player.reinforcement) continue;
                player.position = end;
                player.phase = PlayerPhase::Falling;
            }
        }
        if (phase_ == Phase::Flight && elapsed_ >= rules_.flightSeconds) phase_ = Phase::Playing;
        if (phase_ == Phase::Playing) advanceReinforcements();
        seconds -= step;
        updateWinner();
    }
}

void BattleRoyaleRound::advanceReinforcements() {
    if (reinforcementFlight_) {
        auto& flight = *reinforcementFlight_;
        const auto fraction = std::clamp((elapsed_-flight.departure)/(flight.endTime-flight.departure),0.,1.);
        flight.position = {blend(flight.start.x,flight.end.x,fraction),blend(flight.start.y,flight.end.y,fraction),flight.start.z};
        for (auto& [id, player] : players_) {
            if (!player.reinforcement || player.phase != PlayerPhase::Aboard) continue;
            player.position = flight.position;
            if (fraction == 1.) player.phase = PlayerPhase::Falling;
        }
        if (fraction < 1.) return;
        reinforcementFlight_.reset();
    }
    if (!nextReinforcement_ || elapsed_ < nextReinforcement_) return;
    const auto departure = std::exchange(nextReinforcement_, 0.);
    const auto pending = [](const auto& entry) { return entry.second.phase == PlayerPhase::WaitingForReinforcement; };
    if (std::none_of(players_.begin(),players_.end(),pending)) return;

    reinforcementFlight_ = reinforcementRoute(departure);
    for (auto& [id, player] : players_) if (player.phase == PlayerPhase::WaitingForReinforcement) {
        player.phase = PlayerPhase::Aboard;
        player.position = reinforcementFlight_->start;
    }
}

BattleRoyaleRound::ReinforcementFlight BattleRoyaleRound::reinforcementRoute(double departure) const {
    // Use the same circle in the preview and when the scheduled flight leaves.
    const auto activeZone = zoneAt(departure);
    // The last flight departs on the closing boundary. At that instant the
    // next circle has already advanced to the following phase.
    const auto circle = departure >= lateJoinClosesAt_ ? activeZone.current : activeZone.next;
    const float altitude = rules_.flightStart.z;
    const double dx = static_cast<double>(rules_.flightEnd.x) - rules_.flightStart.x;
    const double dy = static_cast<double>(rules_.flightEnd.y) - rules_.flightStart.y;
    const double routeLength = std::hypot(dx, dy);
    const double scale = routeLength > 0. ? circle.radius / routeLength : 0.;
    const float x = routeLength > 0. ? static_cast<float>(dx * scale) : circle.radius;
    const float y = static_cast<float>(dy * scale);
    const Position start{circle.x - x, circle.y - y, altitude};
    const Position end{circle.x + x, circle.y + y, altitude};
    constexpr double minimumJumpWindowSeconds = 35.;
    const double cruiseSpeed = routeLength / rules_.flightSeconds;
    const double cruiseDuration = cruiseSpeed > 0. ? 2. * circle.radius / cruiseSpeed : 0.;
    // Short runs slow down to give players time to jump. The plane is available
    // again by the next configured cycle, even when the interval is customized.
    const double duration = (std::min)(rules_.reinforcementInterval,
                                      (std::max)(minimumJumpWindowSeconds, cruiseDuration));
    return ReinforcementFlight{start,end,start,
        {(end.x-start.x)/static_cast<float>(duration),(end.y-start.y)/static_cast<float>(duration),0.f},
        departure,departure+duration};
}

std::vector<BattleRoyaleRound::Elimination> BattleRoyaleRound::takeEliminations() {
    std::vector<Elimination> events;
    events.swap(eliminations_);
    return events;
}

void BattleRoyaleRound::updateWinner() {
    if (damageBatchDepth_) { damageBatchWinnerPending_ = true; return; }
    std::optional<PlayerId> survivor;
    for (const auto& [id, player] : players_) {
        if (player.phase == PlayerPhase::Eliminated) continue;
        if (survivor) return;
        survivor = id;
    }
    if (players_.size() == 1 && survivor && !zone().complete) return;
    winner_ = survivor;
    if (survivor) {
        auto& player = players_.at(*survivor);
        player.rank = 1;
        player.survivalSeconds = static_cast<float>(elapsed_);
    }
    phase_ = Phase::Finished;
}

}

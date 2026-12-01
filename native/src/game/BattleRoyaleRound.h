#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "game/TrainingStaticCollision.h"

namespace ogbg::game {

class BattleRoyaleRound {
public:
    using Position = training::collision::Vec3;
    using PlayerId = std::uint32_t;
    using GroundHeight = std::function<std::optional<float>(float, float)>;
    class SimultaneousDamage {
        BattleRoyaleRound& round_;
    public:
        explicit SimultaneousDamage(BattleRoyaleRound& round) : round_(round) { ++round_.damageBatchDepth_; }
        SimultaneousDamage(const SimultaneousDamage&) = delete;
        SimultaneousDamage& operator=(const SimultaneousDamage&) = delete;
        ~SimultaneousDamage() {
            if (--round_.damageBatchDepth_ == 0 && round_.damageBatchWinnerPending_) {
                round_.damageBatchWinnerPending_ = false;
                round_.updateWinner();
            }
        }
    };
    SimultaneousDamage simultaneousDamage() { return SimultaneousDamage(*this); }
    static constexpr float kAirborneSampleWindow = 60.f;

    enum class Phase { Waiting, Flight, Playing, Finished };
    enum class PlayerPhase { Aboard, Falling, Parachuting, Landed, Eliminated, WaitingForReinforcement };

    struct Circle {
        float x = 0;
        float y = 0;
        float radius = 0;
    };

    struct CircleStage {
        Circle target;
        double holdSeconds;
        double shrinkSeconds;
        float damagePerSecond;
    };

    struct ZoneState {
        Circle current;
        Circle previous;
        Circle next;
        std::size_t wave = 0;
        double warningElapsed = 0;
        double warningDuration = 0;
        double releaseElapsed = 0;
        double releaseDuration = 0;
        float damagePerSecond = 0;
        bool warning = false;
        bool releasing = false;
        bool complete = false;
    };

    struct Rules {
        Position flightStart;
        Position flightEnd;
        double flightSeconds = 45;
        double manualJumpFraction = 0;
        double forcedJumpFraction = 1;
        std::size_t minimumPlayers = 2;
        float freeFallSpeed = 4600;
        float parachuteSpeed = 550;
        float steeringSpeed = 1050;
        float automaticParachuteHeight = 4800;
        Circle initialCircle;
        std::vector<CircleStage> circleStages;
        std::size_t lateJoinThroughWave = 0;
        std::size_t maximumPlayers = 100;
        double reinforcementInterval = 120;
    };

    struct Loot {
        std::uint32_t instance;
        int item;
        int quantity;
        Position position;
        float durability = -1.f;
        int magazine = -1;
        int fireMode = -1;
        std::uint16_t yaw = 0;
    };

    struct Player {
        PlayerPhase phase = PlayerPhase::Aboard;
        Position position;
        float health = 100;
        float steerX = 0;
        float steerY = 0;
        int rank = 0;
        float survivalSeconds = 0.f;
        float pendingZoneDamage = 0.f;
        bool reinforcement = false;
        bool mayReturn = false;
        bool returned = false;

        bool descendingReinforcement() const {
            return reinforcement && (phase == PlayerPhase::Falling || phase == PlayerPhase::Parachuting);
        }
    };

    struct ReinforcementFlight {
        Position start, end, position, velocity;
        double departure, endTime;
    };

    explicit BattleRoyaleRound(Rules rules);

    bool join(PlayerId id);
    bool enableReturn(PlayerId id);
    bool canQueueReinforcement(PlayerId id, bool returning, std::optional<PlayerId> replacement = {}) const;
    bool queueReinforcement(PlayerId id, bool returning, std::optional<PlayerId> replacement = {});
    bool lateJoinAvailable() const;
    bool lateJoinAvailableAfter(double startupSeconds) const;
    int reinforcementCountdown() const;
    std::optional<ReinforcementFlight> plannedReinforcementFlight() const;
    const std::optional<ReinforcementFlight>& reinforcementFlight() const { return reinforcementFlight_; }
    bool leave(PlayerId id);
    bool start();
    bool jump(PlayerId id);
    bool deployParachute(PlayerId id);
    bool steer(PlayerId id, float x, float y);
    bool updateAirbornePosition(PlayerId id, Position position, float seconds, bool groundContact);
    bool simulateAirbornePlayer(PlayerId id, float seconds, const GroundHeight& groundHeight);
    bool setGroundPosition(PlayerId id, Position position);
    bool setHealth(PlayerId id, float health);
    bool syncPawnHealth(PlayerId id, float health);
    void acknowledgeZoneDamage(PlayerId id);
    bool eliminate(PlayerId id, bool byZone = false);
    bool addLoot(Loot loot);
    bool dropLoot(PlayerId id, Loot loot);
    std::optional<Loot> collectLoot(PlayerId id, std::uint32_t instance);
    static bool withinPickupReach(const Position& pawn, const Position& item);
    bool claimLoot(PlayerId id, std::uint32_t instance, int quantity,
                   const std::function<bool(const Loot&)>& grant);
    void advance(double seconds, const GroundHeight& groundHeight);
    struct Elimination { PlayerId id; bool byZone; float finalDamage = 0.f; };
    std::vector<Elimination> takeEliminations();

    Phase phase() const { return phase_; }
    double matchSeconds() const { return elapsed_; }
    double playingSeconds() const { return elapsed_ > rules_.flightSeconds ? elapsed_ - rules_.flightSeconds : 0.; }
    Position aircraftPosition() const;
    Position manualJumpPosition() const;
    Position forcedJumpPosition() const;
    Circle safeCircle() const;
    ZoneState zone() const;
    std::size_t playerCount() const { return players_.size(); }
    std::size_t startingPlayerCount() const { return startingPlayerCount_; }
    const std::map<PlayerId, Player>& players() const { return players_; }
    std::size_t aliveCount() const;
    std::size_t aboardCount() const;
    const std::map<std::uint32_t, Loot>& loot() const { return loot_; }
    const Player* player(PlayerId id) const;
    const std::string& battleId() const { return battleId_; }
    std::optional<PlayerId> winner() const { return winner_; }

private:
    unsigned damageBatchDepth_ = 0;
    bool damageBatchWinnerPending_ = false;
    static bool finite(Position position);
    Position flightPosition(double progress) const;
    Player* airbornePlayer(PlayerId id);
    void advancePlayer(Player& player, float seconds, const GroundHeight& groundHeight);
    void advanceReinforcements();
    ZoneState zoneAt(double elapsed) const;
    ReinforcementFlight reinforcementRoute(double departure) const;
    void updateWinner();

    Rules rules_;
    std::string battleId_;
    Phase phase_ = Phase::Waiting;
    double elapsed_ = 0;
    std::map<PlayerId, Player> players_;
    std::size_t startingPlayerCount_ = 0;
    std::map<std::uint32_t, Loot> loot_;
    std::vector<Elimination> eliminations_;
    std::optional<PlayerId> winner_;
    std::optional<ReinforcementFlight> reinforcementFlight_;
    double lateJoinClosesAt_ = 0;
    double nextReinforcement_ = 0;
};

}

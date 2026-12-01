#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace ogbg::game::ffa {

class PeriverkaBotDifficulty {
public:
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    using Millis = std::chrono::milliseconds;

    struct Settings {
        Millis reactionDelay;
        float hitChance;

        float hitChanceAt(float distance) const {
            if (hitChance == 1.f) return hitChance;
            return hitChance * std::clamp(1.08f - distance/12500.f, .62f, 1.f);
        }
    };

    static constexpr std::array<Settings,5> kLevels{{
        {Millis{650},.36f}, {Millis{430},.49f}, {Millis{250},.64f},
        {Millis{115},.81f}, {Millis{0},1.f}
    }};

    struct Measurements {
        std::size_t shots = 0;
        std::size_t reactions = 0;
        float accuracy = 0.f;
        Millis medianReaction{};
    };

    const Settings& settings() const { return kLevels[level_]; }
    std::size_t level() const { return level_; }

    void observeView(Time now, bool reliable, unsigned visibleBot, bool aimed = false) {
        const bool continuous = validView_ && now >= lastView_ && now - lastView_ <= Millis{180};
        if (!reliable || !continuous || visibleBot != opponent_) {
            opponent_ = reliable ? visibleBot : 0;
            encounteredAt_ = now;
            firstShot_ = continuous && opponent_ != 0;
        }
        validView_ = reliable;
        aimed_ = aimed;
        lastView_ = now;
    }

    bool observeFire(Time firedAt, std::uint64_t weapon, std::uint32_t attack) {
        while (!seen_.empty() && firedAt - seen_.front().when > std::chrono::seconds(5))
            seen_.pop_front();
        if (firedAt < lastFire_ || std::any_of(seen_.begin(),seen_.end(),[&](const Fire& fire) {
            return fire.weapon == weapon && fire.attack == attack;
        })) return false;
        seen_.push_back({firedAt,weapon,attack});
        if (seen_.size() > 128) seen_.pop_front();

        const bool preFiring = lastFire_ != Time{} && firedAt - lastFire_ < Millis{260};
        lastFire_ = firedAt;
        if (!validView_ || !opponent_ || !aimed_ || firedAt < encounteredAt_ ||
            firedAt < lastView_ - Millis{125} || firedAt > lastView_ + Millis{125}) return false;

        const auto reaction = std::chrono::duration_cast<Millis>(firedAt - encounteredAt_);
        const auto eligibleReaction = firstShot_ && !preFiring && reaction >= Millis{160} && reaction <= Millis{1700};
        firstShot_ = false;
        pending_.push_back({firedAt,weapon,attack,opponent_,eligibleReaction ? reaction : Millis{},false,false});
        if (pending_.size() > 128) pending_.pop_front();
        return true;
    }

    void observeHit(std::uint64_t weapon, std::uint32_t attack, unsigned victim) {
        const auto shot = std::find_if(pending_.rbegin(),pending_.rend(),[&](const Shot& sample) {
            return sample.weapon == weapon && sample.attack == attack;
        });
        if (shot == pending_.rend()) return;
        if (victim == shot->opponent) shot->hit = true;
        else shot->differentTarget = true;
    }

    Measurements measurements(Time since = (Time::min)()) const {
        Measurements result;
        unsigned hits = 0;
        for (const auto& sample : accuracy_) {
            if (sample.when < since) continue;
            ++result.shots;
            hits += sample.hit;
        }
        if (result.shots) result.accuracy = static_cast<float>(hits) / result.shots;
        std::vector<Millis> ordered;
        ordered.reserve(reactions_.size());
        for (const auto& sample : reactions_)
            if (sample.when >= since) ordered.push_back(sample.value);
        result.reactions = ordered.size();
        if (result.reactions) {
            std::sort(ordered.begin(), ordered.end());
            result.medianReaction = (ordered[(result.reactions-1)/2] + ordered[result.reactions/2])/2;
        }
        return result;
    }

private:
    void collectSettledShots(Time now) {
        while (!pending_.empty() && now - pending_.front().when > std::chrono::seconds(5)) {
            const auto shot = pending_.front();
            pending_.pop_front();
            if (shot.differentTarget) continue;
            accuracy_.push_back({shot.when,shot.hit});
            if (shot.reaction.count()) reactions_.push_back({shot.when,shot.reaction});
            freshShots_ = (std::min)(freshShots_+1,48u);
        }
        const auto window = std::chrono::minutes(2) + (arcadeReviewAt_ ? std::chrono::seconds(5) : std::chrono::seconds(0));
        while (!accuracy_.empty() && ((!arcadeReviewAt_ && accuracy_.size() > 48) || now - accuracy_.front().when > window))
            accuracy_.pop_front();
        while (!reactions_.empty() && ((!arcadeReviewAt_ && reactions_.size() > 8) || now - reactions_.front().when > window))
            reactions_.pop_front();
    }

public:
    bool updateArcade(Time now, bool inArena, Measurements& evidence) {
        if (!inArena) return false;
        if (!arcadeReviewAt_) {
            arcadeSamplesFrom_ = now;
            arcadeReviewAt_ = now + std::chrono::minutes(2);
        }
        collectSettledShots(now);
        if (now < *arcadeReviewAt_) return false;
        const auto minute = std::chrono::minutes(1);
        const auto scheduled = *arcadeReviewAt_ + minute * ((now - *arcadeReviewAt_) / minute);
        *arcadeReviewAt_ = scheduled + minute;
        evidence = measurements(arcadeSamplesFrom_);
        // Hits may arrive after their shot. Carry those unsettled shots into the next review.
        arcadeSamplesFrom_ = now - std::chrono::seconds(5);
        if (evidence.shots < 12 || evidence.reactions < 3) return false;

        const auto fits = [&](float accuracy, Millis reaction) {
            return evidence.accuracy >= accuracy && evidence.medianReaction <= reaction;
        };
        std::size_t target = 0;
        if (fits(.70f, Millis{450})) target = 4;
        else if (fits(.54f, Millis{650})) target = 3;
        else if (fits(.40f, Millis{800})) target = 2;
        else if (evidence.accuracy > .26f && evidence.medianReaction < Millis{950}) target = 1;

        const auto previous = level_;
        if (!arcadePlaced_) level_ = target;
        else if (target > level_) ++level_;
        else if (target < level_) --level_;
        arcadePlaced_ = true;
        return level_ != previous;
    }

    bool update(Time now) {
        collectSettledShots(now);
        if (accuracy_.size() < 20 || reactions_.size() < 5 || freshShots_ < 12 ||
            (lastChange_ != Time{} && now - lastChange_ < std::chrono::seconds(30)) || now < nextEvaluation_)
            return false;

        nextEvaluation_ = now + std::chrono::seconds(1);
        const auto evidence = measurements();
        if (evidence.accuracy >= .54f && evidence.medianReaction <= Millis{650} && level_ < kLevels.size()-1)
            ++level_;
        else if ((evidence.accuracy <= .26f || evidence.medianReaction >= Millis{950}) && level_ > 0)
            --level_;
        else return false;
        lastChange_ = now;
        freshShots_ = 0;
        return true;
    }

    static float missYaw(float horizontalRange, float radius, float unitSample) {
        const float magnitude = std::atan2(radius+18.f,(std::max)(horizontalRange,1.f)) +
                                .025f*std::abs(unitSample);
        return std::copysign(magnitude,unitSample);
    }

private:
    struct Fire { Time when; std::uint64_t weapon; std::uint32_t attack; };
    struct Shot {
        Time when;
        std::uint64_t weapon;
        std::uint32_t attack;
        unsigned opponent;
        Millis reaction;
        bool hit;
        bool differentTarget;
    };
    struct AccuracySample { Time when; bool hit; };
    struct ReactionSample { Time when; Millis value; };

    std::deque<Fire> seen_;
    std::deque<Shot> pending_;
    std::deque<AccuracySample> accuracy_;
    std::deque<ReactionSample> reactions_;
    std::optional<Time> arcadeReviewAt_;
    Time arcadeSamplesFrom_{};
    bool arcadePlaced_ = false;
    Time lastView_{}, encounteredAt_{}, lastFire_{}, lastChange_{}, nextEvaluation_{};
    std::size_t level_ = 0;
    unsigned freshShots_ = 0;
    unsigned opponent_ = 0;
    bool validView_ = false;
    bool aimed_ = false;
    bool firstShot_ = false;
};
}

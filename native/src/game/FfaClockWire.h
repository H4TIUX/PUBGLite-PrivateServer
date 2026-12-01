#pragma once
#include "game/InventoryWire.h"

namespace ogbg::game::ffa {
// Full GameState property payload. A 256-bit buffer truncates FightingState
// before the ready timer/terminator; this message needs more than 300 bits.
// The unchanged HUD floors its displayed seconds and initializes its deadline
// once. A subsecond display guard gives the normal ceiling-style remaining time.
inline constexpr float kDisplaySecondGuard=0.999f;
inline constexpr unsigned kLateJoinPreparationSeconds=30;
inline float displayDeadline(unsigned playSeconds,float origin=1.f){return origin+playSeconds+kDisplaySecondGuard;}

struct RoundClock {
    float origin = 1.f;
    unsigned playElapsed = 0;

    float worldTime(unsigned playSeconds) const {
        const float elapsedTime = origin + playElapsed;
        // Paint 00:00 at the deadline, before FinishedState stops the HUD.
        return playElapsed == playSeconds ? displayDeadline(playSeconds, origin) : elapsedTime;
    }
};

inline RoundClock roundClock(float origin,unsigned elapsed,unsigned warmup) {
    return {origin,elapsed>warmup?elapsed-warmup:0u};
}

inline net::BitWriter clockProperties(unsigned seconds,unsigned warmup,bool finished=false,unsigned playSeconds=600,unsigned readyPulse=0,bool waitingForPlayers=false,float origin=1.f){
    net::BitWriter props(1024);props.writeBit(0);
    const bool preparing=waitingForPlayers||seconds<warmup;
    const bool counting=!finished&&!waitingForPlayers&&seconds<warmup;
    const int readySeconds=counting?static_cast<int>(warmup-seconds):-1;
    const unsigned playElapsed=preparing?0:seconds-warmup;
    const RoundClock clock{origin,playElapsed};
    // During preparation the match clock is paused. Distinct heartbeat samples
    // refresh the stock client's server-time delta without advancing play time.
    const float worldTime=preparing?origin+readyPulse*0.0001f:clock.worldTime(playSeconds);
    props.writeIntPacked(18);props.writeFloat(worldTime);
    props.writeIntPacked(20);props.writeInt32(static_cast<std::int32_t>(playElapsed));
    // In a continuous match, restore the engine match state after showing
    // results. The FFA phase alone does not re-enable play after post-match.
    if(finished||origin>1.f){props.writeIntPacked(21);inventory::name(props,finished?"WaitingPostMatch":"InProgress");}
    props.writeIntPacked(42);props.writeBit(counting?1:0);
    props.writeIntPacked(52);inventory::name(props,finished?"FinishedState":preparing?"ReadyState":"FightingState");
    props.writeIntPacked(56);props.writeFloat(origin);
    props.writeIntPacked(61);props.writeInt32(readySeconds);
    props.writeIntPacked(74);props.writeFloat(displayDeadline(playSeconds,origin));
    props.writeIntPacked(0);return props;
}

inline void lateJoinPromptArguments(net::BitWriter& args,unsigned remainingSeconds){
    const bool visible=remainingSeconds>0;
    args.writeBit(visible); // The reflected bSkillPrompt is a BoolProperty.
    args.writeBit(visible);
    if(visible)args.writeFloat(static_cast<float>(remainingSeconds));
    args.writeBit(visible);
    if(visible)args.writeString("Deploying");
    args.writeBit(visible);
    if(visible)args.writeFloat(static_cast<float>(kLateJoinPreparationSeconds));
}

}

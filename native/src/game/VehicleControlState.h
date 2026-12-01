#pragma once
#include <cmath>

namespace ogbg::game::erangel {
// Native WheeledVehicleMovementComponent::ReplicatedState. These are driver
// inputs, not an RPM guessed from speed; remote native audio uses this state.
struct VehicleControlState {
    float steer=0.f, throttle=0.f, brake=0.f, handbrake=0.f;
    int gear=0;
    bool boosting=false;
    bool operator==(const VehicleControlState& b) const {
        return steer==b.steer && throttle==b.throttle && brake==b.brake &&
            handbrake==b.handbrake && gear==b.gear && boosting==b.boosting;
    }
    bool operator!=(const VehicleControlState& b) const { return !(*this==b); }
    bool valid() const {
        return std::isfinite(steer) && std::abs(steer)<=1.f &&
            std::isfinite(throttle) && std::abs(throttle)<=1.f &&
            std::isfinite(brake) && brake>=0.f && brake<=1.f &&
            std::isfinite(handbrake) && handbrake>=0.f && handbrake<=1.f &&
            gear>=-1 && gear<=8;
    }
};
}

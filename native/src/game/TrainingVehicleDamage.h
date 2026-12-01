#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace ogbg::game::training {

enum class VehicleWheelLayout { FourWheels, SingleTrack, Sidecar, Tukshai, Watercraft };

struct StockVehicleCondition {
    float fuelCapacity;
    float maxHealth;
    VehicleWheelLayout wheelLayout;
};

// VehicleCommon defaults from the supported Lite client. The spawn inventory
// and placement remain the responsibility of each match mode.
inline constexpr StockVehicleCondition stockVehicleCondition(std::string_view archetype) {
    using Wheels = VehicleWheelLayout;
    if (archetype == "Default__BP_Niva_1_C") return {900.f,900.f,Wheels::FourWheels};
    if (archetype == "Default__Mirado_open_4_C") return {1000.f,1000.f,Wheels::FourWheels};
    if (archetype == "Default__BP_VH_Buggy_2_C" || archetype == "Default__BP_VH_Buggy_3_C")
        return {1000.f,750.f,Wheels::FourWheels};
    if (archetype == "Default__AquaRail_1_C") return {700.f,500.f,Wheels::Watercraft};
    if (archetype == "Default__VH_PG117_C") return {1000.f,750.f,Wheels::Watercraft};
    if (archetype == "Default__VH_Scooter_C" || archetype == "Default__BP_Motorbike_C")
        return {100.f,500.f,Wheels::SingleTrack};
    if (archetype == "Default__BP_Motorbike_SideCart_C") return {100.f,500.f,Wheels::Sidecar};
    if (archetype == "Default__BP_VH_Tuk_1_C") return {100.f,500.f,Wheels::Tukshai};
    if (archetype == "Default__PickUp_02_C" || archetype == "Default__Rony_01_C")
        return {1000.f,1200.f,Wheels::FourWheels};
    if (archetype == "Default__VH_UAZ01_C") return {1200.f,1000.f,Wheels::FourWheels};
    if (archetype == "Default__VH_Dacia_C") return {1000.f,900.f,Wheels::FourWheels};
    if (archetype == "Default__VH_MiniBus_01_C") return {1200.f,2000.f,Wheels::FourWheels};
    return {};
}

inline constexpr unsigned vehicleWheelSlots(int wheel, VehicleWheelLayout layout) {
    if (wheel < 0 || wheel >= 4 || layout == VehicleWheelLayout::Watercraft) return 0;
    if (layout == VehicleWheelLayout::SingleTrack) return wheel < 2 ? 0x3u : 0xcu;
    if (layout == VehicleWheelLayout::Sidecar && wheel >= 2) return 0xcu;
    if (layout == VehicleWheelLayout::Tukshai && wheel < 2) return 0x3u;
    return 1u << wheel;
}

inline constexpr float vehicleFuelAfterTravel(float fuel,float capacity,float distanceCm) {
    return (std::max)(0.f,fuel-distanceCm*capacity/800000.f);
}

inline constexpr float vehicleFuelAfterGasCan(float fuel,float capacity) {
    return (std::min)(capacity,fuel+400.f);
}

struct VehicleDamage {
    enum HealthState { Good, Smoking, Burning, Destroyed };

    float body=0.f;
    std::array<float,4> wheels{100.f,100.f,100.f,100.f};

    HealthState healthState(float maxHealth) const {
        if(body<=0.f)return Destroyed;
        if(body<maxHealth*0.25f)return Burning;
        if(body<maxHealth*0.5f)return Smoking;
        return Good;
    }

    bool applyHit(int wheel, VehicleWheelLayout layout = VehicleWheelLayout::FourWheels) {
        if(body<=0.f)return false;
        const unsigned slots=vehicleWheelSlots(wheel,layout);
        bool tyreDamaged=false;
        for (unsigned i=0; i<wheels.size(); ++i) {
            if ((slots & (1u << i)) && wheels[i]>0.f) {
                wheels[i]=(std::max)(0.f,wheels[i]-55.f);
                tyreDamaged=true;
            }
        }
        if(!tyreDamaged)body=(std::max)(0.f,body-45.f);
        return true;
    }

    bool operator==(const VehicleDamage& other) const {
        return body==other.body&&wheels==other.wheels;
    }
};

inline int vehicleWheelIndex(std::string_view name,
                             VehicleWheelLayout layout = VehicleWheelLayout::FourWheels) {
    std::string part;
    part.reserve(name.size());
    for(char c:name){
        if(c>='A'&&c<='Z')c=static_cast<char>(c+'a'-'A');
        if((c>='a'&&c<='z')||(c>='0'&&c<='9'))part.push_back(c);
    }
    while (!part.empty() && part.back()>='0' && part.back()<='9') part.pop_back();
    const std::string_view clean=part;
    const auto starts=[](std::string_view value,std::string_view prefix) {
        return value.substr(0,prefix.size())==prefix;
    };
    const auto index=[](std::string_view position) {
        if (position=="fl"||position=="frontl")return 0;
        if (position=="fr"||position=="frontr")return 1;
        if (position=="bl"||position=="rl"||position=="backl"||position=="rearl")return 2;
        if (position=="br"||position=="rr"||position=="backr"||position=="rearr")return 3;
        return -1;
    };

    // Dacia and UAZ put the corner before the bone name: F_L_tire.
    for (const auto suffix : {"wheelroot","wheel","tire"}) {
        const auto size=std::string_view(suffix).size();
        if (clean.size()>size && clean.substr(clean.size()-size)==suffix) {
            const auto corner=index(clean.substr(0,clean.size()-size));
            if (corner>=0) return corner;
        }
    }

    // WheelRoot_BL, Wheel_Tire_BL, WheelRot_RL, PhysWheel_FL and Helper_FL.
    const auto partStart=clean.rfind("wheel");
    auto position=partStart!=std::string_view::npos ? clean.substr(partStart+5) :
        starts(clean,"helper") ? clean.substr(6) : starts(clean,"tire") ? clean.substr(4) : std::string_view{};
    for (const auto prefix : {"root","tire","rot","rim"}) {
        if (starts(position,prefix)) position.remove_prefix(std::string_view(prefix).size());
    }
    if (const auto corner=index(position); corner>=0) return corner;
    if (position=="sw") return layout==VehicleWheelLayout::Sidecar ? 1 : -1;
    if (position=="f"||position=="ftire"||position=="froot"||position=="front") return 0;
    if (position=="ctire"||position=="croot"||position=="cpivot")
        return layout==VehicleWheelLayout::Sidecar ? 1 : -1;
    if (position=="ltire"||position=="lroot")
        return layout==VehicleWheelLayout::Tukshai ? 2 : -1;
    if (position=="r"||position=="rtire"||position=="rroot"||position=="rpivot"||
        position=="b"||position=="back"||position=="rear")
        return layout==VehicleWheelLayout::Tukshai ? 3 : 2;
    return -1;
}

}

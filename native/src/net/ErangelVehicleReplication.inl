namespace {
void vehicleComponent(BitWriter& writer, const BitWriter& properties, std::uint32_t guid,
                      bool replicated = true) {
    writer.writeBit(replicated);
    writer.writeBit(0);
    writer.writeIntPacked(guid);
    writer.writeBit(1);
    writer.writeIntPacked(static_cast<std::uint32_t>(properties.numBits()));
    writer.serializeBits(properties.data(), properties.numBits());
}

void vehicleRpc(BitWriter& writer, const BitWriter& arguments, int field, int maximum,
                std::uint32_t component = 0) {
    BitWriter body(256);
    body.writeIntWrapped(field, maximum);
    body.writeIntPacked(static_cast<std::uint32_t>(arguments.numBits()));
    body.serializeBits(arguments.data(), arguments.numBits());
    if (component) vehicleComponent(writer, body, component, false);
    else game::weapon::content(writer, body, false);
}

void erangelVehicleMovement(BitWriter& writer, const game::erangel::MapSpot& spot, bool parked,
                            game::BattleRoyaleRound::Position movement = {}) {
    writer.writeIntPacked(14);
    writer.writeBit(parked);
    writer.writeBit(1);
    const float position[]{spot.location.x, spot.location.y, spot.location.z};
    game::training::repMovementVector(writer, position, 2, game::erangel::kMapWidth);
    for (const auto degrees : {spot.pitch, spot.yaw, spot.roll}) {
        const auto angle = static_cast<std::uint8_t>(std::lround(degrees * 256.f / 360.f));
        writer.writeBit(angle != 0);
        if (angle) writer.writeUInt8(angle);
    }
    const float velocity[]{movement.x, movement.y, movement.z};
    const float zero[3]{};
    game::training::repMovementVector(writer, velocity, 0);
    game::training::repMovementVector(writer, zero, 0);
}

void erangelVehicleSeats(BitWriter& writer, std::uint32_t guid, int count,
                         const std::array<std::uint32_t, 4>& riders) {
    BitWriter props(256);
    props.writeBit(0);
    props.writeIntPacked(3);
    game::inventory::u16(props, static_cast<std::uint16_t>(count));
    for (int i = 0; i < count; ++i) {
        props.writeIntPacked(i + 1);
        props.writeIntPacked(riders[i]);
    }
    props.writeIntPacked(0);
    props.writeIntPacked(0);
    vehicleComponent(writer, props, guid);
}

void erangelVehicleCondition(BitWriter& props,const game::erangel::VehicleState& vehicle,
                             int wheels,bool includeFuel,bool includeBody,bool includeWheels) {
    props.writeBit(0);
    if(includeFuel){props.writeIntPacked(3);props.writeFloat(vehicle.fuel);}
    if(includeBody){props.writeIntPacked(4);props.writeFloat(vehicle.damage.body);}
    if(includeWheels&&wheels){
        props.writeIntPacked(5);game::inventory::u16(props,static_cast<std::uint16_t>(wheels));
        for(int wheel=0;wheel<wheels;++wheel){
            props.writeIntPacked(wheel+1);props.writeFloat(vehicle.damage.wheels[wheel]);
        }
        props.writeIntPacked(0);
    }
    props.writeIntPacked(0);
}

void erangelVehicleHealth(BitWriter& props,game::training::VehicleDamage::HealthState state) {
    if(state==game::training::VehicleDamage::Destroyed){
        for(int handle:{19,20,21}){props.writeIntPacked(handle);props.writeBit(0);}
    }
    props.writeIntPacked(23);props.writeIntWrapped(state,4);
}

void erangelVehicleControls(BitWriter& writer, std::uint32_t movement,
                            const game::erangel::VehicleControlState& state) {
    BitWriter props(256);
    props.writeBit(0);
    // Read from the original client's FRepLayout commands, not struct memory
    // order: its struct members are sorted by name. Handles 1/2 are the
    // ActorComponent flags. Keep the integer gear separate from float inputs.
    props.writeIntPacked(3); props.writeFloat(state.brake);
    props.writeIntPacked(4); props.writeInt32(state.gear);
    props.writeIntPacked(5); props.writeFloat(state.handbrake);
    props.writeIntPacked(6); props.writeFloat(state.steer);
    props.writeIntPacked(7); props.writeFloat(state.throttle);
    props.writeIntPacked(0);
    vehicleComponent(writer, props, movement);
}
}

bool UeNetConnection::resolveBattleRoyaleMovementBase(game::movement::ClientMove& move) const {
    for(const auto&[channel,replica]:battleRoyaleVehicleReplicas_)
        if(game::erangel::resolveVehicleMovementBase(move,replica.actor,replica.vehicle->spot))return true;
    return false;
}

bool UeNetConnection::updateBattleRoyaleRemoteSeats(std::uint32_t vehicle,
        game::erangel::SeatSockets sockets, const std::array<std::uint32_t,4>& previous,
        const std::array<std::uint32_t,4>& riders) {
    const auto publish = [&](std::uint32_t guid, int seat) {
        const auto channel = ffaProxyChannels_.find(guid);
        if (channel == ffaProxyChannels_.end()) return true;
        const auto attached = ffaProxyVehicles_.find(guid);
        if (seat < 0 && (attached == ffaProxyVehicles_.end() || attached->second != vehicle))
            return true;
        const auto target = seat < 0 ? 0u : vehicle;
        std::string socket = seat < 0 ? "None" : seat == 0 ? "EnterDriverSocket" : "EnterPassengerSocket";
        unsigned socketIndex = 0;
        if (seat > 0) {
            if (sockets == game::erangel::SeatSockets::Numbered)
                socketIndex = static_cast<unsigned>(seat);
            else if (sockets == game::erangel::SeatSockets::Indexed || seat > 1)
                socket += std::to_string(seat - 1);
        }
        Bunch update;
        update.chType = kChTypeActor;
        update.chIndex = channel->second;
        update.reliable = true;
        if (!queueBunch(update, [&](BitWriter& w) {
            BitWriter props(640);
            props.writeBit(0);
            props.writeIntPacked(1); props.writeIntPacked(0);
            props.writeIntPacked(2); props.writeIntPacked(target);
            props.writeIntPacked(3); props.writeBit(0); props.writeString(socket); props.writeUInt32(socketIndex);
            const float offset[]{0.f, 0.f, target ? 88.f : 0.f};
            const float scale[]{1.f, 1.f, 1.f};
            props.writeIntPacked(4); game::training::repMovementVector(props, offset, 2);
            props.writeIntPacked(5); game::training::repMovementVector(props, scale, 2);
            props.writeIntPacked(6); props.writeBit(0); props.writeBit(0); props.writeBit(0);
            props.writeIntPacked(30); props.writeUInt8(target ? 0 : 1);
            props.writeIntPacked(87); props.writeUInt32(seat < 0 ? 8u : seat == 0 ? 0x80000u : 0x100000u);
            props.writeIntPacked(93); props.writeInt32(seat);
            props.writeIntPacked(0);
            game::weapon::content(w,props,true);
        })) return false;
        if (target) ffaProxyVehicles_[guid] = target;
        else ffaProxyVehicles_.erase(guid);
        return true;
    };
    for (const auto guid : previous)
        if (guid && std::find(riders.begin(),riders.end(),guid)==riders.end() && !publish(guid,-1))
            return false;
    for (std::size_t seat = 0; seat < riders.size(); ++seat)
        if (riders[seat] && riders[seat] != previous[seat] && !publish(riders[seat],static_cast<int>(seat)))
            return false;
    return true;
}

bool UeNetConnection::syncBattleRoyaleVehicle(int channel, game::erangel::VehicleState& vehicle,
                                               unsigned player, bool inRange) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!nativePlayer_ || closed_ || !game::erangel::withinWorld(vehicle.spot.location)) return false;
    battleRoyaleVehiclePlayer_ = player;
    const auto spec = game::erangel::vehicleSpec(vehicle.type);
    const bool boat = vehicle.type == game::erangel::VehicleType::Boat;
    auto existing = battleRoyaleVehicleReplicas_.find(channel);
    const bool ownerDriving = vehicle.riders[0] == player;
    const bool suspended = !inRange && battleRoyaleVehicleChannel_ != channel;
    if (suspended && existing == battleRoyaleVehicleReplicas_.end()) return false;
    const bool parked = suspended || (!vehicle.riders[0] && !vehicle.coast);
    const bool engineRunning = game::erangel::vehicleEngineRunning(vehicle, suspended);
    auto controls=vehicle.controls;
    if (!engineRunning) controls={};
    if (parked) controls.handbrake=1.f;
    const auto now=std::chrono::steady_clock::now();
    const auto velocity = suspended ? game::BattleRoyaleRound::Position{} : vehicle.velocity;
    std::array<std::uint32_t, 4> riderGuids{};
    for (int index = 0; index < spec.seats; ++index)
        if (vehicle.riders[index])
            riderGuids[index] = vehicle.riders[index] == player ? playerObjects_.pawn : ffaPawnGuid(vehicle.riders[index]);
    Bunch bunch;
    bunch.chIndex = channel;
    bunch.chType = kChTypeActor;
    bunch.reliable = true;
    const auto health=vehicle.damage.healthState(spec.health);
    using Damage=game::training::VehicleDamage;
    if (existing != battleRoyaleVehicleReplicas_.end()) {
        auto& replica = existing->second;
        const bool controlsHeartbeat = !ownerDriving && !boat && engineRunning &&
            now-replica.lastControlsSentAt>=std::chrono::milliseconds(750);
        if(health==Damage::Destroyed&&battleRoyaleVehicleChannel_==channel){
            switchBattleRoyaleSeat(channel,-1);
            return battleRoyaleVehicleChannel_!=channel;
        }
        // An out-of-range actor is still present on this connection. Stop its rigid
        // body once before suspending updates so it cannot coast on stale velocity.
        if (suspended && replica.suspended) return true;
        if (replica.revision == vehicle.revision && replica.riderGuids == riderGuids &&
            replica.suspended == suspended && !controlsHeartbeat) return true;
        const auto& before=replica.spot.location;
        const auto& after=vehicle.spot.location;
        const bool moved = before.x!=after.x || before.y!=after.y || before.z!=after.z ||
            replica.spot.yaw!=vehicle.spot.yaw || replica.spot.pitch!=vehicle.spot.pitch ||
            replica.spot.roll!=vehicle.spot.roll ||
            replica.velocity.x!=velocity.x || replica.velocity.y!=velocity.y ||
            replica.velocity.z!=velocity.z;
        const bool parkingChanged = replica.parked != parked || replica.suspended != suspended;
        const bool seatsChanged=replica.riderGuids != riderGuids;
        const bool engineChanged = replica.engineRunning != engineRunning;
        const bool boostingChanged = replica.controls.boosting != controls.boosting;
        const auto oldHealth=replica.damage.healthState(spec.health);
        const bool bodyChanged=replica.damage.body!=vehicle.damage.body;
        const bool wheelsChanged=replica.damage.wheels!=vehicle.damage.wheels;
        const bool fuelChanged = std::abs(replica.fuel-vehicle.fuel) >= spec.fuel*.001f ||
            (vehicle.fuel == 0.f && replica.fuel > 0.f);
        const bool stopping = std::hypot(replica.velocity.x,replica.velocity.y,replica.velocity.z)>10.f &&
            std::hypot(velocity.x,velocity.y,velocity.z)<=10.f;
        const bool reliableMovement = parkingChanged || seatsChanged || stopping || health!=oldHealth;
        const bool exploded=health==Damage::Destroyed&&oldHealth!=Damage::Destroyed;
        bool popped=false;
        for(int wheel=0;wheel<spec.wheels;++wheel){
            if(vehicle.damage.wheels[wheel]==0.f&&replica.damage.wheels[wheel]>0.f)popped=true;
        }
        const bool sendTransform = !ownerDriving && (moved || parkingChanged);
        const bool sendControls = !ownerDriving && !boat && (controlsHeartbeat || sendTransform ||
            seatsChanged || controls != replica.controls);
        const bool reliableState = seatsChanged || parkingChanged || fuelChanged || bodyChanged ||
            wheelsChanged || health!=oldHealth || engineChanged || boostingChanged || (sendTransform && reliableMovement);
        if (reliableState && !queueBunch(bunch, [&](BitWriter& writer) {
            if (seatsChanged) erangelVehicleSeats(writer, replica.seats, spec.seats, riderGuids);
            if ((sendTransform && reliableMovement) || health!=oldHealth || engineChanged || boostingChanged) {
                BitWriter props(320);
                props.writeBit(0);
                if (sendTransform && reliableMovement)
                    erangelVehicleMovement(props,vehicle.spot,parked||health==Damage::Destroyed,velocity);
                // Remote clients need the same RepNotify as the owning driver to start/stop native audio.
                if (boostingChanged && health != Damage::Destroyed) {
                    props.writeIntPacked(19); props.writeBit(controls.boosting);
                }
                if (engineChanged && health != Damage::Destroyed) {
                    props.writeIntPacked(20); props.writeBit(engineRunning);
                }
                if(health!=oldHealth)erangelVehicleHealth(props,health);
                props.writeIntPacked(0);
                game::weapon::content(writer,props,true);
            }
            if (sendControls) erangelVehicleControls(writer,replica.movement,controls);
            if(fuelChanged||bodyChanged||wheelsChanged){
                BitWriter condition(256);
                erangelVehicleCondition(condition,vehicle,spec.wheels,fuelChanged,bodyChanged,wheelsChanged);
                vehicleComponent(writer,condition,replica.common);
            }
            if(exploded||(popped&&health!=Damage::Destroyed)){
                BitWriter arguments(1);
                const int layout=boat?22:vehicle.type==game::erangel::VehicleType::Motorbike?27:24;
                vehicleRpc(writer,arguments,exploded?16:22,layout);
            }
        })) return false;
        if ((sendTransform && !reliableMovement) || (sendControls && !reliableState)) {
            auto movement = bunch;
            movement.reliable = false;
            if (!queueBunch(movement,[&](BitWriter& writer) {
                if (sendTransform && !reliableMovement) {
                    BitWriter props(320);
                    props.writeBit(0);
                    erangelVehicleMovement(props,vehicle.spot,parked,velocity);
                    props.writeIntPacked(0);
                    game::weapon::content(writer,props,true);
                }
                if (sendControls && !reliableState) erangelVehicleControls(writer,replica.movement,controls);
            })) return false;
        }
        if (!updateBattleRoyaleRemoteSeats(replica.actor,spec.sockets,replica.riderGuids,riderGuids))
            return false;
        replica.revision = vehicle.revision;
        replica.riderGuids = riderGuids;
        replica.damage = vehicle.damage;
        replica.spot = vehicle.spot;
        replica.velocity = velocity;
        if (fuelChanged) replica.fuel = vehicle.fuel;
        replica.parked = parked;
        replica.suspended = suspended;
        replica.engineRunning = engineRunning;
        replica.controls = controls;
        if (sendControls) replica.lastControlsSentAt=now;
        return true;
    }

    BitWriter condition(512);
    erangelVehicleCondition(condition,vehicle,spec.wheels,true,true,true);
    if (condition.isError()) return false;

    const auto package = objectIds_.named(0, spec.package, false);
    const auto archetype = objectIds_.named(package, spec.archetype, false);
    const auto actor = objectIds_.named(0, "ErangelVehicle_" + std::to_string(channel), true);
    const auto seats = objectIds_.named(actor, "VehicleSeats", true);
    const auto common = objectIds_.named(actor, "VehicleCommon", true);
    const auto sync = objectIds_.named(actor, "VehicleSync", true);
    const auto movementName = boat ? "FloatingMovementComp" : "MovementComp";
    const auto movement = objectIds_.named(actor, movementName, true);
    const auto avatarName = boat ? "BoatAvatarComponent_BP" : "VehicleAvatarComponent_BP";
    const auto avatar = objectIds_.named(actor, avatarName, true);
    if (!package || !archetype || !actor || !seats || !common || !sync || !movement || !avatar) return false;
    bunch.open = true;
    bunch.partial = true;
    bunch.partialInitial = true;
    bunch.hasPackageMapExports = true;
    if (!queueBunch(bunch, [&](BitWriter& writer) {
        writer.writeBit(0);
        writer.writeUInt32(6);
        writer.writeIntPacked(archetype); writer.writeUInt8(5); writer.writeIntPacked(package);
        writer.writeUInt8(5); writer.writeIntPacked(0); writer.writeString(spec.package); writer.writeUInt32(0);
        writer.writeString(spec.archetype); writer.writeUInt32(spec.checksum);
        const auto component = [&](std::uint32_t guid, const char* name, std::uint32_t checksum) {
            writer.writeIntPacked(guid); writer.writeUInt8(7); writer.writeIntPacked(actor);
            writer.writeUInt8(6); writer.writeString(name); writer.writeUInt32(checksum);
        };
        component(seats, "VehicleSeats", 0x788e337fu);
        component(common, "VehicleCommon", 0x2e67625cu);
        component(sync, "VehicleSync", 0xbf9c15c6u);
        component(movement, movementName, boat ? 0x7687abf2u : 0x0d80134eu);
        component(avatar, avatarName, 0xae20a44eu);
    })) return false;
    bunch.open = false;
    bunch.partialInitial = false;
    bunch.partialFinal = true;
    bunch.hasPackageMapExports = false;
    bunch.hasMustBeMappedGuids = true;
    if (!queueBunch(bunch, [&](BitWriter& writer) {
        game::inventory::u16(writer, 1);
        writer.writeIntPacked(archetype);
        const auto& position = vehicle.spot.location;
        const auto angle = [](float degrees) {
            return static_cast<std::uint16_t>(std::lround(degrees * 65536.f / 360.f));
        };
        game::training::pickupInitial(writer, actor, archetype, position.x, position.y, position.z,
            angle(vehicle.spot.yaw), angle(vehicle.spot.pitch), angle(vehicle.spot.roll));
        BitWriter properties(256);
        properties.writeBit(0);
        properties.writeIntPacked(11); properties.writeIntPacked(actor);
        erangelVehicleMovement(properties,vehicle.spot,parked,vehicle.velocity);
        if (controls.boosting) { properties.writeIntPacked(19); properties.writeBit(1); }
        if (engineRunning) { properties.writeIntPacked(20); properties.writeBit(1); }
        if(health!=Damage::Good)erangelVehicleHealth(properties,health);
        properties.writeIntPacked(0);
        game::weapon::content(writer, properties, true);
        erangelVehicleSeats(writer, seats, spec.seats, riderGuids);
        vehicleComponent(writer, condition, common);
        BitWriter empty(1);
        vehicleComponent(writer, empty, sync, false);
        BitWriter active(64);
        active.writeBit(0);
        active.writeIntPacked(1); active.writeBit(1);
        if (!boat) {
            active.writeIntPacked(5); active.writeFloat(parked?1.f:0.f);
        }
        active.writeIntPacked(0);
        vehicleComponent(writer, active, movement);
        if (!boat && !ownerDriving) erangelVehicleControls(writer,movement,controls);
        BitWriter skin(64);
        skin.writeBit(0);
        skin.writeIntPacked(7); skin.writeInt32(9);
        skin.writeIntPacked(0);
        vehicleComponent(writer, skin, avatar);
    })) return false;
    if (!updateBattleRoyaleRemoteSeats(actor,spec.sockets,{},riderGuids))
        return false;
    battleRoyaleVehicleReplicas_.emplace(channel, BattleRoyaleVehicleReplica{
        &vehicle, actor, seats, common, sync, movement, vehicle.revision, riderGuids,
        vehicle.damage,vehicle.spot,vehicle.fuel,parked,vehicle.velocity,suspended,engineRunning});
    battleRoyaleVehicleReplicas_.at(channel).controls=controls;
    battleRoyaleVehicleReplicas_.at(channel).lastControlsSentAt=now;
    ogbg::log::info("vehicle", "Erangel vehicle replicated; channel=" + std::to_string(channel));
    return true;
}

game::erangel::VehicleState* UeNetConnection::battleRoyaleVehicleByActor(std::uint32_t guid) {
    const auto it=std::find_if(battleRoyaleVehicleReplicas_.begin(),battleRoyaleVehicleReplicas_.end(),
        [&](const auto& entry){return entry.second.actor==guid;});
    return it==battleRoyaleVehicleReplicas_.end()?nullptr:it->second.vehicle;
}

const char* UeNetConnection::applyBattleRoyaleVehicleHit(std::uint32_t guid, const std::string& bone,
        const game::ffa::ReportedImpact& impact, const VehicleHitSource& source,
        std::chrono::steady_clock::time_point received) {
    if (!battleRoyaleVehicleAccess_ || !trainingHasClientMove_ || !battleRoyaleVehicleHitCheck_)
        return "vehicle_hit_not_admitted_or_validator_missing";
    const auto replica = std::find_if(battleRoyaleVehicleReplicas_.begin(),battleRoyaleVehicleReplicas_.end(),
        [&](const auto& entry) { return entry.second.actor == guid; });
    if (replica == battleRoyaleVehicleReplicas_.end() || !replica->second.vehicle)
        return "vehicle_hit_unknown_current_actor";
    auto* vehicle = replica->second.vehicle;
    const float rtt = watchRttMs_ && std::isfinite(*watchRttMs_) && *watchRttMs_ >= 0.f ? *watchRttMs_ : 200.f;
    const auto rewind = std::chrono::milliseconds(static_cast<int>(std::clamp(rtt+250.f,250.f,1000.f)));
    const auto decision = battleRoyaleVehicleHitCheck_(replica->first,source,impact,received,rewind);
    if (weaponBehaviorEnabled()) watch::emit("vehicle_hit_context",watch::Fields().integer("id",watchPlayerId_)
        .integer("vehicle",replica->first).boolean("accepted",bool(decision))
        .str("reason",game::erangel::VehicleHitValidation::label(decision.reason))
        .num("rewind_ms",decision.rewindMs).num("source_age_ms",decision.sourceAgeMs)
        .num("source_offset",decision.sourceOffset).num("vehicle_offset",decision.vehicleOffset));
    if (!decision) return game::erangel::VehicleHitValidation::label(decision.reason);
    const auto spec = game::erangel::vehicleSpec(vehicle->type);
    const int wheel = spec.wheels ? game::training::vehicleWheelIndex(bone,spec.wheelLayout) : -1;
    if (!vehicle->damage.applyHit(wheel,spec.wheelLayout)) return "vehicle_hit_already_destroyed_part";
    game::erangel::queueVehicleExplosion(*vehicle,battleRoyaleVehiclePlayer_);
    ++vehicle->revision;
    ogbg::log::info("vehicle","Erangel vehicle hit; guid="+std::to_string(guid)+
        " wheel="+std::to_string(wheel)+" hp="+std::to_string(vehicle->damage.body)+
        " state="+std::to_string(vehicle->damage.healthState(spec.health)));
    return nullptr;
}

std::optional<game::erangel::MapSpot> UeNetConnection::battleRoyaleRidingPosition() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto found = battleRoyaleVehicleReplicas_.find(battleRoyaleVehicleChannel_);
    if (found == battleRoyaleVehicleReplicas_.end()) return {};
    return found->second.vehicle->spot;
}

std::optional<game::BattleRoyaleRound::Position> UeNetConnection::battleRoyaleVehicleFireAnchor() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto found = battleRoyaleVehicleReplicas_.find(battleRoyaleVehicleChannel_);
    if (found == battleRoyaleVehicleReplicas_.end() || battleRoyaleVehicleSeat_ < 0 ||
        !found->second.vehicle || battleRoyaleVehicleSeat_ >= static_cast<int>(found->second.vehicle->riders.size()) ||
        found->second.vehicle->riders[battleRoyaleVehicleSeat_] != battleRoyaleVehiclePlayer_) return {};
    const auto& vehicle = *found->second.vehicle;
    const auto local = game::erangel::vehicleSeatLocalPawnAnchor(vehicle.type,battleRoyaleVehicleSeat_);
    return local ? std::optional{game::erangel::parkedWheelCenter(vehicle.spot,*local)} : std::nullopt;
}

void UeNetConnection::releaseBattleRoyaleVehicle() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto found = battleRoyaleVehicleReplicas_.find(battleRoyaleVehicleChannel_);
    if (found == battleRoyaleVehicleReplicas_.end() || battleRoyaleVehicleSeat_ < 0) return;
    auto& vehicle = *found->second.vehicle;
    if (vehicle.riders[battleRoyaleVehicleSeat_] == battleRoyaleVehiclePlayer_) {
        if (battleRoyaleVehicleSeat_==0) {
            vehicle.controls={};
            vehicle.velocity = {};
            vehicle.coast = {};
            vehicle.travel.clear();
            vehicle.velocityHistory.clear();
            vehicle.lastCrashPreSpeed = 0.f;
        }
        vehicle.riders[battleRoyaleVehicleSeat_] = 0;
        ++vehicle.revision;
    }
    battleRoyaleVehicleChannel_ = 0;
    battleRoyaleVehicleSeat_ = -1;
}

std::optional<game::erangel::MapSpot> UeNetConnection::battleRoyaleDeathVehiclePosition() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return battleRoyaleDeathVehiclePosition_ ? battleRoyaleDeathVehiclePosition_ : battleRoyaleRidingPosition();
}

void UeNetConnection::detachBattleRoyaleVehicleForDeath() {
    if (!battleRoyaleVehicleChannel_) return;
    battleRoyaleDeathVehiclePosition_ = battleRoyaleRidingPosition();
    switchBattleRoyaleSeat(battleRoyaleVehicleChannel_, -1, true);
    releaseBattleRoyaleVehicle(); // Release the seat even if the client is already disconnecting.
    battleRoyaleVehicleAccess_ = false;
}

void UeNetConnection::switchBattleRoyaleSeat(int channel, int seat, bool death) {
    using game::erangel::VehicleType;
    const auto found = battleRoyaleVehicleReplicas_.find(channel);
    if ((!battleRoyaleVehicleAccess_ && !death) || found == battleRoyaleVehicleReplicas_.end()) return;
    auto& replica = found->second;
    auto& vehicle = *replica.vehicle;
    const auto spec = game::erangel::vehicleSpec(vehicle.type);
    const bool alreadyRiding = battleRoyaleVehicleChannel_ == channel;
    const auto oldSeat = alreadyRiding ? battleRoyaleVehicleSeat_ : -1;
    if ((death && (!alreadyRiding || oldSeat < 0 || seat != -1)) ||
        oldSeat == seat || seat >= spec.seats || seat < -1 ||
        (seat >= 0 && (vehicle.riders[seat]||vehicle.damage.body<=0.f)) ||
        (battleRoyaleVehicleChannel_ && !alreadyRiding)) return;
    const auto position = vehicle.spot.location;
    if (!alreadyRiding && (!trainingHasClientMove_ || std::hypot(trainingClientLocation_[0] - position.x,
        trainingClientLocation_[1] - position.y, trainingClientLocation_[2] - position.z) > 650.f)) return;
    const bool driver = seat == 0;
    const bool changeDriver = driver != (oldSeat == 0);
    const bool boat = vehicle.type == VehicleType::Boat;
    const auto now = std::chrono::steady_clock::now();
    const bool freshMotion=now-vehicle.lastMove<std::chrono::milliseconds(300);
    game::training::VehicleCoast coast;
    if (!death && changeDriver && !driver && freshMotion && !vehicle.velocityHistory.empty() &&
        vehicle.damage.body > 0.f && battleRoyaleCoastPathCheck_) {
        const auto velocity=vehicle.velocity;
        const auto candidate=game::training::VehicleCoast::fromVelocity({position.x,position.y,position.z},
            {velocity.x,velocity.y,velocity.z},now);
        if (candidate && battleRoyaleCoastPathCheck_(vehicle,candidate)) coast=candidate;
    }
    const bool moving=coast||(driver&&(vehicle.coast||freshMotion));

    auto occupants = replica.riderGuids;
    if (oldSeat >= 0) occupants[oldSeat] = 0;
    if (seat >= 0) occupants[seat] = playerObjects_.pawn;

    Bunch actor;
    actor.chIndex = channel;
    actor.chType = kChTypeActor;
    actor.reliable = true;
    if (!queueBunch(actor, [&](BitWriter& writer) {
        erangelVehicleSeats(writer, replica.seats, spec.seats, occupants);
        if (!changeDriver) return;
        BitWriter props(320);
        props.writeBit(0);
        props.writeIntPacked(13); props.writeIntWrapped(driver ? 2 : 1, 4);
        erangelVehicleMovement(props,vehicle.spot,!driver&&!coast,
            moving ? vehicle.velocity : game::BattleRoyaleRound::Position{});
        props.writeIntPacked(16); props.writeIntPacked(driver ? playerObjects_.controller : 0);
        props.writeIntPacked(17); props.writeIntPacked(driver ? playerObjects_.state : 0);
        props.writeIntPacked(19); props.writeBit(0);
        props.writeIntPacked(20); props.writeBit(driver);
        props.writeIntPacked(0);
        game::weapon::content(writer, props, true);
        if (!boat) {
            BitWriter movement(80);
            movement.writeBit(0);
            movement.writeIntPacked(5); movement.writeFloat(driver||coast ? 0.f : 1.f);
            movement.writeIntPacked(0);
            vehicleComponent(writer, movement, replica.movement);
        }
    })) return;
    game::BattleRoyaleRound::Position exit{};
    bool exitSwimming = boat;
    if (seat < 0) {
        exit = game::erangel::vehicleExitPosition(vehicle.spot, oldSeat, vehicle.type);
        if (battleRoyaleGroundHeight_) {
            if (const auto floor = battleRoyaleGroundHeight_(exit.x, exit.y, exit.z)) {
                if (*floor > game::erangel::kClientWaterlineZ - 150.f) {
                    exitSwimming = false;
                    exit.z = (std::max)(exit.z, *floor + 90.f);
                } else {
                    exitSwimming = true;
                    exit.z = (std::max)(exit.z, game::erangel::kClientWaterlineZ + game::erangel::kSurfaceSwimCapsuleZ);
                }
            }
        }
    }
    actor.chIndex = trainingPawnChannel_;
    if (!queueBunch(actor, [&](BitWriter& writer) {
        std::string socket = seat < 0 ? "None" : seat == 0 ? "EnterDriverSocket" : "EnterPassengerSocket";
        unsigned socketIndex = 0;
        if (seat > 0) {
            using game::erangel::SeatSockets;
            if (spec.sockets == SeatSockets::Numbered) socketIndex = static_cast<unsigned>(seat);
            else if (spec.sockets == SeatSockets::Indexed || seat > 1) socket += std::to_string(seat - 1);
        }
        BitWriter props(640);
        props.writeBit(0);
        props.writeIntPacked(1); props.writeIntPacked(0);
        props.writeIntPacked(2); props.writeIntPacked(seat >= 0 ? replica.actor : 0);
        props.writeIntPacked(3); props.writeBit(0); props.writeString(socket); props.writeUInt32(socketIndex);
        const float offset[]{0.f, 0.f, seat >= 0 ? 88.f : 0.f};
        const float scale[]{1.f, 1.f, 1.f};
        props.writeIntPacked(4); game::training::repMovementVector(props, offset, 2);
        props.writeIntPacked(5); game::training::repMovementVector(props, scale, 2);
        props.writeIntPacked(6); props.writeBit(0); props.writeBit(0); props.writeBit(0);
        if (changeDriver && !driver) {
            props.writeIntPacked(13); props.writeIntWrapped(2, 4);
            props.writeIntPacked(16); props.writeIntPacked(playerObjects_.controller);
        }
        props.writeIntPacked(30); props.writeUInt8(seat >= 0 ? 0 : exitSwimming ? 4 : 1);
        if (seat >= 0 && oldSeat < 0) {
            props.writeIntPacked(85); props.writeIntWrapped(0, 12);
        } else if (seat < 0) {
            props.writeIntPacked(85); props.writeIntWrapped(exitSwimming ? 6 : 0, 12);
        }
        props.writeIntPacked(87); props.writeUInt32(seat < 0 ? 8u : driver ? 0x80000u : 0x100000u);
        props.writeIntPacked(93); props.writeInt32(seat);
        props.writeIntPacked(0);
        game::weapon::content(writer, props, true);
    })) return;
    actor.chIndex = 2;
    if (!queueBunch(actor, [&](BitWriter& writer) {
        BitWriter args(192);
        args.writeBit(1);
        if (seat < 0) {
            args.writeBit(0);
            args.writeBit(1);
            args.writeFloat(exit.x);
            args.writeFloat(exit.y);
            args.writeFloat(exit.z);
            vehicleRpc(writer, args, 16, 18, playerObjects_.vehicleUser);
        } else if (oldSeat < 0) {
            args.writeIntPacked(replica.actor);
            args.writeBit(1);
            args.writeBit(!driver);
            if (!driver) args.writeIntWrapped(1, 2);
            vehicleRpc(writer, args, 15, 18, playerObjects_.vehicleUser);
        } else {
            args.writeBit(!driver);
            if (!driver) args.writeInt32(seat);
            vehicleRpc(writer, args, 14, 18, playerObjects_.vehicleUser);
        }
    })) return;
    if (changeDriver && driver) {
        // Match Training's order so the stock HUD follows the driver's view.
        // Publish the new seat and acknowledge it before moving the controller.
        actor.chIndex = trainingPawnChannel_;
        if (!queueBunch(actor, [&](BitWriter& writer) {
            BitWriter props(80);
            props.writeBit(0);
            props.writeIntPacked(13); props.writeIntWrapped(1, 4);
            props.writeIntPacked(16); props.writeIntPacked(0);
            props.writeIntPacked(0);
            game::weapon::content(writer, props, true);
        })) return;
    }
    actor.chIndex = 2;
    if (!queueBunch(actor, [&](BitWriter& writer) {
        const auto possessed = driver ? replica.actor : playerObjects_.pawn;
        if (changeDriver) {
            BitWriter controller(80);
            controller.writeBit(0);
            controller.writeIntPacked(16); controller.writeIntPacked(possessed);
            controller.writeIntPacked(0);
            game::weapon::content(writer, controller, true);
            BitWriter restart(64);
            restart.writeBit(1); restart.writeIntPacked(possessed);
            vehicleRpc(writer, restart, 39, 268);
        }
        BitWriter camera(80);
        camera.writeBit(1); camera.writeIntPacked(possessed); camera.writeBit(0);
        vehicleRpc(writer, camera, 49, 268);
    })) return;
    if (oldSeat >= 0) vehicle.riders[oldSeat] = 0;
    if (seat >= 0) vehicle.riders[seat] = battleRoyaleVehiclePlayer_;
    if (changeDriver) {
        vehicle.controls={};
        vehicle.velocityHistory.clear();
        vehicle.lastCrashPreSpeed = 0.f;
        vehicle.travel.clear();
    }
    replica.riderGuids = occupants;
    ++vehicle.revision;
    if (changeDriver) {
        vehicle.coast=coast;
        if (!moving) vehicle.velocity={};
        if (driver) vehicle.lastMove=now;
    }
    if (coast)
        ogbg::log::info("vehicle","Erangel coast after driver exit; channel="+std::to_string(channel)+
            " speed_cm_s="+std::to_string(std::hypot(coast.velocity[0],coast.velocity[1]))+
            " seconds="+std::to_string(coast.duration));
    battleRoyaleVehicleChannel_ = seat < 0 ? 0 : channel;
    battleRoyaleVehicleSeat_ = seat;
    trainingSwimPose_ = seat < 0 ? exitSwimming : false;
    trainingNextSwimShoreRetry_ = {};
    trainingNextSwimEntryRetry_ = {};
    trainingFallVelocityValid_ = false;
    syncBattleRoyaleVehicle(channel, vehicle, battleRoyaleVehiclePlayer_);
    ogbg::log::info("vehicle", "Erangel seat; player=" + std::to_string(battleRoyaleVehiclePlayer_) +
        " channel=" + std::to_string(channel) + " seat=" + std::to_string(seat) +
        (death ? " cause=death" : ""));
}

bool UeNetConnection::refuelBattleRoyaleVehicle(std::uint64_t instance) {
    constexpr int gasCanId=603001;
    const auto current=battleRoyaleVehicleReplicas_.find(battleRoyaleVehicleChannel_);
    const auto stack=trainingExtraStacks_.find(gasCanId);
    if (battleRoyaleVehicleSeat_<0 || current==battleRoyaleVehicleReplicas_.end() ||
        stack==trainingExtraStacks_.end() || stack->second.count<=0 ||
        instance!=1003+stack->second.index) return true;
    auto& vehicle=*current->second.vehicle;
    const auto capacity=game::erangel::vehicleSpec(vehicle.type).fuel;
    if (vehicle.damage.body<=0.f || capacity-vehicle.fuel<.01f) return true;

    const int remaining=stack->second.count-1;
    game::inventory::Item item;
    if (remaining) {
        const auto* definition=game::training::itemDefinition(gasCanId);
        if (!definition) return false;
        item=game::inventory::trainingItem(*definition,instance,remaining);
    } else {
        item.id={0,false,false,0,0,0};
        item.count=0;
        item.maxCount=0;
    }

    BitWriter delta(2048);
    game::inventory::delta(delta,trainingInventoryLength_,{{stack->second.index,item,0x7ffffe}});
    Bunch bag;
    bag.chIndex=2;
    bag.chType=kChTypeActor;
    bag.reliable=true;
    if (!queueBunch(bag,[&](BitWriter& writer) {
        vehicleComponent(writer,delta,playerObjects_.backpack);
    })) return false;

    if (remaining) stack->second.count=remaining;
    else trainingExtraStacks_.erase(stack);
    vehicle.fuel=game::training::vehicleFuelAfterGasCan(vehicle.fuel,capacity);
    ++vehicle.revision;
    ogbg::log::info("vehicle","Erangel gas can applied; fuel="+std::to_string(vehicle.fuel)+
        " remaining cans="+std::to_string(remaining));
    return syncBattleRoyaleVehicle(battleRoyaleVehicleChannel_,vehicle,battleRoyaleVehiclePlayer_);
}

void UeNetConnection::moveBattleRoyaleVehicle(BitReader& data) {
    auto& replica = battleRoyaleVehicleReplicas_.at(battleRoyaleVehicleChannel_);
    auto& vehicle = *replica.vehicle;
    if (vehicle.riders.front() != battleRoyaleVehiclePlayer_ || vehicle.fuel <= 0.f || vehicle.damage.body<=0.f) return;
    const auto field = data.readIntWrapped(10);
    const auto size = data.readIntPacked();
    if (data.isError() || size > data.bitsLeft() || (field != 4 && field != 5)) return;
    data.setNumBits(data.posBits() + size);
    if (data.readBit()) data.readInt32();
    float coordinates[3]{};
    if (!data.readBit() || !game::movement::packedVector(data, 30, 100.f, coordinates)) return;
    const game::BattleRoyaleRound::Position position{coordinates[0], coordinates[1], coordinates[2]};
    if (!game::erangel::withinWorld(position) || position.z > 45000.f) return;
    const auto oldPose = vehicle.spot;
    const auto old = vehicle.spot.location;
    const float dx = position.x - old.x, dy = position.y - old.y;
    const float distance = std::hypot(dx, dy, position.z - old.z);
    const auto now = std::chrono::steady_clock::now();
    const auto interval = std::chrono::duration<float>(now - vehicle.lastMove).count();
    if (distance > 4200.f * (std::min)(interval, 1.f) + 350.f) return;
    std::array<float,3> rotation{};
    const float missing = std::numeric_limits<float>::quiet_NaN();
    std::array<float,3> reportedVelocity{missing,missing,missing};
    const bool hasRotation = game::training::readVehicleRotationAfterLocation(data,rotation,&reportedVelocity);
    const float reportSpeed = std::hypot(reportedVelocity[0],reportedVelocity[1],reportedVelocity[2]);
    const bool hasVelocity = std::isfinite(reportSpeed) && reportSpeed <= 6500.f;
    const auto travelSeconds = (std::max)({interval,distance/4200.f,.001f});
    game::BattleRoyaleRound::Position velocity{dx/travelSeconds,dy/travelSeconds,(position.z-old.z)/travelSeconds};
    if (hasVelocity) {
        velocity = {reportedVelocity[0],reportedVelocity[1],reportedVelocity[2]};
        bool groundContact = false;
        // Query the surface only when recent samples support a severe vertical impact.
        const bool recentLanding = now - vehicle.lastCrash <= std::chrono::milliseconds(180) &&
            game::erangel::possibleHardVehicleLanding(vehicle.lastCrashStartVelocity, velocity);
        if (vehicle.type != game::erangel::VehicleType::Boat && battleRoyaleGroundHeight_ &&
            (recentLanding || std::any_of(vehicle.velocityHistory.begin(), vehicle.velocityHistory.end(),
                [&](const auto& sample) {
                    return now - sample.time <= std::chrono::milliseconds(220) &&
                        game::erangel::possibleHardVehicleLanding(sample.velocity, velocity);
                }))) {
            if (const auto floor = battleRoyaleGroundHeight_(position.x,position.y,position.z))
                groundContact = position.z >= *floor - 70.f && position.z <= *floor + 180.f;
        }
        game::erangel::observeVehicleCollision(vehicle,velocity,now,battleRoyaleVehiclePlayer_,groundContact);
    } else {
        // The receive interval can shrink or grow under packet jitter.
        // A guessed speed is usable for presentation, never for impact damage.
        vehicle.velocityHistory.clear();
    }
    vehicle.velocity = velocity;
    const auto horizontalDistance = std::hypot(dx, dy);
    if (hasRotation) {
        vehicle.spot.pitch = rotation[0];
        vehicle.spot.yaw = rotation[1];
        vehicle.spot.roll = rotation[2];
    } else if (horizontalDistance > 25.f) {
        const float travelYaw = std::atan2(dy, dx) * (180.f / 3.14159265f);
        const float difference = std::remainder(travelYaw - vehicle.spot.yaw, 360.f);
        // A reversing car still faces forward, including when the driver exits.
        vehicle.spot.yaw = travelYaw + (std::abs(difference) > 90.f ? 180.f : 0.f);
    }
    const auto speed = std::hypot(velocity.x,velocity.y);
    auto proposed = vehicle.spot;
    proposed.location = position;
    vehicle.spot = oldPose;
    const auto contacts = battleRoyaleVehicleMotionConstraint_
        ? battleRoyaleVehicleMotionConstraint_(vehicle,proposed,velocity)
        : game::erangel::VehicleMotionResult{proposed,velocity};
    vehicle.spot = proposed;
    if (hasVelocity && (distance >= 1.f || !contacts.pawnContacts.empty()) &&
        (speed >= 650.f || (speed >= 20.f && !contacts.pawnContacts.empty())) &&
        vehicle.type != game::erangel::VehicleType::Boat) {
        game::erangel::VehicleTravel travel{old,position,speed,battleRoyaleVehiclePlayer_,
            oldPose,proposed,true,contacts.pawnContacts,now};
        if (vehicle.travel.size() < 16) vehicle.travel.push_back(std::move(travel));
        else if (!contacts.pawnContacts.empty()) vehicle.travel.back()=std::move(travel);
    }
    vehicle.spot.location = position;
    vehicle.lastMove = now;
    const auto tank = game::erangel::vehicleSpec(vehicle.type).fuel;
    vehicle.fuel = game::training::vehicleFuelAfterTravel(vehicle.fuel,tank,distance);
    ++vehicle.revision;
}

void UeNetConnection::handleBattleRoyaleVehicle(const Bunch& bunch, BitReader& reader) {
    const bool driverUpdate = battleRoyaleVehicleSeat_ == 0 && bunch.chIndex == battleRoyaleVehicleChannel_;
    if (!battleRoyaleVehicleAccess_ || !nativePlayer_ || (!driverUpdate && bunch.chIndex != 2) ||
        bunch.hasPackageMapExports || bunch.partial) return;
    while (!reader.isError() && reader.bitsLeft() >= 10) {
        const bool properties = reader.readBit(), actor = reader.readBit();
        ClientObjectReference component;
        if (!actor && !readClientObjectReference(reader, component)) return;
        const auto bits = reader.readIntPacked();
        if (reader.isError() || bits > reader.bitsLeft()) return;
        if (!properties) {
            BitReader data = reader;
            data.setNumBits(reader.posBits() + bits);
            if (driverUpdate && actor) {
                auto& vehicle=*battleRoyaleVehicleReplicas_.at(bunch.chIndex).vehicle;
                if (vehicle.riders[0] == battleRoyaleVehiclePlayer_ &&
                    game::erangel::vehicleEngineRunning(vehicle)) {
                    const auto spec=game::erangel::vehicleSpec(vehicle.type);
                    const int layout=(vehicle.type == game::erangel::VehicleType::Boat)?22:
                        spec.checksum==0x4aeeffcbu?27:24;
                    while(!data.isError() && !data.atEnd()) {
                        const auto field=data.readIntWrapped(layout);
                        const auto size=data.readIntPacked();
                        if(data.isError() || size>data.bitsLeft())break;
                        const auto end=data.posBits()+size;
                        auto args=data;args.setNumBits(end);
                        if(field==19) { // STExtraVehicleBase::ServerSetBoosting
                            const bool boosting=args.readBit() && args.readBit();
                            if(!args.isError() && args.atEnd() && vehicle.controls.boosting!=boosting) {
                                vehicle.controls.boosting=boosting;++vehicle.revision;
                            }
                        }
                        data.skipBits(end-data.posBits());
                    }
                }
            } else if (driverUpdate && (component.guid == battleRoyaleVehicleReplicas_.at(bunch.chIndex).sync ||
                                 component.path == "VehicleSync")) {
                moveBattleRoyaleVehicle(data);
            } else if (driverUpdate && (component.guid == battleRoyaleVehicleReplicas_.at(bunch.chIndex).movement ||
                                       component.path == "MovementComp")) {
                auto& vehicle=*battleRoyaleVehicleReplicas_.at(bunch.chIndex).vehicle;
                if (!(vehicle.type == game::erangel::VehicleType::Boat) &&
                    vehicle.riders[0] == battleRoyaleVehiclePlayer_ &&
                    game::erangel::vehicleEngineRunning(vehicle)) {
                    while(!data.isError() && !data.atEnd()) {
                        const auto field=data.readIntWrapped(6);
                        const auto size=data.readIntPacked();
                        if(std::getenv("LITE_CPP_VEHICLE_AUDIO_TRACE"))
                            ogbg::log::info("vehicle-audio","Driver movement RPC field="+
                                std::to_string(field)+" parameterBits="+std::to_string(size));
                        if(data.isError() || size>data.bitsLeft())break;
                        const auto end=data.posBits()+size;
                        auto args=data;args.setNumBits(end);
                        if(field==3) { // WheeledVehicleMovementComponent::ServerUpdateState
                            auto next=vehicle.controls;
                            next.steer=args.readBit()?args.readFloat():0.f;
                            next.throttle=args.readBit()?args.readFloat():0.f;
                            next.brake=args.readBit()?args.readFloat():0.f;
                            next.handbrake=args.readBit()?args.readFloat():0.f;
                            next.gear=args.readBit()?args.readInt32():0;
                            if(!args.isError() && args.atEnd() && next.valid() && next!=vehicle.controls) {
                                vehicle.controls=next;++vehicle.revision;
                                if(std::getenv("LITE_CPP_VEHICLE_AUDIO_TRACE"))
                                    ogbg::log::info("vehicle-audio","Native driver controls throttle="+
                                        std::to_string(next.throttle)+" brake="+std::to_string(next.brake)+
                                        " gear="+std::to_string(next.gear));
                            }
                        }
                        data.skipBits(end-data.posBits());
                    }
                }
            } else if (bunch.chIndex == 2 && (component.guid == playerObjects_.vehicleUser ||
                                               component.path == "BP_VehicleUser")) {
                const auto field = data.readIntWrapped(18);
                const auto size = data.readIntPacked();
                if (data.isError() || size > data.bitsLeft()) return;
                data.setNumBits(data.posBits() + size);
                if (field == 7) {
                    ClientObjectReference vehicleRef;
                    if (data.readBit() && !readClientObjectReference(data, vehicleRef)) return;
                    game::training::readVehicleSeatType(data); // Consume the native request; choose the nearest free door.
                    if (data.isError() || !data.atEnd()) return;
                    // Repeated boarding requests for a vehicle must never eject its driver.
                    // A toggle with no vehicle reference still acts as an exit.
                    if (battleRoyaleVehicleChannel_ && !vehicleRef.guid)
                        switchBattleRoyaleSeat(battleRoyaleVehicleChannel_, -1);
                    if (!battleRoyaleVehicleChannel_ && vehicleRef.guid) {
                        for (const auto& [channel, replica] : battleRoyaleVehicleReplicas_) {
                            if (replica.actor != vehicleRef.guid || replica.suspended) continue;
                            const auto& vehicle = *replica.vehicle;
                            const game::BattleRoyaleRound::Position approach{
                                trainingClientLocation_[0], trainingClientLocation_[1], trainingClientLocation_[2]};
                            const int selected = game::erangel::nearestFreeVehicleSeat(
                                vehicle.spot, vehicle.type, vehicle.riders, approach);
                            if (selected >= 0) switchBattleRoyaleSeat(channel, selected);
                            break;
                        }
                    }
                } else if (field == 9 && battleRoyaleVehicleChannel_) {
                    switchBattleRoyaleSeat(battleRoyaleVehicleChannel_, -1);
                } else if ((field == 5 || field == 6) && battleRoyaleVehicleChannel_) {
                    const auto& vehicle = *battleRoyaleVehicleReplicas_.at(battleRoyaleVehicleChannel_).vehicle;
                    const int seats = game::erangel::vehicleSpec(vehicle.type).seats;
                    int seat = -1;
                    if (field == 6) {
                        seat = data.readBit() ? data.readInt32() : 0;
                    } else if (seats > 1) {
                        for (int offset = 1; offset < seats; ++offset) {
                            const int candidate = (battleRoyaleVehicleSeat_ + offset) % seats;
                            if (!vehicle.riders[candidate]) {
                                seat = candidate;
                                break;
                            }
                        }
                    }
                    if (!data.isError() && data.atEnd() && seat >= 0) switchBattleRoyaleSeat(battleRoyaleVehicleChannel_, seat);
                }
            }
        }
        reader.skipBits(bits);
    }
}

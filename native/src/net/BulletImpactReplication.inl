// Included inside ogbg::net. World-impact cues never authorize damage.
void UeNetConnection::inspectBulletImpacts(const Bunch& bunch,BitReader reader) {
    if (!nativePlayer_ || bunch.partial || bunch.hasPackageMapExports ||
        bunch.chIndex != trainingWeaponChannel_ || !trainingWeaponGuid_) return;
    if (bunch.hasMustBeMappedGuids) {
        const auto low=reader.readUInt8(),high=reader.readUInt8();
        const unsigned count=low+(unsigned(high)<<8);
        if (reader.isError() || count>1024) return;
        for(unsigned i=0;i<count&&!reader.isError();++i)reader.readIntPacked();
        if(reader.isError())return;
    }
    while (!reader.isError() && reader.bitsLeft() >= 10) {
        const bool properties=reader.readBit()!=0,actor=reader.readBit()!=0;
        ClientObjectReference component;
        if (!actor && !readClientObjectReference(reader,component)) return;
        const auto size=reader.readIntPacked();
        if (reader.isError() || size>reader.bitsLeft()) return;
        const auto end=reader.posBits()+size;
        if (!properties && !actor && component.path=="TslBallisticsComp1" &&
            (!component.outer || component.outer->guid==trainingWeaponGuid_)) {
            auto block=reader;
            block.setNumBits(end);
            observeBulletImpact(block,bunch.chIndex);
        }
        reader.skipBits(end-reader.posBits());
    }
}

void UeNetConnection::observeBulletImpact(BitReader payload,int channel) {
    if (channel!=trainingWeaponChannel_ || !trainingWeaponGuid_ ||
        !trainingWeaponInstance_ || trainingHealth_<=0.f || trainingWeaponHolstered_) return;
    auto probe=payload;
    const auto field=probe.readIntWrapped(18);
    const auto bits=probe.readIntPacked();
    if (probe.isError() || bits!=probe.bitsLeft()) return;
    const auto now=std::chrono::steady_clock::now();
    if (field==8 || field==9) {
        if (bits!=33 || !probe.readBit()) return;
        const auto attack=probe.readUInt32();
        if (!probe.isError() && probe.atEnd() && trainingFiring_ && !trainingReloading_) {
            const auto elapsed=std::chrono::duration<float>(now-trainingFireStart_).count();
            const bool admitted = impactAdmission_.fire(trainingWeaponGuid_,attack,trainingWeaponItemId_,now,
                trainingFireStart_,unsigned((std::max)(0,trainingFireInitial_)),
                unsigned((std::max)(0,game::training::weaponShotBudget(trainingWeaponItemId_,elapsed))));
            // Water is a non-blocking local effect in the stock client; it has
            // no world-hit RPC. Reconstruct only from a new admitted real shot.
            if (admitted && waterImpactProbe_ && trainingHasClientMove_ && trainingHasClientView_ &&
                trainingWeaponItemId_ != 107001 && impactEvents_.size() < 128) {
                if (auto water = waterImpactProbe_(attack,trainingClientLocation_,trainingClientView_)) {
                    // Stock blocking hits can arrive after the fire RPC. Wait
                    // for those before adding a sea cue, including native rock
                    // meshes absent from the server's structure-only triangle set.
                    if (pendingWaterImpacts_.size() < 128) {
                        const auto wait = std::chrono::milliseconds(int(std::clamp(
                            350.f + watchRttMs_.value_or(0.f)*2.f,350.f,1800.f)));
                        pendingWaterImpacts_.push_back({trainingWeaponGuid_,std::move(*water),now+wait});
                    }
                }
            }
        }
        return;
    }
    if (field!=4 || impactEvents_.size()>=128 || !trainingHasClientMove_) return;
    std::vector<game::impact::Event> events;
    if (!game::impact::list(payload,events)) return;
    for (auto& event:events) {
        if (impactEvents_.size()>=128) break;
        const auto& h=event.hit;
        const auto originDistance=std::hypot(h.traceStart[0]-trainingClientLocation_[0],
            h.traceStart[1]-trainingClientLocation_[1],h.traceStart[2]-trainingClientLocation_[2]);
        const auto shotDistance=std::hypot(h.point[0]-h.traceStart[0],
            h.point[1]-h.traceStart[1],h.point[2]-h.traceStart[2]);
        if (!std::isfinite(originDistance) || !std::isfinite(shotDistance) ||
            originDistance>1500.f || shotDistance>150000.f) continue;
        if (!impactAdmission_.impact(trainingWeaponGuid_,event.attack,
            int(std::lround(h.point[0])),int(std::lround(h.point[1])),int(std::lround(h.point[2])),now)) continue;
        for(auto* object:{&event.hit.material,&event.hit.actor,&event.hit.component})
            if(object->tailGuid>1){
                std::vector<std::string> path;
                if(game::impact::materialHierarchy(objectIds_,object->tailGuid,path,0)) {
                    if(std::getenv("LITE_CPP_IMPACT_TRACE") && !object->path.empty())
                        ogbg::log::info("impact","Completed partial world reference tail="+
                            std::to_string(object->tailGuid)+" prefix="+std::to_string(object->path.size())+
                            " inherited="+std::to_string(path.size()));
                    for(const auto& part:path)object->path.push_back({part,0});
                }
            }
        // A genuine blocking native world hit in front of the sea vetoes the
        // pending non-blocking surface cue. Keep underwater terminal hits.
        for (auto it=pendingWaterImpacts_.begin();it!=pendingWaterImpacts_.end();) {
            if (it->weapon==trainingWeaponGuid_ && it->event.attack==event.attack &&
                h.point[2] > it->event.hit.point[2] - 10.f &&
                shotDistance <= it->event.distance + 150.f) {
                if (std::getenv("LITE_CPP_IMPACT_TRACE"))
                    ogbg::log::info("impact","Water surface vetoed by native blocking hit attack="+std::to_string(event.attack));
                it=pendingWaterImpacts_.erase(it);
            } else ++it;
        }
        if (std::getenv("LITE_CPP_IMPACT_TRACE"))
            ogbg::log::info("impact","Accepted world impact attack="+std::to_string(event.attack)+
                " point="+std::to_string(h.point[0])+","+std::to_string(h.point[1])+","+std::to_string(h.point[2]));
        impactEvents_.push_back(std::move(event));
    }
}

void UeNetConnection::cancelWaterImpact(std::uint32_t attack) {
    pendingWaterImpacts_.erase(std::remove_if(pendingWaterImpacts_.begin(),pendingWaterImpacts_.end(),
        [&](const auto& pending){return pending.event.attack==attack;}),pendingWaterImpacts_.end());
}

std::vector<game::impact::Event> UeNetConnection::takeBulletImpacts() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto now=std::chrono::steady_clock::now();
    for (auto it=pendingWaterImpacts_.begin();it!=pendingWaterImpacts_.end();) {
        if (now < it->ready) {++it;continue;}
        const auto& p=it->event.hit.point;
        if (impactEvents_.size()<128 && impactAdmission_.impact(it->weapon,it->event.attack,
                int(std::lround(p[0])),int(std::lround(p[1])),int(std::lround(p[2])),now)) {
            if (std::getenv("LITE_CPP_IMPACT_TRACE"))
                ogbg::log::info("impact","Server-checked water surface attack="+std::to_string(it->event.attack)+
                    " point="+std::to_string(p[0])+","+std::to_string(p[1])+","+std::to_string(p[2]));
            impactEvents_.push_back(std::move(it->event));
        }
        it=pendingWaterImpacts_.erase(it);
    }
    return std::exchange(impactEvents_,{});
}

bool UeNetConnection::receiveBulletImpact(const game::impact::Event& event,unsigned sourceId) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (closed_ || !nativePlayer_ || !playerObjects_.pawn || !trainingHasClientMove_) return true;
    if (std::hypot(event.hit.point[0]-trainingClientLocation_[0],event.hit.point[1]-trainingClientLocation_[1],
        event.hit.point[2]-trainingClientLocation_[2])>18000.f) return true;
    const auto sourcePawn=impactSourcePawn(sourceId);
    if (!sourcePawn || sourcePawn==playerObjects_.pawn) return true;
    const auto now=std::chrono::steady_clock::now();
    if (impactOutputWindow_==decltype(now){} || now-impactOutputWindow_>=std::chrono::seconds(1)) {
        impactOutputWindow_=now;impactOutputCount_=0;
    }
    if (impactOutputCount_>=256) return true;
    ++impactOutputCount_;
    constexpr int channel=8999; // Reserved below the weapon channel range.
    Bunch update;update.chIndex=channel;update.chType=kChTypeActor;update.reliable=true;
    if (!impactEmitterActor_) {
        const auto* rifle=game::training::rifle(101004);
        if (!rifle) return false;
        const auto package=objectIds_.named(0,rifle->package,false);
        const auto archetype=objectIds_.named(package,rifle->archetype,false);
        const auto actor=objectIds_.named(0,"ServerImpactCueEmitter",true);
        const auto component=objectIds_.named(actor,"TslBallisticsComp1",true);
        if (!package || !archetype || !actor || !component) return false;
        auto exports=update;exports.hasPackageMapExports=true;
        if (!queueBunch(exports,[&](BitWriter& w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(archetype);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(rifle->package);w.writeUInt32(0);w.writeString(rifle->archetype);w.writeUInt32(rifle->checksum);})) return false;
        game::weapon::State state;state.actor=actor;state.archetype=archetype;state.pawn=sourcePawn;
        auto open=update;open.open=true;open.hasMustBeMappedGuids=true;
        if (!queueBunch(open,[&](BitWriter& w){game::inventory::u16(w,1);w.writeIntPacked(archetype);game::weapon::initial(w,state);})) return false;
        if (!queueBunch(exports,[&](BitWriter& w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(component);w.writeUInt8(7);w.writeIntPacked(actor);w.writeUInt8(0);w.writeString("TslBallisticsComp1");w.writeUInt32(0xbf9c15c6u);})) return false;
        impactEmitterActor_=actor;impactEmitterComponent_=component;impactEmitterOwner_=sourcePawn;
    }
    if (impactEmitterOwner_!=sourcePawn) {
        if (!queueBunch(update,[&](BitWriter& w){BitWriter p(128);p.writeBit(0);p.writeIntPacked(11);p.writeIntPacked(sourcePawn);p.writeIntPacked(12);p.writeIntPacked(sourcePawn);p.writeIntPacked(0);game::weapon::content(w,p,true);})) return false;
        impactEmitterOwner_=sourcePawn;
    }
    // Only exact original physical-material packages may cross connections.
    // Foreign GUIDs and client checksums are discarded. The native effect also
    // needs its real already placed world component; a null hit actor silently
    // suppresses playback, even when the RPC itself arrives correctly.
    std::uint32_t material=0;
    const auto& path=event.hit.material.path;
    if (path.size()==2 && game::impact::nativeMaterial(path[1].name,path[0].name)) {
        const auto package=objectIds_.named(0,path[1].name,false);
        material=objectIds_.named(package,path[0].name,false);
        if (!impactExports_.count(material)) {
            auto exports=update;exports.hasPackageMapExports=true;
            if (!queueBunch(exports,[&](BitWriter& w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(material);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(path[1].name);w.writeUInt32(0);w.writeString(path[0].name);w.writeUInt32(0);})) return false;
            impactExports_.insert(material);
        }
    }
    struct WorldExport {std::uint32_t guid,outer;std::string name;};
    std::vector<WorldExport> pending;
    const auto worldReference=[&](const game::impact::Object& object)->std::uint32_t {
        const auto& parts=object.path;
        if(parts.size()<2 || parts.size()>7 || impactExports_.size()>4096) return 0;
        if(!game::impact::nativeWorldPackage(parts.back().name)) return 0;
        for(std::size_t i=0;i<parts.size();++i){
            const auto& name=parts[i].name;
            if(name.empty() || name.size()>256 || name.find("..")!=std::string::npos ||
                name.rfind("Default__",0)==0) return 0;
            for(unsigned char c:name)
                if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'||
                    (i+1==parts.size()&&c=='/'))) return 0;
        }
        std::uint32_t outer=0;
        for(auto it=parts.rbegin();it!=parts.rend();++it){
            const auto guid=objectIds_.named(outer,it->name,false);
            if(!guid) return 0;
            if(!impactExports_.count(guid) && std::none_of(pending.begin(),pending.end(),[&](const auto& e){return e.guid==guid;}))
                pending.push_back({guid,outer,it->name});
            outer=guid;
        }
        return outer;
    };
    const auto hitActor=worldReference(event.hit.actor);
    const auto hitComponent=worldReference(event.hit.component);
    if(!pending.empty()){
        auto exports=update;exports.hasPackageMapExports=true;
        if(!queueBunch(exports,[&](BitWriter& w){w.writeBit(0);w.writeUInt32(static_cast<std::uint32_t>(pending.size()));for(const auto& e:pending){w.writeIntPacked(e.guid);w.writeUInt8(5);w.writeIntPacked(e.outer);if(e.outer)w.writeUInt8(0);w.writeString(e.name);w.writeUInt32(0);}}))return false;
        for(const auto& e:pending)impactExports_.insert(e.guid);
    }
    BitWriter args(1536);args.writeBit(1);
    if (!game::impact::hit(args,event.hit,material,hitActor,hitComponent)) return false;
    BitWriter rpc(1792);rpc.writeIntWrapped(17,18);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());
    if (rpc.isError()) return false;
    const bool queued=queueBunch(update,[&](BitWriter& w){w.writeBit(0);w.writeBit(0);w.writeIntPacked(impactEmitterComponent_);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));w.serializeBits(rpc.data(),rpc.numBits());});
    if (queued && std::getenv("LITE_CPP_IMPACT_TRACE"))
        ogbg::log::info("impact","Native cue queued point="+std::to_string(event.hit.point[0])+","+
            std::to_string(event.hit.point[1])+","+std::to_string(event.hit.point[2])+" material="+
            std::to_string(material)+" sourcePawn="+std::to_string(sourcePawn));
    return queued;
}

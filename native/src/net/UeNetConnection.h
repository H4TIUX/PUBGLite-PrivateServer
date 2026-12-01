#pragma once
#include "game/BulletImpactWire.h"
#include "game/BulletImpactAdmission.h"
#include "game/BulletImpactMaterials.h"
#include "game/BulletImpactWorldPackages.h"
#include <array>

#include "game/ErangelBattleRoyale.h"
#include "game/ErangelDoors.h"
#include "game/ErangelVehicleState.h"
#include "game/VehicleHitValidation.h"
#include "game/TerrainRecovery.h"
#include <optional>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <map>
#include <string>
#include <vector>
#include <set>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>

#include "net/UeBitStream.h"
#include "net/UdpServer.h"
#include "net/NetObjectIds.h"
#include "net/ObjectReferenceWire.h"
#include "net/ReliableAckBarrier.h"
#include "game/TrainingItemSounds.h"
#include "net/ReliablePartialBunch.h"
#include "game/TrainingHeightfield.h"
#include "game/TrainingProjectileMotion.h"
#include "game/TrainingTriangleCollision.h"
#include "game/TrainingCapsuleCollision.h"
#include "game/TrainingBurnState.h"
#include "game/TrainingHealth.h"
#include "game/FfaHitCandidate.h"
#include "game/FfaFallDamage.h"
#include "game/FfaMeleeAttack.h"
#include "game/FfaRemoteMotion.h"
#include "game/ErangelObserverPresentation.h"
#include "game/TrainingVaultWire.h"
#include "game/FfaDeathBoxMovement.h"
#include "game/FfaDeathBoxLoot.h"
#include "game/FfaRemoteWeaponWire.h"
#include "game/FfaRemoteCombatWire.h"
#include "core/WeaponBehaviorWatch.h"

namespace ogbg::game::inventory { struct Item; struct ItemId; }
namespace ogbg::game { class MatchHost; }

namespace ogbg::net {

// One peer of the game port once the stateless handshake passed, i.e. the connected half of the
// stream. Framing, sequencing, acks and the bunch grammar are ported from
// research/netconnection_418.cpp (ReceivedPacket :969-1344, WriteBitsToSendBuffer :1346-1420,
// SendAck :1461-1509, SendRawBunch :1512-1556, FlushNet :745-783) and
// research/datachannel_418.cpp:1006 (ChSequence = ++OutReliable[ChIndex]).
//
// Wire shape of one datagram, verified bit for bit against the Lite client's own packets:
//
//   [connection tag 4 B][AES bit = 0][handshake bit = 0]
//   [PacketId 14b][entry][entry]...[connection term bit = 1][handler term bit = 1]
//   [zero padding to a byte]
//
// where an entry is either an ack (1 + PacketId 14b + frame-time bit + packed kB/s) or a bunch
// (header below + its payload). The two trailing ones are written by two different layers -
// netconnection_418.cpp:781 and packethandler_418.cpp:459-464 - and the client trims them in
// Incoming_Internal (:327-352) and ReceivedRawPacket (:699-715); a datagram with a single one
// loses a content bit on the second trim and is discarded.
//
// The 4-byte tag is two little-endian int16: the sender's own InPacketId and OutPacketId as they
// were right after InitSequence, i.e. a per-connection constant. The client's packets carry
// [ServerSequence-1][ClientSequence] while ours must carry [ClientSequence-1][ServerSequence];
// an empty keepalive (tag + handler bits + PacketId + the two term bits = 50 bits) is what pins
// the layout down, since its last byte can only be non-zero with both term bits present.
//
// Bunch header: IsAck(1) bOpenOrClose(1) [bOpen bClose [bDormant]] bIsReplicationPaused(1)
// bReliable(1) ChIndex(wrapped 10240) bHasPackageMapExports(1) bHasMustBeMappedGUIDs(1) bPartial(1)
// [ChSequence wrapped 4096] [bPartialInitial bPartialFinal] [ChType wrapped 8]
// BunchDataBits(wrapped kMaxBunchDataBits).
//
// No wrapped field has a fixed width: WriteIntWrapped stops as soon as the value accumulated so far
// plus the next mask reaches the modulus (bitwriter_418.cpp:135-158) and SerializeInt reads with the
// same rule (bitreader_418.h:59-86), which is what makes the field self-delimiting. ChSequence 4096
// is what the captured client packets decode cleanly with; stock 4.18 uses MAX_CHSEQUENCE 1024.
class UeNetConnection {
    friend class game::MatchHost;
#ifdef OGBG_WEAPON_WATCH_TEST
    friend struct WeaponBehaviorTest;
#endif
public:
    void setMatchWeaponSkins(const std::map<int,int>& selected) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        matchWeaponSkins_=selected;
    }

    // Control channel message ids, research/datachannel_418.h:379-396.
    enum MessageType : unsigned char {
        NMT_Hello = 0,
        NMT_Welcome = 1,
        NMT_Upgrade = 2,
        NMT_Challenge = 3,
        NMT_Netspeed = 4,
        NMT_Login = 5,
        NMT_Failure = 6,
        NMT_Join = 9,
        NMT_JoinSplit = 10,
        NMT_Skip = 12,
        NMT_Abort = 13,
        NMT_PCSwap = 15,
        NMT_ActorChannelFailure = 16,
        NMT_DebugText = 17,
        NMT_NetGUIDAssign = 18,
        NMT_SecurityViolation = 19,
        NMT_GameSpecific = 20,
        NMT_EncryptionAck = 21,
    };

    static constexpr std::int32_t kMaxPacketId = 16384;      // MAX_PACKETID
    static constexpr std::int32_t kMaxChannels = 10240;      // MAX_CHANNELS
    static constexpr std::int32_t kMaxChSequence = 4096;     // 12-bit ChSequence on the wire
    // BunchDataBits is WriteIntWrapped(Bunch.GetNumBits(), UNetConnection::MaxPacket * 8)
    // (netconnection_418.cpp:1556, read back at :1153). Lite's MaxPacket is 1228 (0x4cc),
    // giving MaxPacket * 8 = 9824 wire modulus for both inbound and outbound bunch lengths.
    static constexpr std::int32_t kMaxBunchDataBits = 9824;
    static constexpr std::int32_t kClientBunchDataMax = 9824;
    static constexpr std::int32_t kChTypeMax = 8;            // CHTYPE_MAX
    static constexpr std::int32_t kChTypeControl = 1;        // CHTYPE_Control
    static constexpr std::int32_t kChTypeActor = 2;          // CHTYPE_Actor, channel_418.h:21-31
    static constexpr std::size_t kPeerHeaderBytes = 4;       // Lite's per-connection datagram tag

    // An empty datagram goes out once the connection has been silent this long: FlushNet sends when
    // the buffer holds bits or when Driver->Time - LastSendTime > Driver->KeepAliveTime
    // (netconnection_418.cpp:755), and Lite runs KeepAliveTime=0.2
    // (game_ini/Engine/Config/BaseEngine.ini, [/Script/OnlineSubsystemUtils.IpNetDriver]).
    // On the wire the keepalive is a 3-byte datagram ending in 0x03 - packet id, then both
    // termination bits, then zero padding. The engine sent 16 of them at 200 ms intervals while the
    // client loaded the map in the captured session, and the client acked every single one.
    static constexpr double kKeepAliveSeconds = 0.2;

    // One outgoing bunch: the flags SendRawBunch puts in front of the payload. queueBunch fills in
    // chSequence from the per-channel reliable counter, so a caller only names the channel, the
    // type and the flags it wants.
    enum class BodieRoundMessage { None, FinishedPhase, Results };
    struct Bunch {
        bool open = false;
        bool close = false;
        bool dormant = false;
        bool observerImmediate = false;
        bool observerFollowOnly = false;
        bool reliable = false;
        bool partial = false;
        // Only meaningful with partial. A bunch split in pieces carries bOpen on the first piece and
        // the flags that close the merge on the last one; the client re-joins them by these bits
        // (netconnection_418.cpp:1150-1151, datachannel_418.cpp:456-549).
        bool partialInitial = false;
        bool partialFinal = false;
        bool hasPackageMapExports = false;
        bool hasMustBeMappedGuids = false;
        std::int32_t chIndex = 0;
        std::int32_t chType = 0;
        std::int32_t chSequence = 0;
        std::int32_t dataBits = 0;
        int ffaResultTraceRank = 0;
        BodieRoundMessage bodieRoundMessage = BodieRoundMessage::None;
        unsigned bodieRoundGeneration = 0;
    };

    using SendDatagram =
        std::function<udp::DatagramResult(const unsigned char* data, std::size_t numBytes,
                                          const sockaddr_in& peer)>;
    using ControlListener = std::function<void(UeNetConnection& connection, MessageType type,
                                               BitReader& payload)>;

    UeNetConnection(sockaddr_in peer, std::string address, SendDatagram send);

    // Both sequences come from the handshake cookie; this is UNetConnection::InitSequence
    // (netconnection_418.cpp:289-317) with IncomingSequence = the peer's sequence and
    // OutgoingSequence = ours.
    void initSequences(std::int32_t clientSequence, std::int32_t serverSequence);

    void setControlListener(ControlListener listener) { listener_ = std::move(listener); }

    // Feed one received datagram. Returns false when it turns out not to be a connected game
    // packet, which leaves the caller free to hand it to the handshake component instead.
    bool onDatagram(const std::vector<unsigned char>& datagram);

    // Reliable control bunch on channel 0; parameters are appended after the message type byte,
    // in the order FNetControlMessage<>::Send writes them.
    bool queueControlMessage(MessageType type, const std::function<void(BitWriter&)>& parameters);

    // Any bunch on any channel. payloadBits writes the body into a scratch buffer whose size then
    // becomes BunchDataBits, so a body that does not fit fails here instead of on the peer. The
    // bunch is queued, not sent: everything still shares one datagram until the next flush, which
    // is how the engine's FlushNet packs a packet (netconnection_418.cpp:1346-1420).
    bool queueBunch(Bunch bunch, const std::function<void(BitWriter&)>& payloadBits);

    void queueAck(std::int32_t ackPacketId);
    // Explicit server-side fixture for the no-client-modification equip test.
    bool testTrainingEquip() { std::lock_guard<std::recursive_mutex> lock(mutex_); trainingPickupItems_[0]=101004; return grantTrainingWeapon(0); }
    bool testTrainingInventoryFixture(int itemId, int quantity);
    bool testTrainingLook(float pitch=-40.f,float yaw=180.f,bool reliable=true,bool observerFollowOnly=false);
    bool sendPeriverkaFightStart();
    void setPeriverkaSpawnReservation(std::function<std::size_t(std::size_t)> reserve){
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        periverkaSpawnReservation_=std::move(reserve);
    }
    void schedulePeriverkaFightStart(){
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        periverkaFightSpawnPending_=true;
        bodiePreparationGateSeat_.reset();
    }
    void setBodiePreparationGate(std::optional<std::size_t> physicalSeat);
    void resetBodieResultDelivery();
    std::chrono::steady_clock::time_point bodieFinishedPhaseDeliveredAt() const;
    std::chrono::steady_clock::time_point bodieResultDeliveredAt() const;
    bool testSchedulePeerMove(float dx,float dy,float dz=0.f){
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if(!std::getenv("LITE_CPP_TEST_REMOTE_FIXTURE")||!nativePlayer_||!trainingHasClientMove_)return false;
        const float limit=std::getenv("LITE_CPP_MATCH_ERANGEL_BR")&&std::getenv("LITE_CPP_TEST_PRIVATE_BR_POSITION")?800000.f:300.f;
        if(!periverkaPositionResolved_&&limit==300.f)return false;
        if(!std::isfinite(dx)||!std::isfinite(dy)||!std::isfinite(dz)||std::abs(dx)>limit||std::abs(dy)>limit||std::abs(dz)>(limit==300.f?4000.f:limit))return false;
        // Optional vertical placement starts a genuine client-physics fall;
        // it does not inject damage or change the health/velocity estimator.
        periverkaTestPosition_[0]=trainingClientLocation_[0]+dx;periverkaTestPosition_[1]=trainingClientLocation_[1]+dy;periverkaTestPosition_[2]=trainingClientLocation_[2]+dz;
        periverkaTestMovePending_=true;periverkaFightSpawnPending_=true;return true;
    }
    bool testTrainingOpticRemove();
    bool testTrainingItemDrop(int itemId, int count);
    bool testTrainingAmmoDrop(int quantity);
    bool testTrainingAmmoPickup(int quantity);
    bool testTrainingWeaponDrop();
    bool testTrainingWeaponPickup();
    bool testTrainingEquipmentPickup(int itemId);
    bool testTrainingEquipmentRestore(int itemId);
    bool testTrainingAttachmentEquip(int itemId);
    bool testTrainingDamage(float amount);
    bool testTrainingCapsule(float radius,float halfHeight);
    void tickTrainingWeapon();
    void inspectBulletImpacts(const Bunch& bunch,BitReader reader);
    void observeBulletImpact(BitReader payload,int channel);
    using WaterImpactProbe = std::function<std::optional<game::impact::Event>(
        std::uint32_t, const float (&)[3], std::uint32_t)>;
    void setWaterImpactProbe(WaterImpactProbe probe) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        waterImpactProbe_ = std::move(probe);
    }
    std::vector<game::impact::Event> takeBulletImpacts();
    bool receiveBulletImpact(const game::impact::Event& event,unsigned sourceId);
    std::uint32_t impactSourcePawn(unsigned sourceId) const;

    struct PlayerObjects {
        std::uint32_t controller=2,pawn=4,backpack=8,backpackClass=7,movement=16,avatar=0,state=0,vehicleUser=0;
        std::uint64_t inventoryInstance=61;
    };
    // Called for every replayed actor-open bunch so vehicles/targets can be found by NetGUID.
    void registerReplayActor(std::int32_t channel,const unsigned char* payload,std::size_t bits,unsigned flags);
    void registerNativeTarget(std::uint32_t guid,std::int32_t channel);
    void tickWorldActors();
    std::uint32_t allocateObject(std::uint32_t outer,const std::string& name,bool dynamic) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);return objectIds_.named(outer,name,dynamic);
    }
    bool beginNativeObjects(){std::lock_guard<std::recursive_mutex> lock(mutex_);return objectIds_.useFreshNamespace();}
    bool nativeControllerReady()const{std::lock_guard<std::recursive_mutex> lock(mutex_);return nativeControllerReady_;}
    bool nativePossessionReady()const{std::lock_guard<std::recursive_mutex> lock(mutex_);return nativePossessionReady_;}
    void setPlayerObjects(const PlayerObjects& objects) {std::lock_guard<std::recursive_mutex> lock(mutex_);playerObjects_=objects;nativePlayer_=true;}
    void setObserverOnly() { std::lock_guard<std::recursive_mutex> lock(mutex_); observerOnly_ = true; }
    enum class ObserverCameraMode { Fixed, Free, Player, Follow };
    void beginObserverPresentation(std::array<float,3> start) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        observerCameraMode_ = ObserverCameraMode::Free;
        observerLocation_ = start;
        observerPlaybackEnabled_ = true;
    }
    bool advanceObserverPresentation(std::chrono::steady_clock::time_point now);
    ObserverCameraMode observerCameraMode() {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        return observerCameraMode_;
    }
    std::uint32_t takeRequestedObserverActor() {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        const auto actor = requestedObserverActor_;
        requestedObserverActor_ = 0;
        return actor;
    }
    void confirmObserverTarget() {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        observerCameraMode_ = requestedObserverMode_;
    }
    std::optional<std::uint8_t> observerPing() const {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        return observerPing_;
    }
    std::optional<std::array<float, 3>> recentPlayerCamera(std::chrono::steady_clock::time_point now) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if (now - playerCameraTime_ > std::chrono::seconds(1)) return std::nullopt;
        return playerCameraLocation_;
    }
    std::optional<std::array<float, 3>> freeObserverLocation() {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        return observerCameraMode_ == ObserverCameraMode::Free ? observerLocation_ : std::nullopt;
    }
    int takeObserverStep() {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        const int step = observerStep_;
        observerStep_ = 0;
        if (step) observerCameraMode_ = ObserverCameraMode::Player;
        return step;
    }
    bool adoptBattleRoyalePawn(std::uint32_t pawn, std::uint32_t movement, std::uint32_t avatar, int channel) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if (!nativePlayer_ || !pawn || !movement || !avatar || channel >= kMaxChannels) return false;
        playerObjects_.pawn = pawn;
        playerObjects_.movement = movement;
        playerObjects_.avatar = avatar;
        trainingPawnChannel_ = channel;
        pickupManagerGuid_ = 0;
        nativePossessionReady_ = false;
        trainingHasClientMove_ = false;
        battleRoyaleCorrection_.reset();
        battleRoyaleExitRecovery_.reset();
        battleRoyaleDescentRecovery_.reset();
        schoolRoofLanding_.reset();
        trainingSwimPose_.reset();
        trainingNextSwimShoreRetry_ = {};
        trainingNextSwimEntryRetry_ = {};
        remoteMotion_ = {};
        remoteMotionReceived_ = {};
        return true;
    }
    bool testReplaceFfaPawn(std::uint32_t pawn,std::uint32_t movement,std::uint32_t avatar,int channel,
                            std::optional<std::size_t> arenaSpawn){
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if(!std::getenv("LITE_CPP_TEST_FFA_RESPAWN")||!nativePlayer_||!pawn||!movement||!avatar||channel<550||channel>=kMaxChannels)return false;
        if(!retireFfaHeldThrowables()||!leaveFfaDeathView())return false;
        playerObjects_.pawn=pawn;playerObjects_.movement=movement;playerObjects_.avatar=avatar;trainingPawnChannel_=channel;
        // The pickup manager is a named subobject of the old pawn.
        pickupManagerGuid_=0;
        nativePossessionReady_=false;
        cancelFfaLifeActions();
        if(ffaReadyLoadout_&&!restoreFfaReadyLoadout(arenaSpawn.has_value()))return false;
        if(arenaSpawn)periverkaPreviousSpawn_=*arenaSpawn;
        else ffaReadyLoadout_.reset();
        trainingHealth_=100.f;trainingHealthInitialized_=true;ffaEnvironmentFatalDamage_=0.f;ffaEnvironmentDamageType_=0;ffaEnvironmentBlast_.reset();
        trainingHasClientMove_=false;periverkaPositionResolved_=false;periverkaFightSpawnPending_=false;periverkaTestMovePending_=false;
        trainingSwimPose_.reset();trainingNextSwimShoreRetry_={};trainingNextSwimEntryRetry_={};
        remoteMotion_={};remoteMotionReceived_={};
        return true;
    }
    bool testRestoreFfaRespawnEquipment();
    bool testRestoreFfaRespawnWeapons();
    bool restoreBattleRoyalePawnWeapons();
    float battleRoyaleBoostSnapshot() const {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        return trainingBoost_;
    }
    bool finishFfaRespawnUi();
    void cancelFfaLifeActions();
    bool enterFfaDeathView();
    bool leaveFfaDeathView();
    bool ffaDeathViewActive_ = false;
    bool queueTrainingMovementCorrection(float timestamp, game::training::collision::Vec3 location,
                                         std::uint8_t mode, bool reliable = true);
    bool correctBattleRoyalePosition(game::training::collision::Vec3 location, std::uint8_t mode);
    bool captureReliableHandoff(ReliableAckBarrier& barrier);
    bool reliableHandoffDelivered(const ReliableAckBarrier& barrier) const;
    void beginBattleRoyaleNativeDescent();
    void tickBattleRoyaleNativeDescent();
    void beginBattleRoyaleAircraftExit(game::BattleRoyaleRound::Position departure);
    void markBattleRoyaleAircraftExitRetried();
    std::optional<game::erangel::AircraftExitStep> battleRoyaleAircraftExitStep() const;
    void finishBattleRoyaleAircraftExit();
    void completeBattleRoyaleWalking(game::BattleRoyaleRound::Position landing);
    bool setBattleRoyalePreparation(bool permitted);
    bool grantBattleRoyaleLandingKit(int smg=0,int pistol=0);
    enum class BattleRoyaleAction : std::uint8_t { Jump = 1, OpenParachute = 2 };
    unsigned takeBattleRoyaleActions();
    void setBattleRoyaleCanopy(bool open);
    bool battleRoyaleLandingMontageFinished() const;
    struct FfaBlast;
    bool applyBattleRoyaleZoneDamage(float amount);
    bool applyBattleRoyaleBurnDamage(float amount, float& healthAfter, unsigned instigatorId);
    bool applyBattleRoyaleBlastDamage(float amount, float& healthAfter, const FfaBlast* blast, unsigned instigatorId);
    bool applyBattleRoyaleVehicleImpactDamage(float amount, float& healthAfter, unsigned instigatorId);
    bool applyBattleRoyaleVehicleExplosionDamage(float amount, float& healthAfter, unsigned instigatorId);
    bool syncBattleRoyaleVehicle(int channel, game::erangel::VehicleState& vehicle, unsigned player, bool inRange = true);
    void releaseBattleRoyaleVehicle();
    std::optional<game::erangel::MapSpot> battleRoyaleDeathVehiclePosition() const;
    void setBattleRoyaleVehicleAccess(bool permitted) { battleRoyaleVehicleAccess_ = permitted; }
    using VehicleHitSource = game::erangel::VehicleHitValidation::Source;
    using VehicleHitCheck = std::function<game::erangel::VehicleHitValidation::Decision(
        int, const VehicleHitSource&, const game::ffa::ReportedImpact&,
        std::chrono::steady_clock::time_point, std::chrono::milliseconds)>;
    void setBattleRoyaleVehicleHitCheck(VehicleHitCheck check) { battleRoyaleVehicleHitCheck_ = std::move(check); }
    void setBattleRoyaleVehicleHitSource(std::optional<VehicleHitSource> source) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        battleRoyaleVehicleHitSource_ = std::move(source);
    }
    using CoastPathCheck=std::function<bool(const game::erangel::VehicleState&,const game::training::VehicleCoast&)>;
    using VehicleMotionConstraint=std::function<game::erangel::VehicleMotionResult(
        const game::erangel::VehicleState&,const game::erangel::MapSpot&,game::BattleRoyaleRound::Position)>;
    void setBattleRoyaleVehicleMotionConstraint(VehicleMotionConstraint constraint) {
        battleRoyaleVehicleMotionConstraint_=std::move(constraint);
    }
    void setBattleRoyaleVehicleCoastCheck(CoastPathCheck check) { battleRoyaleCoastPathCheck_=std::move(check); }
    std::optional<game::erangel::MapSpot> battleRoyaleRidingPosition() const;
    std::optional<game::BattleRoyaleRound::Position> battleRoyaleVehicleFireAnchor() const;
    using BattleRoyaleDoorRequest = std::function<void(const game::erangel::DoorKey&, bool)>;
    void setBattleRoyaleDoorRequest(BattleRoyaleDoorRequest request) { battleRoyaleDoorRequest_ = std::move(request); }
    using BattleRoyaleDoorHit = std::function<void(const game::erangel::DoorKey&, bool, int, const game::ffa::ReportedImpact&)>;
    void setBattleRoyaleDoorHit(BattleRoyaleDoorHit hit) { battleRoyaleDoorHit_ = std::move(hit); }
    using ThrowableSweep = std::function<game::training::collision::SphereTriangleHit(
        game::training::collision::Vec3, game::training::collision::Vec3, float)>;
    void setBattleRoyaleThrowableSweep(ThrowableSweep sweep) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        battleRoyaleThrowableSweep_=std::move(sweep);
    }
    using BattleRoyaleGroundHeight = std::function<std::optional<float>(float, float, float)>;
    using SchoolRoofProbe = std::function<std::optional<float>(
        game::training::collision::Vec3, game::training::collision::Vec3)>;
    void setSchoolRoofProbes(SchoolRoofProbe crossing, SchoolRoofProbe support) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        schoolRoofCrossing_ = std::move(crossing);
        schoolRoofSupport_ = std::move(support);
    }
    void setBattleRoyaleGroundHeight(BattleRoyaleGroundHeight height) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        battleRoyaleGroundHeight_ = std::move(height);
    }
    using TerrainRecovery = std::function<std::optional<game::movement::TerrainRecovery>(
        game::training::collision::Vec3, float, float)>;
    void setTerrainRecovery(TerrainRecovery recovery) { terrainRecovery_ = std::move(recovery); }
    using BattleRoyaleVisibilityCheck = std::function<bool(
        game::training::collision::Vec3, game::training::collision::Vec3)>;
    void setBattleRoyaleVisibilityCheck(BattleRoyaleVisibilityCheck check) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        battleRoyaleVisibilityCheck_ = std::move(check);
    }
    bool syncBattleRoyaleDoor(const game::erangel::DoorKey& key, const game::erangel::Door& door);
    bool retireFfaHeldThrowables();
    using TestFfaItemClaim = std::function<bool(std::size_t,std::uint64_t,int,const std::function<bool()>&)>;
    void setTestFfaItemClaim(TestFfaItemClaim claim){std::lock_guard<std::recursive_mutex> lock(mutex_);testFfaItemClaim_=std::move(claim);}
    using TestFfaDropRegister=std::function<std::optional<std::size_t>(int,int,float,float,float,float,int,int,std::uint16_t)>;
    void setTestFfaDropRegister(TestFfaDropRegister fn){std::lock_guard<std::recursive_mutex> lock(mutex_);testFfaDropRegister_=std::move(fn);}
    bool testSyncFfaItem(std::size_t spawner,std::uint64_t generation,int itemId,int count,float x,float y,float z,float durability=-1.f,int magazine=-1,int fireMode=-1,std::uint16_t yaw=0);
    bool testRemoveFfaItem(std::size_t spawner);
    using FfaDeathBoxClaim=std::function<bool(std::uint64_t,int,int,const std::function<bool(const game::ffa::DeathBoxItem&,int)>&)>;
    void setFfaDeathBoxClaim(FfaDeathBoxClaim claim){ffaDeathBoxClaim_=std::move(claim);}
    game::ffa::DeathBoxLoot ffaDeathBoxInventory() const;
    bool testSyncFfaDeathBox(std::uint64_t id,const float (&position)[3],const game::ffa::DeathBoxLoot& loot);
    bool testRemoveFfaDeathBox(std::uint64_t id);
    std::optional<game::ffa::DeathBoxBase> testFfaDeathBoxBase(std::uint64_t id)const{
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        const auto box=testFfaDeathBoxes_.find(id);
        if(closed_||box==testFfaDeathBoxes_.end())return std::nullopt;
        return box->second;
    }
    bool testFfaItemPickup(std::size_t spawner,int count);
    bool testApproachFfaItem(std::size_t spawner);
    bool testRemotePosition(float (&position)[3]) const {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if(!nativePlayer_||!trainingHasClientMove_||closed_)return false;
        if(std::getenv("LITE_CPP_TEST_FFA_RESOLVE_BASE")&&!periverkaPositionResolved_)return false;
        for(int i=0;i<3;++i)position[i]=trainingClientLocation_[i];
        return true;
    }
    void testRegisterRemotePawn(unsigned peerId,std::uint32_t guid,int channel);
    void testRetireRemotePawn(unsigned peerId);
    std::uint32_t ffaPawnGuid(unsigned peerId) const;
    std::optional<game::ffa::RemoteMotion> testRemoteMotion()const{
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if(!nativePlayer_||closed_||!remoteMotion_.valid)return std::nullopt;
        auto result=remoteMotion_;
        result.sprinting=trainingSprinting_;
        if(std::chrono::steady_clock::now()-remoteMotionReceived_>std::chrono::milliseconds(250))
            std::fill(result.velocity,result.velocity+3,0.f);
        return result;
    }
    struct FfaVaultNotice {
        game::movement::ClientVault task;
        std::chrono::steady_clock::time_point expires;
    };
    std::optional<FfaVaultNotice> takeFfaVaultNotice(){
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        auto notice=std::move(ffaVaultNotice_);
        ffaVaultNotice_.reset();
        if(closed_||!notice||std::chrono::steady_clock::now()>=notice->expires)return {};
        return notice;
    }
    int trainingBoostUseSkill() const;
    bool syncTrainingBoostProp(int skill,std::uint32_t pawn,int& channel);
    std::optional<float> testFfaHealthSnapshot()const{
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if(!nativePlayer_||closed_)return std::nullopt;
        // The initial native pawn already has its normal (or low-health test)
        // health before the first damage initializes the mutable health state.
        const float health=trainingHealthInitialized_?trainingHealth_:std::getenv("LITE_CPP_TEST_LOW_HEALTH")?40.f:100.f;
        if(!std::isfinite(health)||health<0.f||health>100.f)return std::nullopt;
        return health;
    }
    using FfaEquipmentSnapshot=std::map<int,std::pair<int,std::uint64_t>>;
    game::ffa::RemoteWeapons testRemoteWeapons()const{
        std::lock_guard<std::recursive_mutex> lock(mutex_);game::ffa::RemoteWeapons result;
        for(const auto& entry:trainingWeapons_){
            const auto& weapon=entry.second;
            result[entry.first]={weapon.itemId,weapon.instance,!trainingWeaponHolstered_&&!trainingActiveGrenade_&&weapon.actor==trainingWeaponGuid_};
            result[entry.first].avatar=weapon.avatarId;
            for(const auto& attachment:weapon.attachments)
                result[entry.first].attachments[attachment.first]={attachment.second.itemId,attachment.second.instance};
        }
        if(trainingActiveGrenade_){
            const auto stack=trainingExtraStacks_.find(trainingActiveGrenade_);
            if(stack!=trainingExtraStacks_.end()&&stack->second.count>0)
                result["GrenadeSlot"]={trainingActiveGrenade_,1003ULL+stack->second.index,true};
        }
        return result;
    }
    FfaEquipmentSnapshot testFfaEquipmentSnapshot()const{
        std::lock_guard<std::recursive_mutex> lock(mutex_);FfaEquipmentSnapshot result;
        for(const auto& e:trainingEquipmentSlots_){
            const int slot=e.first==501?8:e.first==502?9:e.first==503?10:0;
            const auto item=trainingUniqueItems_.find(e.second);
            if(slot&&item!=trainingUniqueItems_.end())result.emplace(slot,std::make_pair(item->second,1003ULL+e.second));
        }
        return result;
    }
    std::optional<game::ffa::RemoteCombat> testRemoteCombat(bool includeShots = false)const;
    std::vector<game::inventory::Item> observerInventory() const;
    struct FfaProjectileEvent {
        enum Stage { Launch, Explode, Retire } stage=Launch;
        std::uint32_t sourceActor=0;
        int item=0;
        float position[3]{},velocity[3]{};
        bool upper=true;
    };
    std::vector<FfaProjectileEvent> takeFfaProjectileEvents(){std::lock_guard<std::recursive_mutex> lock(mutex_);std::vector<FfaProjectileEvent> out;out.swap(ffaProjectileEvents_);return out;}
    bool receiveFfaProjectileEvent(const FfaProjectileEvent& event,unsigned sourceId);
    bool receiveFfaFlashExposure(const float (&position)[3]);
    struct FfaBlast {std::uint32_t actor=0;int item=0;float x=0,y=0,z=0;};
    std::vector<FfaBlast> takeFfaBlasts(){std::lock_guard<std::recursive_mutex> lock(mutex_);std::vector<FfaBlast> out;out.swap(ffaBlasts_);return out;}
    void ffaCapsule(float& radius,float& halfHeight)const{std::lock_guard<std::recursive_mutex> lock(mutex_);radius=trainingTestCapsuleRadius_;halfHeight=trainingTestCapsuleHalfHeight_;}
    std::optional<float> ffaBlastDamageAt(const FfaBlast& blast,const float* position,float radius,float halfHeight);
    bool applyFfaBlastDamage(float amount,float& healthAfter,const FfaBlast* blast=nullptr,unsigned instigatorId=0,int damageType=0);
    bool sendFfaRadialDeath(int channel,float amount,const FfaBlast& blast,unsigned victimId,unsigned instigatorId,const float* victimPosition=nullptr);
    bool ffaEffectVisibleAt(const float* origin,const float* position,float radius,float halfHeight);
    bool movePeriverkaBot(const float (&position)[3],float x,float y,float (&destination)[3]);
    bool ffaPointVisible(const float (&origin)[3], const float (&point)[3]);
    game::training::collision::SphereTriangleHit sweepFfaProjectile(
        game::training::collision::Vec3 from, game::training::collision::Vec3 to, float radius);
    bool stopFfaCountdownSound();
    bool sendFfaRewardPickupNotice(int itemId,const std::string& playerName);
    bool sendFfaBurnVisual(){std::lock_guard<std::recursive_mutex> lock(mutex_);return sendTrainingClientBuff("buff_burn",game::training::kMolotovBurnDuration);}

    struct FfaHitProbe {std::uint32_t attackId=0;std::uint64_t weaponInstance=0;int weaponId=0;std::string bone;std::optional<game::ffa::ReportedImpact> impact;std::uint16_t pelletId=0;unsigned victimId=0;std::chrono::steady_clock::time_point receivedAt{};std::chrono::milliseconds rewindWindow{0};watch::ShotLink watchLink;};
    void setFfaEnvironmentDamageAllowed(bool allowed){std::lock_guard<std::recursive_mutex> lock(mutex_);ffaEnvironmentDamageAllowed_=allowed;}
    struct FfaEnvironmentDeath {float damage=0.f;std::optional<FfaBlast> blast;int damageType=0;};
    FfaEnvironmentDeath takeFfaEnvironmentDeath(){std::lock_guard<std::recursive_mutex> lock(mutex_);FfaEnvironmentDeath event{ffaEnvironmentFatalDamage_,ffaEnvironmentBlast_,ffaEnvironmentDamageType_};ffaEnvironmentFatalDamage_=0.f;ffaEnvironmentDamageType_=0;ffaEnvironmentBlast_.reset();return event;}
    std::vector<FfaHitProbe> takeFfaHitProbes(){std::lock_guard<std::recursive_mutex> lock(mutex_);std::vector<FfaHitProbe> result;result.swap(periverkaHitProbes_);return result;}
    bool applyFfaDamageProbe(int weaponId,const std::string& bone,float distance,float& healthAfter,float* damageOut=nullptr,const game::ffa::ReportedImpact* impact=nullptr,std::uint32_t attackId=0,const game::ffa::MeleeAttack* melee=nullptr,unsigned instigatorId=0,bool* armorBroken=nullptr,const watch::ShotLink* watchLink=nullptr);
    bool sendBattleRoyalePreparationShot(int itemId, unsigned botId);
    bool sendBattleRoyalePreparationImpact(int weaponChannel, std::uint32_t weaponActor,
                                          unsigned victimId, const game::ffa::ReportedImpact& impact);
    bool sendFfaPointDamage(int channel,float damage,int weaponId,const std::string& bone,std::uint32_t attackId,const game::ffa::ReportedImpact& impact,unsigned victimId,unsigned instigatorId,float healthAfter);
    const game::ffa::MeleeAttack* takeFfaMeleeStrike(float (&position)[3],std::uint32_t& view);
    const game::ffa::MeleeAttack* takeFfaMeleePresentation();

    // FlushNet(): appends both termination bits and sends. Called with nothing queued it is the
    // keepalive rule instead - an empty datagram goes out once kKeepAliveSeconds has passed since
    // the last send, which is what keeps the peer from timing the connection out while it loads.
    bool flush();

    const std::string& address() const { return address_; }
    void setMatchWardrobe(std::uint16_t associations, int gender, int top, std::uint64_t instance) {
        wardrobeAssociations_ = associations;
        avatarGender_ = gender;
        wardrobeTop_ = top;
        wardrobeTopInstance_ = instance;
    }
    bool isClosed() const { return closed_; }
    bool observerPlayerConnected() const {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        return !closed_ && !intentionalLeaveSequence_;
    }
    void returnObserverToLobby();
    void returnToLobby();
    void close(const char* reason);

    std::string describe() const;
    std::size_t messagesReceived() const { return messagesReceived_; }
    std::size_t bunchesSent() const { return bunchesSent_; }

    static const char* messageName(unsigned type);
    bool reserveBootstrapObjects(const unsigned char* p, std::size_t bits) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        return objectIds_.reserveExports(p,bits);
    }

    void bindPlayerWatch(unsigned id,const std::string& name,const std::string& account,bool observer=false,bool battleRoyale=false);
    std::string playerWatchRow(unsigned id,const float* accepted=nullptr,int phase=-1);
    bool playerWatchFast()const;
    void recordWeaponBehavior(const float* accepted=nullptr,int phase=-1) noexcept;
private:
    unsigned watchPlayerId_=0;
    bool watchBattleRoyale_=false,watchAdsKnown_=false,watchShoulderKnown_=false,watchZoomKnown_=false;
    bool watchAcceptedKnown_=false;
    float watchAcceptedPosition_[3]{};
    int watchPhase_=-1;
    std::chrono::steady_clock::time_point watchAcceptedAt_{},watchViewReceived_{},watchAimReceived_{};
    std::chrono::steady_clock::time_point watchAdsReceived_{},watchShoulderReceived_{},watchZoomReceived_{};
    ogbg::watch::WeaponWindow watchWeaponWindow_;
    std::string watchWeaponMetadata_;
    std::uint64_t watchWeaponMetadataSequence_=0;
    std::int64_t watchPreviousSampleMs_=-1;
    bool weaponBehaviorEnabled()const;
    watch::Fields weaponBehaviorState(std::chrono::steady_clock::time_point now)const;
    void emitWeaponMetadata(std::chrono::steady_clock::time_point now);
    std::uint64_t recordWeaponFire(watch::Fields& evidence,std::chrono::steady_clock::time_point now) noexcept;
    void finishWeaponBehavior(const char* reason) noexcept;
    std::string watchName_,watchAccount_,watchMatch_,watchInventory_;
    bool watchObserver_=false;
    std::chrono::steady_clock::time_point watchLastFire_{};
    std::map<std::int32_t,std::chrono::steady_clock::time_point> watchSentAt_;
    std::optional<float> watchRttMs_;
    std::uint64_t watchNaks_=0;
    bool shareProjectileEvents(int item) const;
    bool placeBattleRoyaleMolotovImpact(int channel, game::training::collision::Vec3 position);
    bool applyTrainingDamage(float amount,bool environmentDeath=true,const FfaBlast* blast=nullptr,int damageType=0,unsigned instigatorId=0);
    game::training::collision::SphereTriangleHit testTrainingSceneSweep(game::training::collision::Vec3 a,game::training::collision::Vec3 b,float radius,bool visibility) const;
    // One reliable bunch as it went out, kept until acknowledged so a nak can resend it verbatim.
    struct SentBunch {
        Bunch bunch;
        std::vector<unsigned char> payload;
    };
    struct ReceivedBunch { Bunch bunch; std::vector<unsigned char> payload; };
    bool writeOutgoingBunch(Bunch bunch, const unsigned char* data, std::size_t bits);
    bool observerPlaybackEnabled_ = false;
    std::chrono::steady_clock::time_point observerFragmentFrame_{};
    game::erangel::ObserverPresentation<SentBunch> observerPresentation_;

    bool readBunchHeader(BitReader& reader, Bunch& bunch);
    void writeBunchHeader(BitWriter& writer, const Bunch& bunch, std::int32_t dataBits);
    void maybeAckMovement(const Bunch& bunch, BitReader& reader);
    void handleMovementRpc(const Bunch& bunch,std::int32_t field,BitReader reader);
    void maybeHandlePickup(const Bunch& bunch, BitReader& reader);
    void resendPacket(std::int32_t packetId);
    bool snapshotReliableBarrier(ReliableAckBarrier& barrier) const;
    bool grantTrainingWeapon(std::uint32_t target,const std::string& slot="",bool loadMagazine=false,
                             bool keepHeldWeapon=false);
    bool selectTrainingWeapon(std::uint32_t actor);
    bool swapTrainingMainWeapons();
    int trainingWeaponCapacity() const;
    void receiveBunch(const Bunch& bunch, std::vector<unsigned char> payload);
    void dispatchReceivedBunch(const Bunch& bunch,const std::vector<unsigned char>& payload);
    void dispatchBunch(const Bunch& bunch, const std::vector<unsigned char>& payload);
    void writeToSendBuffer(const unsigned char* bits, std::size_t bitCount);
    udp::DatagramResult sendPacket(const BitWriter& body);

    sockaddr_in peer_{};
    std::string address_;
    SendDatagram send_;
    ControlListener listener_;

    BitWriter sendBuffer_;

    std::int32_t inPacketId_ = -1;
    std::int32_t outPacketId_ = 0;
    std::optional<std::int32_t> observerPingPacket_;
    std::chrono::steady_clock::time_point observerPingSentAt_{};
    std::chrono::steady_clock::time_point observerNextPing_{};
    std::optional<std::uint8_t> observerPing_;
    std::int32_t outAckPacketId_ = -1;
    // Per-channel reliable sequences, the engine's InReliable/OutReliable[MAX_CHANNELS]
    // (research/netconnection_418.h:348-349).
    std::vector<std::int32_t> inReliable_;
    std::vector<std::int32_t> outReliable_;
    std::vector<SentBunch> pendingPacket_;
    std::vector<std::vector<SentBunch>> sentPackets_;
    std::vector<std::int32_t> sentPacketIds_;
    std::map<std::int32_t, std::map<std::int32_t, ReceivedBunch>> waitingReliable_;
    struct PartialActorBunch {Bunch first;ReliablePartialBunch fragments;};
    std::map<std::int32_t,PartialActorBunch> partialActorBunches_;
    std::int32_t initInReliable_ = 0;
    std::int32_t initOutReliable_ = 0;

    bool closed_ = false;
    NetObjectIds objectIds_;
    std::uint32_t pickupManagerGuid_ = 0;
    std::map<std::uint32_t,std::int32_t> trainingPickupItems_;
    std::map<std::uint32_t,std::int32_t> trainingPickupQuantities_;
    std::map<std::uint32_t,float> trainingPickupDurability_;
    struct TrainingWeapon {
        std::uint32_t actor=0;
        std::int32_t itemId=0,channel=0,avatarId=0;
        std::uint16_t index=0;
        std::uint64_t instance=0;
        int magazine=0;
        int fireMode=1;
        std::chrono::steady_clock::time_point initialFireModeUntil{};
        std::uint32_t clipId=0;
        struct Attachment {std::uint64_t instance=0;int itemId=0;};
        std::map<int,Attachment> attachments;
    };
    std::map<int,int> matchWeaponSkins_;
    int matchWeaponSkin(int weapon) const {
        const auto found=matchWeaponSkins_.find(weapon);
        return found==matchWeaponSkins_.end()?0:found->second;
    }
    std::map<std::string,TrainingWeapon> trainingWeapons_;
    int weaponAvatar(int itemId,std::uint64_t instance) const {
        for(const auto& entry:trainingWeapons_)
            if(entry.second.itemId==itemId&&entry.second.instance==instance)return entry.second.avatarId;
        return matchWeaponSkin(itemId);
    }
    std::uint32_t trainingWeaponGuid_=0;
    std::uint32_t trainingRestoredAmmoActor_=0;
    struct RestoredWeaponAmmo {std::uint32_t actor=0;int channel=0,clip=0;std::uint32_t clipId=0;};
    std::vector<RestoredWeaponAmmo> trainingRestoredLifeAmmo_;
    unsigned trainingRestoredSwitchSlot_=0;
    ReliableAckBarrier trainingRestoredAmmoBarrier_;
    bool trainingDropNextRestorePacketForTest_=false;
    bool trainingWeaponHolstered_=false,trainingWeaponAllocated_=false;
    std::uint16_t trainingAmmoIndex_=1;
    std::int32_t trainingWeaponItemId_=0,trainingWeaponChannel_=9000;
    std::uint16_t trainingWeaponIndex_=1;
    std::uint64_t trainingWeaponInstance_=1001;
    std::int32_t trainingNextWeaponChannel_=9002,trainingWeaponOperation_=0;
    int trainingAmmoReserve_=0;
    struct TrainingExtraStack { std::uint16_t index=0; int count=0; };
    std::map<int,TrainingExtraStack> trainingExtraStacks_;
    // Non-stackable attachments get distinct inventory instances even when their type matches.
    std::map<std::uint16_t,int> trainingUniqueItems_;
    std::map<int,std::uint16_t> trainingEquipmentSlots_;
    std::map<std::uint16_t,float> trainingEquipmentDurability_;
    struct FfaReadyLoadout {
        std::map<std::string,TrainingWeapon> weapons;
        std::map<int,TrainingExtraStack> stacks;
        std::map<std::uint16_t,int> uniqueItems;
        std::map<int,std::uint16_t> equipmentSlots;
        std::map<std::uint16_t,float> durability;
        std::uint64_t selectedWeapon=0;
        std::uint16_t length=1,nextIndex=3,ammoIndex=2;
        int reserve=0,grenade=0;
        float capacity=70.f;
    };
    std::optional<FfaReadyLoadout> ffaReadyLoadout_;
    bool battleRoyalePreparation_ = false;
    bool battleRoyalePreparationCollected_ = false;
    std::set<std::uint32_t> battleRoyalePreparationItems_;
    std::set<std::uint32_t> battleRoyalePreparationImpactExports_;
    void rememberFfaReadyLoadout();
    bool restoreFfaReadyLoadout(bool keepEquippedAttachments=false);
    bool retainFfaRespawnAttachments(FfaReadyLoadout& restored) const;
    bool sendFfaReadyInventory(const std::set<std::uint16_t>& previousIndices);
    bool periverkaStartingEquipmentApplied_=false;
    int trainingPawnChannel_=3;
    bool periverkaFightSpawnPending_=false;
    bool periverkaInitialFightSpawnSent_=false;
    std::size_t periverkaPreviousSpawn_=static_cast<std::size_t>(-1);
    std::function<std::size_t(std::size_t)> periverkaSpawnReservation_;
    bool periverkaTestMovePending_=false;
    float periverkaTestPosition_[3]{};
    int periverkaMoveTraceRemaining_=0;
    unsigned periverkaHitTraceCount_=0;
    unsigned periverkaFireTraceCount_=0;
    struct FfaObservedFire {std::uint32_t id;std::chrono::steady_clock::time_point when;int weaponId=0;std::uint64_t weaponInstance=0;int channel=0;bool acceptedWhileFiring=false;std::set<std::uint16_t> hitAmmoIds;std::uint64_t watchFireId=0;bool watchFireQueued=false;std::optional<VehicleHitSource> vehicleSource;};
    std::vector<FfaObservedFire> periverkaObservedFires_;
    std::vector<FfaHitProbe> periverkaHitProbes_;
    std::map<unsigned,std::uint32_t> ffaProxyGuids_;
    std::map<std::uint32_t,unsigned> ffaProxyOwners_;
    std::map<std::uint32_t,int> ffaProxyChannels_;
    std::map<std::uint32_t,std::uint32_t> ffaProxyVehicles_;
    bool resolveBattleRoyaleMovementBase(game::movement::ClientMove& move) const;
    bool updateBattleRoyaleRemoteSeats(std::uint32_t vehicle, game::erangel::SeatSockets sockets,
                                     const std::array<std::uint32_t,4>& previous,
                                     const std::array<std::uint32_t,4>& riders);
    bool periverkaUnknownBaseLogged_=false;
    bool periverkaPositionResolved_=false;
    float trainingBackpackCapacity_=70.0f;
    std::uint16_t wardrobeAssociations_ = 6;
    int avatarGender_ = 1;
    int wardrobeTop_ = 201;
    std::uint64_t wardrobeTopInstance_ = 3;
    std::uint16_t trainingInventoryLength_=1;
    std::uint16_t trainingNextAmmoIndex_=3;
    bool trainingFirstAidPending_=false,trainingAutoBandage_=false;
    int trainingBoostPropChannel_=0;
    unsigned trainingBoostPropSerial_=0;
    std::set<int> trainingBoostPropChannels_;
    int trainingHealingItemId_=601005;
    int trainingHealingRestoreWeaponSlot_=0;
    int trainingBandageTicks_=0;
    std::chrono::steady_clock::time_point trainingBandageNextTick_{};
    bool trainingHealthInitialized_=false;
    bool ffaEnvironmentDamageAllowed_=false;
    std::optional<FfaBlast> ffaEnvironmentBlast_;
    float ffaEnvironmentFatalDamage_=0.f;
    int ffaEnvironmentDamageType_=0;
    std::vector<FfaBlast> ffaBlasts_;
    std::map<std::uint32_t,std::pair<int,int>> ffaWeaponPickupState_;
    std::vector<FfaProjectileEvent> ffaProjectileEvents_;
    struct FfaRemoteProjectile {std::uint32_t actor=0;int channel=0,item=0;};
    std::map<std::pair<unsigned,std::uint32_t>,FfaRemoteProjectile> ffaRemoteProjectiles_;

    float trainingHealth_=100.0f,trainingUseStartLocation_[3]{};
    game::training::FfaHealthRecovery ffaHealthRecovery_;
    float trainingBoost_=0.0f;
    bool restoreNativePawnWeapons(bool restoreAmmo, bool bodieMatch);
    std::chrono::steady_clock::time_point trainingBoostNextTick_{},trainingBoostHealNextTick_{};
    bool trainingUseHasStartLocation_=false;
    int trainingUseVehicleChannel_ = 0;
    std::chrono::steady_clock::time_point trainingFirstAidEnd_{};
    int trainingMagazine_=0;
    std::uint32_t trainingClipId_=0;
    bool trainingReloading_=false,trainingFiring_=false;
    std::uint64_t trainingRemoteReloadSequence_=0,trainingRemoteFireSequence_=0;
    std::uint64_t trainingRemoteShotSequence_ = 0, trainingRemoteShotInstance_ = 0;
    std::optional<game::ffa::RemoteShotView> trainingRemoteShotView_;
    int trainingReloadMethod_=0,trainingRemoteReloadAmmo_=0;
    std::uint32_t trainingEffectGuid_=0;
    std::int32_t trainingReloadGraph_=0,trainingEndedGraph_=0;
    std::int32_t trainingReloadGraphTid_=0,trainingReloadOwnerNode_=0;
    bool trainingHasReloadGraph_=false;
    std::chrono::steady_clock::time_point trainingReloadEnd_{},trainingFireStart_{};
    int trainingReloadDurationMs_=0;
    int trainingReloadInitialClip_=0;
    int trainingFireInitial_=0;
    std::map<std::uint32_t,std::chrono::steady_clock::time_point> trainingPickedAt_;
    std::map<std::uint32_t,std::int32_t> trainingPickupChannels_;
    std::int32_t trainingNextPickupChannel_=6000;
    std::uint64_t trainingPickupActorSerial_=0;
    std::int32_t allocateTrainingPickupChannel(std::int32_t exclude=0);
    bool hideTrainingPickup(std::uint32_t target);
    bool enableBodieTableWeaponRespawn(std::uint32_t target);
    std::map<std::uint32_t,std::chrono::steady_clock::time_point> bodieTableWeapons_;
    bool setTrainingStaticPickupQuantity(std::uint32_t target,int quantity);
    void maybeHandleVehicleAndTargets(const Bunch& bunch,BitReader& reader);
    void enterVehicle(std::uint32_t vehicle,int seat);
    void exitVehicle();
    void sendTargetState(std::uint32_t guid,bool up);
    struct VehicleState { std::int32_t ch=0; float x=0,y=0,z=0,pitch=0,yaw=0,roll=0,speed=0,throttle=0,steer=0; };
    std::map<std::uint32_t,std::int32_t> replayVehicles_,replayTargets_;
    std::map<std::uint32_t,VehicleState> vehicleStates_;
    std::chrono::steady_clock::time_point lastVehicleTick_{};
    std::map<std::int32_t,std::uint32_t> replayChannelActors_,replayVehicleSeats_;
    std::uint32_t drivenVehicle_=0;
    std::map<std::uint32_t,std::chrono::steady_clock::time_point> targetResets_;
    bool grantTrainingAmmo(std::uint32_t target,int requested);
    bool grantTrainingExtraAmmo(std::uint32_t target,int requested);
    bool grantTrainingLooseItem(std::uint32_t target,int requested);
    bool grantFfaWorldItem(std::uint32_t target,int requested,const std::string& requestedSlot="");
    bool switchTrainingWeapon(unsigned slot,bool animation,bool force);
    bool queueTrainingWeaponSwitch(unsigned slot,bool animation,bool force);
    bool queueFfaDeathWeaponHolster();
    bool queueTrainingStopFire();
    bool equipTrainingAttachment(std::uint64_t instance,int itemId,std::uint32_t actor=0);
    bool sendTrainingWeaponAttachments(TrainingWeapon& weapon,int socket,int itemId,std::uint64_t instance,bool removed);
    bool sendTrainingWeaponAttachmentAssociation(TrainingWeapon& weapon);
    bool sendTrainingWeaponCombatState(TrainingWeapon& weapon);
    int trainingWeaponCapacity(const TrainingWeapon& weapon) const;
    bool transferTrainingReplacementAttachments(const std::map<int,TrainingWeapon::Attachment>& previous,
                                                std::uint32_t targetActor);
    bool removeTrainingAttachment(std::uint64_t instance,int itemId);
    struct TrainingDroppedItem {std::uint16_t index=0;int itemId=0,type=0,count=0,equipmentSubtype=0;std::uint64_t instance=0;float durability=-1.0f;};
    std::map<std::uint32_t,TrainingDroppedItem> trainingDroppedItems_;
    struct TrainingDroppedWeapon {std::string slot;TrainingWeapon weapon;};
    std::map<std::uint32_t,TrainingDroppedWeapon> trainingDroppedWeapons_;
    struct TrainingDroppedAmmo {int itemId=0,count=0;};
    std::map<std::uint32_t,TrainingDroppedAmmo> trainingDroppedAmmo_;
    struct TestFfaItemActor {std::uint32_t actor=0;std::uint64_t generation=0;};
    std::map<std::size_t,TestFfaItemActor> testFfaItems_;
    std::map<std::uint64_t,game::ffa::DeathBoxBase> testFfaDeathBoxes_;
    FfaDeathBoxClaim ffaDeathBoxClaim_;
    bool ffaDeathBoxAutoPickupBlocked_ = false;
    std::int32_t ffaDeathBoxAutoPickupSequence_ = 0;
    bool updateFfaDeathBoxAutoPickup(const float* newLootPosition = nullptr);
    bool grantFfaDeathBoxItem(const game::ffa::DeathBoxItem& item,int count,const std::string& slot);
    TestFfaItemClaim testFfaItemClaim_;
    TestFfaDropRegister testFfaDropRegister_;
    game::training::collision::Vec3 trainingDropLocation(bool inFront);
    bool spawnTrainingGroundItem(std::uint64_t instance,int itemId,int count,bool consume,float replacementCapacity=0.f);
    bool restoreTrainingGroundItem(std::uint32_t target,int count,std::uint64_t* restoredInstance=nullptr);
    bool retireTrainingGroundItem(std::uint32_t target);
    std::string primaryPickupSlot(const std::string& requestedSlot) const;
    bool spawnTrainingGroundWeapon(std::uint64_t instance,int itemId,bool switchAfterDrop=true);
    bool restoreTrainingGroundWeapon(std::uint32_t target,const std::string& slot);
    bool spawnTrainingGroundAmmo(std::uint64_t instance,int itemId,int quantity,bool consume=true);
    bool restoreTrainingGroundAmmo(std::uint32_t target,int quantity);
    bool setTrainingAmmoCount(int itemId,int quantity);
    bool trainingGroundDropFixtureSent_=false;
    bool finishTrainingFirstAid();
    bool startTrainingAutoBandage();
    bool sendTrainingHealNotify(bool start,bool complete=false);
    bool sendTrainingBoostSpeed(int phase);
    bool sendTrainingBoostRemoveBuff(const char* name);
    bool sendTrainingBoostAddBuff(const char* name,float duration);
    int trainingBoostAppliedSpeedPhase_=0;
    bool sendTrainingSkillState(int index,int phase);
    bool testTrainingStunBuff(const game::training::collision::ProjectileMotionState& motion, bool positionValid);
    bool sendTrainingClientBuff(const char* name,float duration);
    bool testSpawnTrainingFragProjectile();
    bool sendTrainingDestroyWeaponRpc(const std::string& slot,int itemId,std::uint64_t instance);
    bool sendTrainingItemSound(int itemId,game::training::ItemSoundOperation operation);
    bool sendItemOperationSoundAt(const char* bank, const char* sound, std::uint32_t actor);
    bool sendTrainingEquipAttachmentNotify(int propSlot,int itemId,std::uint64_t instance,bool equip);
    bool notifyTrainingWearableOperation(int itemType,int itemId,std::uint64_t instance,bool equip);
    bool sendTrainingWearableAvatar(int slot,int itemId,std::uint64_t instance,int type,bool remove);
    bool equipTrainingWearableAvatar(int slot,int itemId,std::uint64_t instance,int type);
    struct WearableAvatarUpdate {
        int item = 0;
        std::uint64_t instance = 0;
        int type = 0;
    };
    struct WearableAvatarState {
        std::optional<WearableAvatarUpdate> pending;
        std::int32_t removalSequence = 0;
        std::chrono::steady_clock::time_point readyAt{};
    };
    static constexpr int kFirstEquipmentAvatarSlot = 8;
    std::array<WearableAvatarState, 3> equipmentAvatarStates_;
    bool isAttachmentEquipped(std::uint16_t index) const;
    bool equipTrainingGrenade(std::uint64_t instance,int itemId);
    bool grantTrainingGrenade(std::uint32_t target,int itemId,int count,bool directSlot=false);
    bool switchTrainingGrenade(int itemId,bool holdInHand=true);
    bool switchBackFromGrenade();
    bool clearTrainingHeldGrenade();
    bool retireTrainingGrenadeActors();
    bool disuseTrainingGrenade(int itemId);
    void buildTrainingRootItem(game::inventory::Item& root,const std::string& overrideSlot="",const game::inventory::ItemId* overrideId=nullptr) const;
    bool refreshTrainingGrenadeRoot();
    std::int32_t allocateTrainingTransientChannel();
    std::map<int,std::uint32_t> trainingGrenadeActors_;
    std::map<int,int> trainingGrenadeChannels_;
    int trainingActiveGrenade_=0;
    unsigned trainingGrenadeThrowMode_=0;
    bool setTrainingGrenadeThrowMode(unsigned mode);
    bool sendTrainingGrenadeHoldingState(bool active);
    bool trainingFragSkillPressed_=false;
    bool trainingIgnoreExpiredGrenadeDetach_=false;
    bool consumeTrainingGrenade(int itemId, bool retainHeldActor = false);
    int trainingThrowSkillId_=-1;
    std::chrono::steady_clock::time_point trainingThrowReleaseDue_{};
    int trainingFragProjectileItem_=0;
    std::chrono::steady_clock::time_point trainingFragRetireAt_{};
    int trainingDelayedGrenade_=0;
    std::uint32_t trainingDelayedGrenadeActor_=0;
    std::chrono::steady_clock::time_point trainingDelayedGrenadeDue_{};
    game::training::TrainingBurnState trainingBurn_;
    bool trainingFirePositionValid_=false,trainingFireOverlapping_=false;
    bool trainingSkillSeedKnown_=false;
    std::int32_t trainingSkillSeed_=0;
    int trainingSelectedGrenade_=0;
    int trainingPreviousWeaponSlot_=0;
    std::int32_t trainingNextGrenadeChannel_=9100;
    std::uint64_t trainingGrenadeActorSerial_=0;
    std::uint32_t trainingFragProjectile_=0;
    std::int32_t trainingFragProjectileChannel_=0;
    bool trainingFragFusePending_=false;
    std::chrono::steady_clock::time_point trainingFragFuseEnd_{};
    // Previously thrown grenades remain live until their own fuse expires.
    struct PendingFragProjectile {
        std::uint32_t actor=0;
        int itemId=0;
        std::chrono::steady_clock::time_point retireAt{};
        bool firePositionValid=false,fireOverlapping=false;
        std::int32_t channel=0;
        bool fusePending=false;
        std::chrono::steady_clock::time_point fuseEnd{};
        game::training::collision::ProjectileMotionState motion{};
        bool motionActive=false, motionValid=false, partialWorld=false;
        std::chrono::steady_clock::time_point tick{}, nextLog{}, start{};
    };
    std::vector<PendingFragProjectile> pendingFragProjectiles_;
    // Test-only terrain trajectory observer; it neither changes replication
    // nor supplies authoritative gameplay damage.
    game::training::collision::Heightfield trainingFragTestTerrain_;
    std::chrono::steady_clock::time_point trainingNextSwimShoreRetry_{},trainingNextSwimEntryRetry_{};
    std::optional<bool> trainingSwimPose_;
    game::training::collision::TriangleFixture trainingFragTestTriangles_;
    game::training::collision::TriangleFixture trainingFragTestComplex_;
    bool trainingFragTestComplexLoaded_=false;
    // Training client capsule defaults, measured from the unmodified pawn.
    float trainingTestCapsuleRadius_=40.f,trainingTestCapsuleHalfHeight_=88.f;
    bool trainingTestCapsuleOverride_=false;
    game::training::collision::CapsuleFixture trainingFragTestCapsules_;
    bool loadTrainingCollisionFixtures(const char* terrainFile);
    game::training::collision::ProjectileMotionState trainingFragTestMotion_;
    bool trainingFragTestMotionActive_=false,trainingFragTestMotionValid_=false,trainingFragTestPartialWorld_=false;
    std::chrono::steady_clock::time_point trainingFragTestTick_{},trainingFragTestNextLog_{},trainingFragTestStart_{};
    float trainingCarriedWeight() const;
    int trainingPickupFittingCount(int itemId,int requested) const;
    int trainingWeaponAmmoReserve() const;
    bool consumeTrainingWeaponAmmo(int quantity);
    bool sendTrainingAmmoInventory();
    bool sendTrainingMagazine();
    bool queueTrainingMagazine(int channel,int clip,std::uint32_t clipId);
    bool stopTrainingReload();
    bool sendTrainingReloadState(bool active);
    void maybeHandleNativeWeapon(const Bunch& bunch,BitReader& reader);
    void maybeHandleTrainingEffect(const Bunch& bunch,BitReader& reader);
    bool sendTrainingReloadConfirmation();
    void startTrainingReload(int method);
    PlayerObjects playerObjects_;
    bool nativePlayer_=false;
    bool trainingSprinting_=false;
    bool trainingAimingDownSight_=false, trainingShoulderFiring_=false;
    std::uint8_t trainingWeaponZoom_=0;
    float trainingMovementInput_[3]{};
    bool trainingHasClientMove_=false;
    float trainingClientTime_=0,trainingClientLocation_[3]{};
    game::ffa::RemoteMotion remoteMotion_;
    std::chrono::steady_clock::time_point remoteMotionReceived_{};
    game::ffa::FallDamageTracker ffaFallDamage_;
    std::optional<std::size_t> bodiePreparationGateSeat_;
    std::chrono::steady_clock::time_point nextBodieGateCorrection_{};
    unsigned bodieRoundGeneration_ = 0;
    std::chrono::steady_clock::time_point bodieFinishedPhaseDeliveredAt_{};
    std::chrono::steady_clock::time_point bodieResultDeliveredAt_{};
    bool trainingFallVelocityValid_=false;
    float trainingFallVelocity_[3]{};
    float trainingFallSampleDelta_=0.f;
    float trainingBreathAmount_=100.f;
    std::chrono::steady_clock::time_point trainingBreathNextTick_{};
    std::uint32_t trainingClientView_=0;
    bool trainingHasClientView_=false;
    std::uint32_t heldWeaponActor()const{return trainingWeaponHolstered_?0:trainingWeaponGuid_;}
    std::chrono::steady_clock::time_point ffaMeleeAt_{},ffaMeleeReadyAt_{};
    const game::ffa::MeleeAttack* ffaMeleeAttack_=nullptr;
    std::uint32_t ffaMeleeWeapon_=0;
    bool ffaMeleePresentationPending_=false;
    unsigned trainingClientMoveMode_=0;
    bool trainingHasVault_=false,trainingLastVaultClimb_=false,trainingLastVaultLedge_=false;
    std::optional<FfaVaultNotice> ffaVaultNotice_;
    unsigned trainingLastVaultAnimation_=0;
    float trainingLastVaultStart_[3]{},trainingLastVaultEnd_[3]{};
    bool nativeControllerReady_=false,nativePossessionReady_=false;
    bool observerOnly_=false;
    int observerStep_=0;
    void noteObserverStep(int direction) {
        observerStep_ = direction;
        requestedObserverActor_ = 0;
    }
    ObserverCameraMode observerCameraMode_ = ObserverCameraMode::Follow;
    ObserverCameraMode requestedObserverMode_ = ObserverCameraMode::Player;
    std::uint32_t requestedObserverActor_ = 0;
    std::optional<std::array<float, 3>> playerCameraLocation_;
    std::chrono::steady_clock::time_point playerCameraTime_{};
    std::optional<std::array<float, 3>> observerLocation_;
    unsigned battleRoyaleActions_=0;
    struct BattleRoyaleCorrection { game::training::collision::Vec3 position; std::uint8_t mode; };
    std::optional<BattleRoyaleCorrection> battleRoyaleCorrection_;
    std::optional<game::erangel::AircraftExitRecovery> battleRoyaleExitRecovery_;
    std::optional<game::erangel::DescentActivationRecovery> battleRoyaleDescentRecovery_;
    bool battleRoyaleAirborne_ = false;
    bool battleRoyaleCanopyOpen_ = false;
    bool battleRoyaleLandingMontageFinished_ = false;
    bool battleRoyaleCanopySteered_ = false;
    float battleRoyaleCanopyForward_ = 0.f;
    float battleRoyaleCanopyRight_ = 0.f;
    std::optional<std::uint16_t> battleRoyaleCanopyStep_;
    bool handleBattleRoyaleCanopyInput(const Bunch& bunch, std::uint32_t component, unsigned field,
                                      BitReader& arguments);
    struct BattleRoyaleVehicleReplica {
        game::erangel::VehicleState* vehicle;
        std::uint32_t actor, seats, common, sync, movement;
        std::uint64_t revision = 0;
        std::array<std::uint32_t, 4> riderGuids{};
        game::training::VehicleDamage damage;
        game::erangel::MapSpot spot;
        float fuel = 0.f;
        bool parked=false;
        game::BattleRoyaleRound::Position velocity{};
        bool suspended = false;
        bool engineRunning = false;
        game::erangel::VehicleControlState controls{};
        std::chrono::steady_clock::time_point lastControlsSentAt{};
    };
    std::map<int, BattleRoyaleVehicleReplica> battleRoyaleVehicleReplicas_;
    unsigned battleRoyaleVehiclePlayer_ = 0;
    int battleRoyaleVehicleChannel_ = 0;
    int battleRoyaleVehicleSeat_ = -1;
    bool battleRoyaleVehicleAccess_ = false;
    CoastPathCheck battleRoyaleCoastPathCheck_;
    VehicleHitCheck battleRoyaleVehicleHitCheck_;
    std::optional<VehicleHitSource> battleRoyaleVehicleHitSource_;
    void handleBattleRoyaleVehicle(const Bunch& bunch, BitReader& reader);
    void moveBattleRoyaleVehicle(BitReader& reader);
    bool refuelBattleRoyaleVehicle(std::uint64_t instance);
    game::erangel::VehicleState* battleRoyaleVehicleByActor(std::uint32_t guid);
    const char* applyBattleRoyaleVehicleHit(std::uint32_t guid, const std::string& bone,
        const game::ffa::ReportedImpact& impact, const VehicleHitSource& source,
        std::chrono::steady_clock::time_point received);
    void switchBattleRoyaleSeat(int channel, int seat, bool death = false);
    void detachBattleRoyaleVehicleForDeath();
    std::optional<game::erangel::MapSpot> battleRoyaleDeathVehiclePosition_;
    VehicleMotionConstraint battleRoyaleVehicleMotionConstraint_;
    BattleRoyaleDoorRequest battleRoyaleDoorRequest_;
    BattleRoyaleDoorHit battleRoyaleDoorHit_;
    struct PendingWaterImpact {
        std::uint32_t weapon;
        game::impact::Event event;
        std::chrono::steady_clock::time_point ready;
    };
    std::vector<PendingWaterImpact> pendingWaterImpacts_;
    void cancelWaterImpact(std::uint32_t attack);
    WaterImpactProbe waterImpactProbe_;
    ThrowableSweep battleRoyaleThrowableSweep_;
    BattleRoyaleGroundHeight battleRoyaleGroundHeight_;
    SchoolRoofProbe schoolRoofCrossing_;
    SchoolRoofProbe schoolRoofSupport_;
    game::erangel::SchoolRoofLanding schoolRoofLanding_;
    std::chrono::steady_clock::time_point nextSchoolRoofLog_{};
    TerrainRecovery terrainRecovery_;
    std::optional<game::movement::TerrainRecovery> recoverTerrainPosition(
        game::training::collision::Vec3 position, bool trainingMap);
    std::chrono::steady_clock::time_point nextTerrainRecoveryLog_{};
    bool movementTerrainLoadAttempted_ = false;
    BattleRoyaleVisibilityCheck battleRoyaleVisibilityCheck_;
    std::map<game::erangel::DoorKey, int> battleRoyaleDoorChannels_;
    int battleRoyaleNextDoorChannel_ = 5800;
    void handleBattleRoyaleDoor(BitReader& arguments);
    std::optional<game::erangel::DoorKey> battleRoyaleDoorKey(const ClientObjectReference& reference) const;
    bool clientObjectHierarchy(const ClientObjectReference& reference, std::vector<std::string>& path) const;
    bool replyToIntentionalMatchLeave();
    bool queuePlayingCamera(bool restoreViewTarget, std::optional<bool> firstPerson = {});
    std::chrono::steady_clock::time_point intentionalLeaveDeadline_{};
    std::optional<std::int32_t> intentionalLeaveSequence_;
    void maybeHandleNativeHandshake(const Bunch& bunch,BitReader& reader);
    void maybeHandleNativeMovementState(const Bunch& bunch,BitReader& reader);
    std::uint32_t resolveTrainingReference(const ClientObjectReference& ref,std::int32_t channel);
    // The engine runs a connection on a single game thread; here the receive thread (onDatagram ->
    // queueAck/resendPacket -> flush) and the tick thread (replay -> queueBunch -> flush) both touch
    // the send buffer. Without this lock the two raced and the process died mid-replay (crash dumps
    // pubglite_headless.exe.2828/1948/8916). Recursive because flush nests inside writeToSendBuffer.
    mutable std::recursive_mutex mutex_;
    // The engine's LastSendTime; flush() compares it against kKeepAliveSeconds and updates it on
    // every datagram that leaves the connection (netconnection_418.cpp:869).
    std::chrono::steady_clock::time_point lastSendTime_ = std::chrono::steady_clock::now();
    std::size_t datagramsIn_ = 0;
    std::size_t datagramsOut_ = 0;
    std::size_t keepalivesSent_ = 0;
    std::size_t bunchesSent_ = 0;
    std::size_t messagesReceived_ = 0;
    std::size_t acksSent_ = 0;
    game::impact::Admission impactAdmission_;
    std::vector<game::impact::Event> impactEvents_;
    std::set<std::uint32_t> impactExports_;
    std::uint32_t impactEmitterActor_=0,impactEmitterComponent_=0,impactEmitterOwner_=0;
    std::chrono::steady_clock::time_point impactOutputWindow_{};
    unsigned impactOutputCount_=0;

};

}  // namespace ogbg::net

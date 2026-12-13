#include "game/ErangelVehicleMovementBase.h"
#include "game/TrainingVehicleMovementWire.h"
#include "game/TrainingVehicleSeatWire.h"
#include "game/TrainingConsumableMovement.h"
#include "game/TrainingReload.h"
#include "game/ShellReloadDurations.h"
#include "game/TrainingMovementWire.h"
#include "game/TrainingRepMovementWire.h"
#include "game/TrainingGrenadeDefaults.h"
#include "game/TrainingGrenadeLaunch.h"
#include "game/TrainingCapsuleVisibility.h"
#include "game/TrainingFlashCurve.h"
#include "game/TrainingGrenadeDamage.h"
#include "game/TrainingFallDamage.h"
#include "game/FfaHitCandidate.h"
#include "game/FfaReportedHits.h"
#include "game/FfaDamageModel.h"
#include "game/FfaDamageWire.h"
#include "game/FfaFatalNoticeWire.h"
#include "game/TrainingWater.h"
#include "game/TrainingSwimTransition.h"
#include "game/TrainingVaultWire.h"
#include "game/TrainingItemCatalog.h"
#include "game/ErangelPreparationItems.h"
#include "game/ErangelCanopyWire.h"
#include "game/TrainingAttachmentCompatibility.h"
#include "game/TrainingPickupWire.h"
#include "game/TrainingDropWire.h"
#include "game/TrainingWorldPickupWire.h"
#include "game/TrainingRifles.h"
#include "game/TrainingUseWire.h"
#include "game/TrainingSkillWire.h"
#include "game/TrainingAvatarWire.h"
#include "game/TrainingCapacity.h"
#include "game/EquipmentDurability.h"
#include "game/BodieTeamRules.h"
#include "game/PeriverkaSpawns.h"
#include "game/PeriverkaRandomItemData.h"
#include "game/PeriverkaMovementBase.h"
#include "net/UeNetConnection.h"
#include "game/ErangelBotHitHistory.h"
#include "core/PlayerWatch.h"
#include "game/FfaPeekState.h"
#include "game/PeriverkaBotNavigation.h"
#include "game/TrainingSceneCollision.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <cctype>
#include <fstream>
#include <limits>

#include "core/Log.h"
#include "game/WeaponWire.h"

namespace ogbg::net {
namespace {

// WriteBitsToSendBuffer only ever fills one datagram: it flushes when the buffer cannot take the
// next entry (netconnection_418.cpp:1367), so the send buffer is bounded by one packet's bits.
// Lite's measured MaxPacket is about 1224 bytes. Leave handler/header room:
// a native startup can queue several actors in one tick, unlike the paced capture.
constexpr std::size_t kSendBufferBits = 1200 * 8;

float itemWorldLimit() {
    return std::getenv("LITE_CPP_MATCH_ERANGEL_BR") ? game::erangel::kMapWidth : 400000.f;
}

bool validItemPosition(const float (&position)[3]) {
    const float limit = itemWorldLimit();
    return std::all_of(std::begin(position),std::end(position),[limit](float coordinate) {
        return std::isfinite(coordinate) && std::abs(coordinate) <= limit;
    });
}

// Thresholds and recovery actions are read from the installed Lite 1.4.2.681
// EnergyEffactPhase and buff_EnergyPhase1..4 assets.
int trainingBoostPhase(float energy){
    return energy<=0.0f?0:energy<=20.0f?1:energy<=60.0f?2:energy<=90.0f?3:4;
}
std::chrono::seconds trainingBoostHealInterval(int phase){return std::chrono::seconds(phase==4?7:8);}


// Handler bits in front of the packet id: the AES "encryption enabled" flag
// (research/aeshandler_418.cpp:132) and the stateless "bHandshakePacket" flag
// (research/stateless_418.cpp:548). Both are 0 for every connected, unencrypted packet.
constexpr std::size_t kHandlerBits = 2;
// Two termination bits close every datagram: the UNetConnection one (netconnection_418.cpp:781)
// and the PacketHandler one (packethandler_418.cpp:459-464).
constexpr std::size_t kTerminationBits = 2;

std::string hex(const unsigned char* data, std::size_t size) {
    std::string text;
    text.reserve(size * 3);
    for (std::size_t i = 0; i < size; ++i) {
        char byte[4];
        std::snprintf(byte, sizeof(byte), "%02x", data[i]);
        text += byte;
        text += ' ';
    }
    if (!text.empty()) {
        text.pop_back();
    }
    return text;
}

// Returns the number of readable bits left after one termination bit is stripped, which is the
// engine's "walk down from the top until a set bit shows up" scan (packethandler_418.cpp:331-343
// and netconnection_418.cpp:701-712 both run it, once per layer). The terminator is not content,
// so the position it sits at is the new bit count.
std::size_t trimTerminationBit(const unsigned char* data, std::size_t bitCount) {
    for (std::size_t at = bitCount; at > 0; --at) {
        if ((data[(at - 1) / 8] >> ((at - 1) % 8)) & 1u) {
            return at - 1;
        }
    }
    return 0;
}

}  // namespace

const char* UeNetConnection::messageName(unsigned type) {
    switch (type) {
    case NMT_Hello:
        return "NMT_Hello";
    case NMT_Welcome:
        return "NMT_Welcome";
    case NMT_Upgrade:
        return "NMT_Upgrade";
    case NMT_Challenge:
        return "NMT_Challenge";
    case NMT_Netspeed:
        return "NMT_Netspeed";
    case NMT_Login:
        return "NMT_Login";
    case NMT_Failure:
        return "NMT_Failure";
    case NMT_Join:
        return "NMT_Join";
    case NMT_JoinSplit:
        return "NMT_JoinSplit";
    case NMT_Skip:
        return "NMT_Skip";
    case NMT_Abort:
        return "NMT_Abort";
    case NMT_PCSwap:
        return "NMT_PCSwap";
    case NMT_ActorChannelFailure:
        return "NMT_ActorChannelFailure";
    case NMT_DebugText:
        return "NMT_DebugText";
    case NMT_NetGUIDAssign:
        return "NMT_NetGUIDAssign";
    case NMT_SecurityViolation:
        return "NMT_SecurityViolation";
    case NMT_GameSpecific:
        return "NMT_GameSpecific";
    case NMT_EncryptionAck:
        return "NMT_EncryptionAck";
    default:
        return "unknown control message";
    }
}

UeNetConnection::UeNetConnection(sockaddr_in peer, std::string address, SendDatagram send)
    : peer_(peer),
      address_(std::move(address)),
      send_(std::move(send)),
      sendBuffer_(kSendBufferBits),
      inReliable_(kMaxChannels, 0),
      outReliable_(kMaxChannels, 0),
      sentPackets_(kMaxPacketId), sentPacketIds_(kMaxPacketId,-1) {}

void UeNetConnection::initSequences(std::int32_t clientSequence, std::int32_t serverSequence) {
    const std::int32_t client = clientSequence & (kMaxPacketId - 1);
    const std::int32_t server = serverSequence & (kMaxPacketId - 1);
    inPacketId_ = client - 1;
    outPacketId_ = server;
    outAckPacketId_ = server - 1;
    initInReliable_ = client & (kMaxChSequence - 1);
    initOutReliable_ = server & (kMaxChSequence - 1);
    std::fill(inReliable_.begin(), inReliable_.end(), initInReliable_);
    std::fill(outReliable_.begin(), outReliable_.end(), initOutReliable_);
    lastSendTime_ = std::chrono::steady_clock::now();
    ogbg::log::info("net", "sequence seeded for " + address_ + ": in=" +
                                 std::to_string(inPacketId_) + " out=" +
                                 std::to_string(outPacketId_) + " acked=" +
                                 std::to_string(outAckPacketId_) + " reliable out starts at " +
                                 std::to_string(initOutReliable_ + 1));
}

void UeNetConnection::close(const char* reason) {
    finishWeaponBehavior(reason);
    if(watchPlayerId_&&!closed_)watch::emit("leave",watch::Fields().integer("id",watchPlayerId_));
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (closed_) {
        return;
    }
    closed_ = true;
    sendBuffer_.reset();
    ogbg::log::warn("net", "connection to " + address_ + " closed: " + reason);
}

std::string UeNetConnection::describe() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return address_ + " in=" + std::to_string(inPacketId_) +
           " out=" + std::to_string(outPacketId_) + " acked=" +
           std::to_string(outAckPacketId_) + " rx=" + std::to_string(datagramsIn_) +
           " tx=" + std::to_string(datagramsOut_) + (nativePlayer_ ? std::string(" sprint=")+(trainingSprinting_?"1":"0")+(trainingHasClientMove_ ? " client_move="+std::to_string(trainingClientMoveMode_)+" client_pos="+std::to_string(trainingClientLocation_[0])+","+std::to_string(trainingClientLocation_[1])+","+std::to_string(trainingClientLocation_[2]) : "")+(trainingHasVault_ ? " last_vault="+std::to_string(trainingLastVaultAnimation_)+" ledge="+std::to_string(trainingLastVaultLedge_) : "") : "") + " keepalives=" +
           std::to_string(keepalivesSent_) + " msgs=" + std::to_string(messagesReceived_);
}

void UeNetConnection::writeToSendBuffer(const unsigned char* bits, std::size_t bitCount) {
    // 14 bits for OutPacketId must also fit when sendBuffer_ is currently empty.
    if ((sendBuffer_.numBits() == 0 ? 14u : sendBuffer_.numBits()) + bitCount + kTerminationBits > kSendBufferBits) {
        flush();
    }
    // The packet id is written exactly once per datagram, in front of its first entry (:1377-1383).
    if (sendBuffer_.numBits() == 0) {
        sendBuffer_.writeIntWrapped(outPacketId_, kMaxPacketId);
    }
    if (bitCount != 0) {
        sendBuffer_.serializeBits(bits, bitCount);
    }
}

bool UeNetConnection::flush() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!closed_ && intentionalLeaveSequence_ &&
        std::chrono::steady_clock::now() >= intentionalLeaveDeadline_) {
        close("the peer left the match intentionally");
        return false;
    }
    if (!closed_) {
        const auto now = std::chrono::steady_clock::now();
        for (std::size_t index = 0; index < equipmentAvatarStates_.size(); ++index) {
            auto& state = equipmentAvatarStates_[index];
            if (!state.pending || state.removalSequence || now < state.readyAt) continue;
            const auto update = *state.pending;
            state.pending.reset();
            if (!sendTrainingWearableAvatar(kFirstEquipmentAvatarSlot + static_cast<int>(index),
                                           update.item, update.instance, update.type, false)) return false;
        }
    }
    // FlushNet's send condition, verbatim (netconnection_418.cpp:755): bits in the buffer, or a
    // silent connection whose keepalive interval elapsed. InternalAck has no counterpart here -
    // we never queue acks for ourselves. The keepalive is additionally gated on
    // HasReceivedClientPacket (:752, InReliable[0] != InitInReliable) because Tick (:1898-1906)
    // refuses to flush on the server until the client's first control bunch arrived.
    const bool hasClientPacket = inReliable_[0] != initInReliable_;
    const bool keepaliveDue =
        hasClientPacket &&
        std::chrono::duration<double>(std::chrono::steady_clock::now() - lastSendTime_).count() >
            kKeepAliveSeconds;
    if (sendBuffer_.numBits() == 0 && !keepaliveDue) {
        return true;
    }
    if (closed_) {
        sendBuffer_.reset();
        return false;
    }
    const bool keepalive = sendBuffer_.numBits() == 0;
    if (keepalive) {
        // "If sending keepalive packet, still write the packet id" (:766-770): WriteBitsToSendBuffer
        // is called with a null body purely so OutPacketId lands in front of the termination bits.
        // The datagram is then 18 bits - AES, handshake, packet id, both terminators - i.e. three
        // bytes ending in 0x03, exactly the captured 9c2b03/a02b03 run of ids 2791..2806.
        writeToSendBuffer(nullptr, 0);
    }

    BitWriter body(sendBuffer_.numBits() + kHandlerBits + kTerminationBits + 8);
    body.writeBit(0);  // AES: encryption stays off until a key is negotiated
    body.writeBit(0);  // stateless: this is not a handshake packet
    body.serializeBits(sendBuffer_.data(), sendBuffer_.numBits());
    body.writeBit(1);  // UNetConnection termination bit (netconnection_418.cpp:781)
    body.writeBit(1);  // PacketHandler termination bit (packethandler_418.cpp:459-464)
    if (body.isError()) {
        sendBuffer_.reset();
        ogbg::log::error("net", "outgoing datagram to " + address_ + " overflowed");
        return false;
    }

    // Server -> client connected packets carry no connection tag: the client starts parsing at
    // bit 0 as AES, bit 1 as handshake (netconnection_418.cpp:940). Prepending the 4-byte tag we
    // receive from it makes those two bits come from the tag instead, so the peer either drops the
    // datagram as a handshake packet or, worse, decodes a bogus packet id out of it - which bumps
    // its InPacketId and makes every following real packet look out of order, so it is never
    // acknowledged and the client closes the control channel.
    auto result = udp::DatagramResult::PacketLost;
    if(trainingDropNextRestorePacketForTest_&&!pendingPacket_.empty()){
        trainingDropNextRestorePacketForTest_=false;
        ogbg::log::info("net","test-only outgoing restore packet dropped; id="+std::to_string(outPacketId_));
    } else {
        result = sendPacket(body);
    }

    // Remember what this packet id carried until the peer acknowledges it, so a skipped id can be
    // resent verbatim.
    const auto slot=static_cast<std::size_t>(outPacketId_ & (kMaxPacketId-1));
    sentPackets_[slot] = std::move(pendingPacket_);
    sentPacketIds_[slot] = outPacketId_;
    pendingPacket_.clear();

    // OutPacketId++ happens once the datagram left the connection (:861),
    // and LastSendTime follows it (:869) - keepalives consume ids and restart the interval too.
    // Keep absolute sequence numbers internally. Only serialization and ring indexing wrap.
    lastSendTime_ = std::chrono::steady_clock::now();
    if (observerOnly_ && result == udp::DatagramResult::Sent && !sentPackets_[slot].empty() &&
        lastSendTime_ >= observerNextPing_) {
        observerPingPacket_ = outPacketId_;
        observerPingSentAt_ = lastSendTime_;
        observerNextPing_ = lastSendTime_ + std::chrono::seconds(1);
    }
    if(nativePlayer_&&result==udp::DatagramResult::Sent&&(outPacketId_&15)==0){
        if(watchSentAt_.size()>=64)watchSentAt_.erase(watchSentAt_.begin());
        watchSentAt_[outPacketId_]=std::chrono::steady_clock::now();
    }
    ++outPacketId_;
    sendBuffer_.reset();
    if (result == udp::DatagramResult::Sent) {
        ++datagramsOut_;
        if (keepalive) {
            ++keepalivesSent_;
        }
    }
    // An isolated send error is equivalent to a datagram lost in transit. A later ACK lets
    // the existing resend path recover the reliable bunches kept above.
    return result != udp::DatagramResult::Failed;
}

udp::DatagramResult UeNetConnection::sendPacket(const BitWriter& body) {
    BitWriter packet(body.numBits() + 8);
    packet.serializeBits(body.data(), body.numBits());
    if (packet.isError()) {
        ogbg::log::error("net", "outgoing datagram to " + address_ + " overflowed");
        return udp::DatagramResult::Failed;
    }
    const auto result = send_ ? send_(packet.data(), packet.numBytes(), peer_)
                              : udp::DatagramResult::Failed;
    if (result == udp::DatagramResult::Failed) {
        ogbg::log::warn("net", "sendto " + address_ + " failed");
    } else if(result == udp::DatagramResult::Sent && std::getenv("LITE_CPP_NET_TRACE")) {
        ogbg::log::info("net", "tx " + std::to_string(packet.numBytes()) + " B to " + address_ +
                                   ": " + hex(packet.data(), packet.numBytes()));
    }
    return result;
}

void UeNetConnection::queueAck(std::int32_t ackPacketId) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    // SendAck (:1461-1509): discriminator bit, the acknowledged packet id, then the shipping build's
    // frame-time bit, then the packed kBytes/s we are receiving at.
    BitWriter ack(64);
    ack.writeBit(1);
    ack.writeIntWrapped(ackPacketId, kMaxPacketId);
    ack.writeBit(0);
    ack.writeIntPacked(0);
    if (ack.isError()) {
        return;
    }
    writeToSendBuffer(ack.data(), ack.numBits());
    ++acksSent_;
}

bool UeNetConnection::queueControlMessage(MessageType type,
                                          const std::function<void(BitWriter&)>& parameters) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    Bunch bunch;
    bunch.reliable = true;
    bunch.chIndex = 0;
    bunch.chType = kChTypeControl;
    const bool queued = queueBunch(bunch, [type, parameters](BitWriter& writer) {
        writer.writeUInt8(static_cast<unsigned char>(type));
        if (parameters) {
            parameters(writer);
        }
    });
    if (queued) {
        ogbg::log::debug("net", "queued " + std::string(messageName(type)) + " for " + address_);
    }
    return queued;
}

void UeNetConnection::setBodiePreparationGate(std::optional<std::size_t> physicalSeat) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    bodiePreparationGateSeat_ = physicalSeat;
    nextBodieGateCorrection_ = {};
}

void UeNetConnection::resetBodieResultDelivery() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    ++bodieRoundGeneration_;
    bodieFinishedPhaseDeliveredAt_ = {};
    bodieResultDeliveredAt_ = {};
}

std::chrono::steady_clock::time_point UeNetConnection::bodieFinishedPhaseDeliveredAt() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return bodieFinishedPhaseDeliveredAt_;
}

std::chrono::steady_clock::time_point UeNetConnection::bodieResultDeliveredAt() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return bodieResultDeliveredAt_;
}

bool UeNetConnection::queueBunch(Bunch bunch, const std::function<void(BitWriter&)>& payloadBits) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (closed_ || !payloadBits || bunch.chIndex < 0 || bunch.chIndex >= kMaxChannels) {
        return false;
    }
    BitWriter payload(kMaxBunchDataBits + 8);
    payloadBits(payload);
    if (payload.isError()) {
        ogbg::log::error("net", "channel " + std::to_string(bunch.chIndex) + " payload does not fit in one bunch for " + address_);
        return false;
    }
    if (observerPlaybackEnabled_ && bunch.chType == kChTypeActor && !bunch.observerImmediate) {
        const auto now = std::chrono::steady_clock::now();
        // A fragmented property update must be playable in one tick and
        // cannot have a live transport message inserted between its parts.
        if (bunch.partialInitial) observerFragmentFrame_ = now;
        const auto frame = bunch.partial && observerFragmentFrame_ != decltype(now){} ? observerFragmentFrame_ : now;
        if (bunch.partialFinal) observerFragmentFrame_ = {};
        bunch.dataBits = static_cast<std::int32_t>(payload.numBits());
        if (observerPresentation_.push(frame,
            SentBunch{bunch, {payload.data(), payload.data() + payload.numBytes()}}, payload.numBytes())) return true;
        close("observer presentation queue overflow");
        observerPresentation_.clear();
        return false;
    }
    return writeOutgoingBunch(bunch,payload.data(),payload.numBits());
}

bool UeNetConnection::advanceObserverPresentation(std::chrono::steady_clock::time_point now) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (closed_) return false;
    return observerPresentation_.dispatch(now,[&](const SentBunch& entry) {
        if (entry.bunch.observerFollowOnly && observerCameraMode_ == ObserverCameraMode::Free) return true;
        return writeOutgoingBunch(entry.bunch,entry.payload.data(),entry.bunch.dataBits);
    });
}

bool UeNetConnection::writeOutgoingBunch(Bunch bunch, const unsigned char* data, std::size_t bits) {
    const std::size_t channel = static_cast<std::size_t>(bunch.chIndex);
    if (bunch.bodieRoundMessage != BodieRoundMessage::None)
        bunch.bodieRoundGeneration = bodieRoundGeneration_;
    if (bunch.reliable) {
        // UChannel::PrepBunch, datachannel_418.cpp:1006: every channel counts its own reliable
        // bunches, and InitSequence seeded them all to the same value.
        bunch.chSequence = ++outReliable_[channel];
    }

    const auto bytes = (bits + 7) / 8;
    bunch.dataBits = static_cast<std::int32_t>(bits);
    BitWriter header(kMaxBunchDataBits + 64);
    writeBunchHeader(header, bunch, bunch.dataBits);
    if (header.isError()) {
        if (bunch.reliable) {
            --outReliable_[channel];
        }
        return false;
    }

    // A bunch is one atomic packet entry. Flushing between its header and payload
    // makes both resulting datagrams undecodable and can close the peer's channel.
    // Note: when sendBuffer_ is empty, writeToSendBuffer prepends the 14-bit OutPacketId.
    if ((sendBuffer_.numBits() == 0 ? 14u : sendBuffer_.numBits()) + header.numBits() + bits + kTerminationBits > kSendBufferBits) {
        if (!flush()) {
            if (bunch.reliable) --outReliable_[channel];
            return false;
        }
    }
    writeToSendBuffer(header.data(), header.numBits());
    writeToSendBuffer(data, bits);
    if (bunch.reliable) {
        // Keep the exact header+payload so a nak can resend this bunch with its original sequence
        // (UNetConnection::ReceivedPacket resends every reliable packet the peer skipped,
        // netconnection_418.cpp:1021-1060).
        std::vector<unsigned char> copy;
        if (bytes) copy.assign(data,data + bytes);
        pendingPacket_.push_back(SentBunch{bunch,std::move(copy)});
    }
    ++bunchesSent_;
    if(std::getenv("LITE_CPP_NET_TRACE"))ogbg::log::info("net",
                    "ch" + std::to_string(bunch.chIndex) + " " +
                        std::to_string(bits) + " payload bits" +
                        (bunch.open ? " [open]" : "") + (bunch.close ? " [close]" : "") +
                        (bunch.reliable ? " reliable seq " + std::to_string(bunch.chSequence)
                                        : " unreliable") +
                        " to " + address_ + ": " + hex(data, bytes));
    return !sendBuffer_.isError();
}

void UeNetConnection::resendPacket(std::int32_t packetId) {
    const auto slot=static_cast<std::size_t>(packetId & (kMaxPacketId-1));
    if (sentPacketIds_[slot]!=packetId) return;
    // Detach before flush: the output ring may reuse this storage.
    auto bunches=std::move(sentPackets_[slot]);
    sentPackets_[slot].clear();
    sentPacketIds_[slot]=-1;
    for (const SentBunch& sent : bunches) {
        BitWriter header(kMaxBunchDataBits + 64);
        writeBunchHeader(header, sent.bunch, sent.bunch.dataBits);
        if (header.isError()) {
            break;
        }
        if ((sendBuffer_.numBits() == 0 ? 14u : sendBuffer_.numBits()) + header.numBits() + sent.bunch.dataBits + kTerminationBits > kSendBufferBits && !flush()) break;
        writeToSendBuffer(header.data(), header.numBits());
        writeToSendBuffer(sent.payload.data(), sent.bunch.dataBits);
        // A retransmission can also be lost. Retain it under its NEW packet ID.
        pendingPacket_.push_back(sent);
        ogbg::log::info("net", "resend ch" + std::to_string(sent.bunch.chIndex) + " seq " +
                                   std::to_string(sent.bunch.chSequence) + " from packet " +
                                   std::to_string(packetId) + " to " + address_);
    }
    flush();
}

bool UeNetConnection::snapshotReliableBarrier(ReliableAckBarrier& barrier) const{
    barrier.clear();
    for(std::size_t i=0;i<sentPackets_.size();++i)if(sentPacketIds_[i]>=0)
        for(const auto& sent:sentPackets_[i])barrier.track(sent.bunch.chIndex,sent.bunch.chSequence);
    return !barrier.empty();
}

void UeNetConnection::writeBunchHeader(BitWriter& writer, const Bunch& bunch,
                                       std::int32_t dataBits) {
    // SendRawBunch (:1520-1556), field for field.
    writer.writeBit(0);  // IsAck
    writer.writeBit(bunch.open || bunch.close ? 1 : 0);
    if (bunch.open || bunch.close) {
        writer.writeBit(bunch.open ? 1 : 0);
        writer.writeBit(bunch.close ? 1 : 0);
        if (bunch.close) {
            writer.writeBit(bunch.dormant ? 1 : 0);
        }
    }
    writer.writeBit(0);  // bIsReplicationPaused
    writer.writeBit(bunch.reliable ? 1 : 0);
    writer.writeIntWrapped(bunch.chIndex, kMaxChannels);
    writer.writeBit(bunch.hasPackageMapExports ? 1 : 0);
    writer.writeBit(bunch.hasMustBeMappedGuids ? 1 : 0);
    writer.writeBit(bunch.partial ? 1 : 0);
    if (bunch.reliable) {
        writer.writeIntWrapped(bunch.chSequence, kMaxChSequence);
    }
    if (bunch.partial) {
        writer.writeBit(bunch.partialInitial ? 1 : 0);
        writer.writeBit(bunch.partialFinal ? 1 : 0);
    }
    if (bunch.reliable || bunch.open) {
        writer.writeIntWrapped(bunch.chType, kChTypeMax);
    }
    writer.writeIntWrapped(dataBits, kMaxBunchDataBits);
}

bool UeNetConnection::readBunchHeader(BitReader& reader, Bunch& bunch) {
    // The mirror image of the writer, at netconnection_418.cpp:1113-1153.
    const bool hasOpenClose = reader.readBit() != 0;
    if (hasOpenClose) {
        bunch.open = reader.readBit() != 0;
        bunch.close = reader.readBit() != 0;
        if (bunch.close) {
            bunch.dormant = reader.readBit() != 0;
        }
    }
    reader.readBit();  // bIsReplicationPaused, not modelled here
    bunch.reliable = reader.readBit() != 0;
    bunch.chIndex = reader.readIntWrapped(kMaxChannels);
    bunch.hasPackageMapExports = reader.readBit() != 0;
    bunch.hasMustBeMappedGuids = reader.readBit() != 0;
    bunch.partial = reader.readBit() != 0;

    if (bunch.chIndex < 0 || bunch.chIndex >= kMaxChannels) {
        return false;
    }
    if (bunch.reliable) {
        bunch.chSequence = ueMakeRelative(reader.readIntWrapped(kMaxChSequence),
                                          inReliable_[static_cast<std::size_t>(bunch.chIndex)],
                                          kMaxChSequence);
    } else if (bunch.partial) {
        bunch.chSequence = inPacketId_;
    }
    if (bunch.partial) {
        bunch.partialInitial=reader.readBit()!=0;
        bunch.partialFinal=reader.readBit()!=0;
    }
    if (bunch.reliable || bunch.open) {
        bunch.chType = reader.readIntWrapped(kChTypeMax);
    }
    bunch.dataBits = reader.readIntWrapped(kClientBunchDataMax);
    return !reader.isError() && bunch.dataBits >= 0 &&
           static_cast<std::size_t>(bunch.dataBits) <= reader.bitsLeft();
}

bool UeNetConnection::onDatagram(const std::vector<unsigned char>& datagram) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    ++datagramsIn_;
    if (closed_) {
        return true;
    }
    if (datagram.size() <= kPeerHeaderBytes) {
        ogbg::log::warn("net", "datagram too short to carry a game packet from " + address_);
        return true;
    }

    // Every datagram closes with two termination bits: the PacketHandler one, stripped by
    // Incoming_Internal (packethandler_418.cpp:327-352), and the UNetConnection one, stripped by
    // ReceivedRawPacket (:699-715). Each scan also discards the byte alignment above it.
    if (datagram.back() == 0) {
        close("packet with 0's in the last byte");
        return true;
    }
    std::size_t readableBits = trimTerminationBit(datagram.data(), datagram.size() * 8);
    readableBits = trimTerminationBit(datagram.data(), readableBits);
    if (readableBits <= kPeerHeaderBytes * 8 + kHandlerBits) {
        return true;
    }

    BitReader reader(datagram.data(), readableBits);
    if(std::getenv("LITE_CPP_NET_TRACE"))ogbg::log::info("net", "rx " + std::to_string(datagram.size()) + " B from " + address_ +
                               " (" + std::to_string(readableBits) + " bits): " +
                               hex(datagram.data(), datagram.size()));
    reader.skipBits(kPeerHeaderBytes * 8);  // the peer's own connection tag, not used for routing
    if (reader.readBit() != 0) {
        ogbg::log::warn("net", "encrypted game packet from " + address_ +
                                   "; no key was negotiated, dropped");
        return true;
    }
    if (reader.readBit() != 0) {
        return false;  // handshake bit set: this datagram belongs to StatelessConnect
    }

    const std::int32_t packetId =
        ueMakeRelative(reader.readIntWrapped(kMaxPacketId), inPacketId_, kMaxPacketId);
    if (packetId <= inPacketId_) {
        // Replay or a retransmission we already counted; the engine drops it without acking.
        ogbg::log::debug("net", "stale packet id " + std::to_string(packetId) + " from " +
                                    address_ + " (expecting > " + std::to_string(inPacketId_) + ")");
        return true;
    }
    if (packetId > inPacketId_ + 1) {
        ogbg::log::warn("net", "lost " + std::to_string(packetId - inPacketId_ - 1) +
                                   " packet(s) from " + address_);
    }
    inPacketId_ = packetId;

    bool skipAck = false;
    while (!reader.atEnd() && !closed_) {
        if (reader.bitsLeft() < 24) {
            break;
        }

        if (reader.readBit() != 0) {
            const std::int32_t ackId = ueMakeRelative(reader.readIntWrapped(kMaxPacketId),
                                                      outAckPacketId_, kMaxPacketId);
            reader.readBit();  // frame-time request; shipping never reads a byte behind it
            reader.readIntPacked();
            if (reader.isError()) { skipAck=true; break; }
            if (ackId >= outPacketId_) {
                ogbg::log::warn("net", "ignored acknowledgement for an unsent packet");
                continue;
            }
            if (observerPingPacket_ && ackId == *observerPingPacket_) {
                const auto elapsed = std::chrono::steady_clock::now() - observerPingSentAt_;
                const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
                observerPing_ = static_cast<std::uint8_t>(std::clamp<long long>((milliseconds + 2) / 4, 1LL, 255LL));
                observerPingPacket_.reset();
            }
            if(auto sample=watchSentAt_.find(ackId);sample!=watchSentAt_.end()){
                const auto ms=std::chrono::duration<float,std::milli>(std::chrono::steady_clock::now()-sample->second).count();
                if(ms>=0.f&&ms<10000.f)watchRttMs_=ms;
                watchSentAt_.erase(sample);
            }
            if (ackId > outAckPacketId_) {
                if(ackId>outAckPacketId_+1)watchNaks_+=ackId-outAckPacketId_-1;
                if (ackId > outAckPacketId_ + 1) {
                    ogbg::log::warn("net", "virtual nak from " + address_ + ": it missed packet(s) " +
                                               std::to_string(outAckPacketId_ + 1) + ".." +
                                               std::to_string(ackId - 1));
                    for (std::int32_t pid = outAckPacketId_ + 1; pid < ackId; ++pid) {
                        resendPacket(pid);
                    }
                }
                const auto slot=static_cast<std::size_t>(ackId & (kMaxPacketId-1));
                bool intentionalLeaveDelivered = false;
                if (sentPacketIds_[slot]==ackId) {
                    for(const auto& sent:sentPackets_[slot]){
                        if (sent.bunch.chIndex == 2 && intentionalLeaveSequence_ &&
                            sent.bunch.chSequence == *intentionalLeaveSequence_)
                            intentionalLeaveDelivered = true;
                        if (sent.bunch.chIndex == trainingPawnChannel_) {
                            for (auto& state : equipmentAvatarStates_) {
                                if (!state.removalSequence || sent.bunch.chSequence != state.removalSequence) continue;
                                state.removalSequence = 0;
                                state.readyAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(90);
                            }
                        }
                        if (ffaDeathBoxAutoPickupSequence_ != 0 && sent.bunch.chIndex == 5 &&
                            sent.bunch.chSequence == ffaDeathBoxAutoPickupSequence_)
                            ffaDeathBoxAutoPickupSequence_ = 0;
                        if(trainingRestoredAmmoActor_)trainingRestoredAmmoBarrier_.acknowledge(sent.bunch.chIndex,sent.bunch.chSequence);
                        if(sent.bunch.ffaResultTraceRank>0)ogbg::log::info("ffa-result", "native results packet acknowledged; rank="+std::to_string(sent.bunch.ffaResultTraceRank));
                        if (sent.bunch.bodieRoundGeneration == bodieRoundGeneration_) {
                            if (sent.bunch.bodieRoundMessage == BodieRoundMessage::FinishedPhase &&
                                bodieFinishedPhaseDeliveredAt_ == std::chrono::steady_clock::time_point{})
                                bodieFinishedPhaseDeliveredAt_ = std::chrono::steady_clock::now();
                            if (sent.bunch.bodieRoundMessage == BodieRoundMessage::Results &&
                                bodieResultDeliveredAt_ == std::chrono::steady_clock::time_point{}) {
                                bodieResultDeliveredAt_ = std::chrono::steady_clock::now();
                                ogbg::log::info("bodie", "team result acknowledged; player="+address_);
                            }
                        }
                    }
                    sentPackets_[slot].clear();
                    sentPacketIds_[slot]=-1;
                }
                outAckPacketId_ = ackId;
                if (intentionalLeaveDelivered) {
                    close("the peer left the match intentionally");
                    break;
                }
                if(trainingRestoredAmmoActor_&&trainingRestoredAmmoBarrier_.empty()){
                    const auto actor=trainingRestoredAmmoActor_;const auto switchSlot=trainingRestoredSwitchSlot_;trainingRestoredAmmoActor_=0;trainingRestoredSwitchSlot_=0;
                    if(!trainingRestoredLifeAmmo_.empty()){
                        if(switchSlot&&!switchTrainingWeapon(switchSlot,false,true)){close("respawn active weapon synchronization failed");break;}
                        bool complete=true;
                        for(const auto& saved:trainingRestoredLifeAmmo_){
                            bool owned=false;for(const auto& entry:trainingWeapons_)if(entry.second.actor==saved.actor&&entry.second.channel==saved.channel)owned=true;
                            if(!owned)continue;
                            Bunch update;update.chIndex=saved.channel;update.chType=kChTypeActor;update.reliable=true;
                            if(!queueBunch(update,[&](BitWriter&w){game::weapon::ammunition(w,saved.clip,saved.clipId);}))complete=false;
                        }
                        trainingRestoredLifeAmmo_.clear();
                        if(!complete||!flush()){close("respawn weapon ammunition synchronization failed");break;}
                        ogbg::log::info("ammo","respawn weapon ammunition restored after client acknowledgement");
                    }else if(actor==trainingWeaponGuid_){
                        // Newly selected ground firearms can report their
                        // factory mode as part of the client's equip setup.
                        if(switchSlot&&testFfaDropRegister_)for(auto& entry:trainingWeapons_)if(entry.second.actor==actor){
                            entry.second.initialFireModeUntil=std::chrono::steady_clock::now()+std::chrono::milliseconds(150);
                            break;
                        }
                        if((switchSlot&&!switchTrainingWeapon(switchSlot,true,true))||!sendTrainingMagazine()||!flush()){
                            close("restored weapon synchronization failed");break;
                        }
                        ogbg::log::info("ammo","restored weapon ammunition sent after client acknowledgement; clip="+std::to_string(trainingMagazine_)+" deferredSwitch="+std::to_string(switchSlot));
                    }else {
                        const auto owner = std::find_if(trainingWeapons_.begin(),trainingWeapons_.end(),
                            [actor](const auto& entry){return entry.second.actor==actor;});
                        if(owner!=trainingWeapons_.end()){
                            const auto& weapon=owner->second;
                            if(!queueTrainingMagazine(weapon.channel,weapon.magazine,weapon.clipId)||!flush()){
                                close("stowed weapon ammunition synchronization failed");break;
                            }
                        }
                    }
                }
            }
            continue;
        }

        Bunch bunch;
        if (!readBunchHeader(reader, bunch)) {
            // A malformed bunch header must NOT be acked: acking a dropped reliable bunch causes
            // the client to advance ChSequence while the server waits forever in waitingReliable_,
            // deadlocking Channel 2 RPCs (shooting, stop-fire, reload). Suppressing the ack triggers
            // clean retransmission.
            skipAck = true;
            ogbg::log::warn("net", "bunch header did not parse from " + address_ +
                                       "; dropping the remaining " +
                                       std::to_string(reader.bitsLeft()) +
                                       " bits, packet ack suppressed for retransmission");
            break;
        }

        std::vector<unsigned char> payload(static_cast<std::size_t>((bunch.dataBits + 7) / 8), 0);
        reader.serializeBits(payload.data(), static_cast<std::size_t>(bunch.dataBits));
        if (reader.isError()) {
            close("bunch data overflowed the packet");
            skipAck = true;
            break;
        }
        receiveBunch(bunch, std::move(payload));
    }

    if (!skipAck && !closed_) {
        queueAck(inPacketId_);
    }
    // No flush here, on purpose: the engine queues the ack in ReceivedPacket but only sends it from
    // UNetConnection::Tick -> FlushNet (netconnection_418.cpp:1898-1906), once per tick. Flushing on
    // every received datagram turns the link into an ack ping-pong clocked by the peer's frame rate
    // (the client flushes once per rendered frame, ~2 ms on an empty scene): the live session hit
    // 12k datagrams in 40 s and the client raised its network-lag warning immediately.
    return true;
}

void UeNetConnection::receiveBunch(const Bunch& bunch, std::vector<unsigned char> payload) {
    const auto channel=static_cast<std::size_t>(bunch.chIndex);
    if (!bunch.reliable) { dispatchReceivedBunch(bunch,payload); return; }
    if (bunch.chSequence<=inReliable_[channel]) return;
    if (bunch.chSequence>inReliable_[channel]+1) {
        if(bunch.chIndex==trainingPawnChannel_&&std::getenv("LITE_CPP_TEST_THROWABLE_TRACE"))ogbg::log::info("throw-trace","client reliable gap expected="+std::to_string(inReliable_[channel]+1)+" got="+std::to_string(bunch.chSequence));
        auto& waiting=waitingReliable_[bunch.chIndex];
        if (bunch.chSequence-inReliable_[channel]>256 || waiting.size()>=256) {
            close("reliable receive window exceeded"); return;
        }
        waiting.emplace(bunch.chSequence,ReceivedBunch{bunch,std::move(payload)});
        return;
    }
    inReliable_[channel]=bunch.chSequence;
    dispatchReceivedBunch(bunch,payload);
    auto queue=waitingReliable_.find(bunch.chIndex);
    if (queue==waitingReliable_.end()) return;
    while(!closed_) {
        auto next=queue->second.find(inReliable_[channel]+1);
        if(next==queue->second.end()) break;
        auto ready=std::move(next->second);queue->second.erase(next);
        inReliable_[channel]=ready.bunch.chSequence;
        dispatchReceivedBunch(ready.bunch,ready.payload);
    }
    if(queue->second.empty())waitingReliable_.erase(queue);
}

void UeNetConnection::dispatchReceivedBunch(const Bunch& bunch,const std::vector<unsigned char>& payload){
    if(!nativePlayer_||bunch.chIndex<9000||(replayTargets_.empty()&&!std::getenv("LITE_CPP_TEST_FRAGMENT_RECEIVE"))){dispatchBunch(bunch,payload);return;}
    if(!bunch.partial){partialActorBunches_.erase(bunch.chIndex);dispatchBunch(bunch,payload);return;}
    // This candidate covers ordered reliable actor content. Export/must-map
    // headers require their own package-map processing; never join them as RPCs.
    if(!bunch.reliable||bunch.hasPackageMapExports||bunch.hasMustBeMappedGuids){partialActorBunches_.erase(bunch.chIndex);return;}
    auto found=partialActorBunches_.find(bunch.chIndex);
    if(found==partialActorBunches_.end()){
        if(!bunch.partialInitial)return;
        if(partialActorBunches_.size()>=8){close("too many partial actor channels");return;}
        found=partialActorBunches_.emplace(bunch.chIndex,PartialActorBunch{}).first;
    }
    auto& pending=found->second;
    if(bunch.partialInitial)pending.first=bunch;
    const auto result=pending.fragments.append(bunch.chSequence,bunch.partialInitial,bunch.partialFinal,payload,static_cast<std::size_t>(bunch.dataBits));
    if(result==ReliablePartialBunch::Result::Rejected){partialActorBunches_.erase(found);ogbg::log::warn("net","partial actor chain rejected");return;}
    if(result!=ReliablePartialBunch::Result::Ready)return;
    auto merged=pending.first;merged.partial=false;merged.partialInitial=false;merged.partialFinal=false;
    merged.close=bunch.close;merged.dormant=bunch.dormant;merged.chSequence=bunch.chSequence;
    merged.dataBits=static_cast<std::int32_t>(pending.fragments.bits());
    auto data=pending.fragments.data();partialActorBunches_.erase(found);
    ogbg::log::info("net","reassembled actor channel="+std::to_string(merged.chIndex)+" bits="+std::to_string(merged.dataBits));
    dispatchBunch(merged,data);
}

void UeNetConnection::dispatchBunch(const Bunch& bunch, const std::vector<unsigned char>& payload) {
    if(nativePlayer_&&std::getenv("LITE_CPP_TEST_GRENADE_WIRE_TRACE")&&bunch.chIndex!=0&&bunch.dataBits<256)ogbg::log::info("grenade-wire","channel="+std::to_string(bunch.chIndex)+" bits="+std::to_string(bunch.dataBits)+" exports="+std::to_string(bunch.hasPackageMapExports)+" mapped="+std::to_string(bunch.hasMustBeMappedGuids)+" partial="+std::to_string(bunch.partial)+" reliable="+std::to_string(bunch.reliable)+" data="+hex(payload.data(),payload.size()));
    if(bunch.close) {
        ogbg::log::info("net","channel "+std::to_string(bunch.chIndex)+" CLOSE from "+address_);
        if(bunch.chIndex==0){close("the peer closed the control channel");return;}
    }
    BitReader bunchReader(payload.data(),static_cast<std::size_t>(bunch.dataBits));
    if(bunch.chIndex!=0 || bunch.chType!=kChTypeControl) {
        BitReader handshakeReader(payload.data(),static_cast<std::size_t>(bunch.dataBits));
        maybeHandleNativeHandshake(bunch,handshakeReader);
        if (observerOnly_) return;
        // A release can share a bunch with the camera and position used for its trajectory.
        const bool updateThrowView = trainingFragSkillPressed_ && trainingFragProjectile_ &&
            bunch.chIndex == trainingPawnChannel_;
        if (updateThrowView) maybeAckMovement(bunch,bunchReader);
        BitReader stateReader(payload.data(),static_cast<std::size_t>(bunch.dataBits));
        maybeHandleNativeMovementState(bunch,stateReader);
        BitReader impactReader(payload.data(),static_cast<std::size_t>(bunch.dataBits));
        inspectBulletImpacts(bunch,impactReader);
        BitReader vtReader(payload.data(),static_cast<std::size_t>(bunch.dataBits));
        maybeHandleVehicleAndTargets(bunch,vtReader);
        if (battleRoyaleVehicleAccess_) {
            BitReader vehicleReader(payload.data(), static_cast<std::size_t>(bunch.dataBits));
            handleBattleRoyaleVehicle(bunch, vehicleReader);
        }
        BitReader weaponReader(payload.data(),static_cast<std::size_t>(bunch.dataBits));
        maybeHandleNativeWeapon(bunch,weaponReader);
        BitReader effectReader(payload.data(),static_cast<std::size_t>(bunch.dataBits));
        maybeHandleTrainingEffect(bunch,effectReader);
        if (!updateThrowView) maybeAckMovement(bunch,bunchReader);
        BitReader pickupReader(payload.data(),static_cast<std::size_t>(bunch.dataBits));
        maybeHandlePickup(bunch,pickupReader);
        if(std::getenv("LITE_CPP_NET_TRACE"))ogbg::log::info("net","ch"+std::to_string(bunch.chIndex)+" type "+std::to_string(bunch.chType)+
            " from "+address_+" ("+std::to_string(bunch.dataBits)+" bits): "+hex(payload.data(),payload.size()));
        return;
    }
    while(!bunchReader.atEnd()&&!closed_) {
        const unsigned type=bunchReader.readUInt8();if(bunchReader.isError())break;
        ++messagesReceived_;
        ogbg::log::info("net",std::string(messageName(type))+" from "+address_+
            " (ch seq "+std::to_string(bunch.chSequence)+")");
        if(listener_)listener_(*this,static_cast<MessageType>(type),bunchReader);
        if(bunchReader.isError()) {close("invalid control message payload");break;}
    }
}

void UeNetConnection::returnObserverToLobby() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (closed_ || !observerOnly_ || !nativeControllerReady_ || intentionalLeaveSequence_ ||
        !observerPresentation_.empty()) return;
    if (replyToIntentionalMatchLeave()) ogbg::log::info("observer", "Observer returning to lobby; match closed");
}

void UeNetConnection::returnToLobby() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!closed_ && nativePlayer_ && !replyToIntentionalMatchLeave())
        close("unable to return to the lobby");
}

bool UeNetConnection::replyToIntentionalMatchLeave() {
    if (intentionalLeaveSequence_) return true;
    Bunch reply;
    reply.chIndex = 2;
    reply.chType = kChTypeActor;
    reply.reliable = true;
    reply.observerImmediate = true;
    if (observerOnly_) observerPresentation_.clear();
    if (!queueBunch(reply, [](BitWriter& writer) {
        BitWriter rpc(32);
        rpc.writeIntWrapped(128, 268); // ClientLeaveMatchIntentionally
        rpc.writeIntPacked(0);
        game::weapon::content(writer, rpc, false);
    })) return false;
    intentionalLeaveSequence_ = outReliable_[2];
    intentionalLeaveDeadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    ogbg::log::info("match", "client requested intentional leave");
    return true;
}

bool UeNetConnection::queuePlayingCamera(bool restoreViewTarget, std::optional<bool> firstPerson) {
    if (firstPerson) {
        Bunch pawn;
        pawn.chIndex=trainingPawnChannel_;
        pawn.chType=kChTypeActor;
        pawn.reliable=true;
        if (!queueBunch(pawn,[firstPerson](BitWriter& writer){
            BitWriter props(48);
            props.writeBit(0);
            props.writeIntPacked(77);
            props.writeBit(*firstPerson);
            props.writeIntPacked(0);
            game::weapon::content(writer,props,true);
        })) return false;
    }
    Bunch controller;
    controller.chIndex=2;
    controller.chType=kChTypeActor;
    controller.reliable=true;
    return queueBunch(controller,[&](BitWriter& writer){
        const auto append=[&writer](unsigned field,const BitWriter& args){
            BitWriter rpc(256);
            rpc.writeIntWrapped(field,268);
            rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));
            rpc.serializeBits(args.data(),args.numBits());
            game::weapon::content(writer,rpc,false);
        };
        // Default delegates the camera to the living pawn in both perspectives.
        // The camera manager's ThirdPerson override is for the death view.
        BitWriter style(128);
        style.writeBit(1);
        game::inventory::name(style,"Default");
        append(44,style);
        if (restoreViewTarget) {
            BitWriter target(64);
            target.writeBit(1);
            target.writeIntPacked(playerObjects_.pawn);
            target.writeBit(0);
            append(49,target);
        }
    });
}

void UeNetConnection::maybeHandleNativeHandshake(const Bunch& bunch,BitReader& reader){
    if(!nativePlayer_||bunch.chIndex!=2)return;
    while(!reader.isError()&&reader.bitsLeft()>=10){
        bool props=reader.readBit()!=0,actor=reader.readBit()!=0;
        if(!actor){auto guid=reader.readIntPacked();if(guid==1)return;}
        auto bits=reader.readIntPacked();if(reader.isError()||bits>reader.bitsLeft())return;auto end=reader.posBits()+bits;
        if(!props&&actor)while(reader.posBits()+16<=end&&!reader.isError()){
            auto field=reader.readIntWrapped(268);auto params=reader.readIntPacked();if(reader.isError()||reader.posBits()>end||params>end-reader.posBits())return;auto paramEnd=reader.posBits()+params;
            if(field==73){nativeControllerReady_=true;ogbg::log::info("startup","client controller ready acknowledged");}
            if (field == 76 && params >= 2) { // PlayerController.ServerUpdateCamera: actual owner camera.
                float location[3]{};
                const bool locationPresent=reader.readBit()!=0;
                const bool validLocation=!locationPresent || game::movement::packedVector(reader,20,1.f,location);
                const auto view=validLocation && reader.readBit() ? reader.readUInt32() : 0u;
                const bool valid=validLocation && !reader.isError() && reader.posBits()==paramEnd &&
                    std::all_of(std::begin(location),std::end(location),[](float value){return std::isfinite(value)&&std::abs(value)<=2100000.f;});
                if (valid && locationPresent && !observerOnly_ && trainingHealth_ > 0.f) {
                    playerCameraLocation_ = std::array<float,3>{location[0], location[1], location[2]};
                    playerCameraTime_ = std::chrono::steady_clock::now();
                }
                if (valid && observerOnly_ && observerCameraMode_==ObserverCameraMode::Free) {
                    if (locationPresent) observerLocation_=std::array<float,3>{location[0],location[1],location[2]};
                    Bunch update;update.chIndex=2;update.chType=kChTypeActor;update.observerImmediate=true;
                    if (!queueBunch(update,[&](BitWriter& writer) {
                        BitWriter props(224);props.writeBit(0);
                        if (locationPresent) {props.writeIntPacked(18);for(auto value:location)props.writeFloat(value);}
                        game::ffa::writeRemoteControlRotation(props,view,19);
                        if (locationPresent) {props.writeIntPacked(24);for(auto value:location)props.writeFloat(value);}
                        props.writeIntPacked(0);game::weapon::content(writer,props,true);
                    })) {close("observer live camera update failed");return;}
                } else if (valid && !observerOnly_ && battleRoyaleVehicleSeat_>=0 && trainingHealth_>0.f) {
                    // Native CamPitchAndYaw has pitch in low 16 bits, yaw in high 16 bits,
                    // verified in the shipped PlayerController.ServerUpdateCamera implementation.
                    trainingClientView_=view;trainingHasClientView_=true;remoteMotion_.view=view;watchViewReceived_=std::chrono::steady_clock::now();
                }
                if(reader.isError()||reader.posBits()>paramEnd)return;
                reader.skipBits(paramEnd-reader.posBits());
                continue;
            }
            if (observerOnly_) {
                if (field == 206 && params == 0 && bunch.reliable) {
                    replyToIntentionalMatchLeave();
                    return;
                }
                if (field == 221 && (params == 1 || params == 49)) { // ServerSetAccumViewRotation
                    std::array<std::uint16_t,3> rotation{32768,32768,32768};
                    if (reader.readBit()) for (auto& axis : rotation) axis=static_cast<std::uint16_t>(reader.readIntWrapped(65536));
                    if (!reader.isError() && reader.posBits()==paramEnd) {
                        Bunch update;update.chIndex=2;update.chType=kChTypeActor;update.observerImmediate=true;
                        if (!queueBunch(update,[&](BitWriter& writer) {
                            BitWriter props(80);props.writeBit(0);
                            props.writeIntPacked(59); // SpectatorAccumViewRotation, native FVector_NetQuantizeNormal.
                            for (auto axis : rotation) props.writeIntWrapped(axis,65536);
                            props.writeIntPacked(0);game::weapon::content(writer,props,true);
                        })) { close("observer camera rotation update failed");return; }
                    }
                } else if (params == 0 && (field == 79 || field == 80)) {
                    noteObserverStep(field == 80 ? -1 : 1);
                } else if (field == 207 && params == 1) { // ServerNextSetViewTarget
                    noteObserverStep(reader.readBit() ? -1 : 1);
                } else if (field == 200 && params == 0 && bunch.reliable) { // ServerExitFreeCamera
                    observerCameraMode_ = ObserverCameraMode::Player;
                    observerStep_ = 0;
                } else if (field == 226 || field == 81) { // ServerSetFreeCamera / ServerViewSelf
                    observerCameraMode_ = ObserverCameraMode::Free;
                    requestedObserverActor_ = 0;
                    observerStep_ = 0;
                } else if (field == 169 && params == 1) { // Change the private view, never the other player's camera.
                    observerCameraMode_ = reader.readBit() ? ObserverCameraMode::Player : ObserverCameraMode::Follow;
                } else if (field == 228 && params > 1 && bunch.reliable) { // ServerSetViewTarget(actor, EObserverCameraMode)
                    const auto guid = reader.readBit() ? reader.readIntPacked() : 0;
                    if (reader.isError() || reader.posBits() >= paramEnd) return;
                    unsigned mode = 0;
                    if (reader.readBit()) {
                        const auto width = paramEnd - reader.posBits();
                        if (width == 2 || width == 3 || width == 8) reader.serializeBits(&mode, width);
                        else mode = 255;
                    }
                    if (reader.posBits() == paramEnd && mode >= 1 && mode <= 3) {
                        // The original client also clears a selected player by sending
                        // PlayerCamera with an empty actor when it detaches the camera.
                        requestedObserverActor_ = mode >= 2 ? guid : 0;
                        if (requestedObserverActor_) {
                            requestedObserverMode_ = observerCameraMode_ == ObserverCameraMode::Free
                                ? ObserverCameraMode::Player : static_cast<ObserverCameraMode>(mode);
                        } else {
                            observerCameraMode_ = ObserverCameraMode::Free;
                        }
                        if (std::getenv("LITE_CPP_OBSERVER_INPUT_TRACE"))
                            ogbg::log::info("observer", "Native camera mode=" + std::to_string(mode) +
                                " actor=" + std::to_string(guid));
                        observerStep_ = 0;
                    }
                } else if (field == 71 && params >= 98 && reader.readBit()) { // ServerSetSpectatorLocation
                    std::array<float, 3> position{reader.readFloat(),reader.readFloat(),reader.readFloat()};
                    std::array<std::uint16_t,3> view{};
                    if (reader.readBit()) {
                        for (auto& angle : view) if (reader.readBit()) angle=static_cast<std::uint16_t>(reader.readIntWrapped(65536));
                    }
                    if (!reader.isError() && reader.posBits() == paramEnd && std::all_of(position.begin(), position.end(), [](float v) {
                        return std::isfinite(v) && std::abs(v) <= 2100000.f;
                    })) {
                        observerLocation_ = position;
                        if (observerCameraMode_ == ObserverCameraMode::Free) {
                            Bunch update;update.chIndex=2;update.chType=kChTypeActor;update.observerImmediate=true;
                            if (!queueBunch(update,[&](BitWriter& writer) {
                                BitWriter props(224);props.writeBit(0);
                                props.writeIntPacked(18);for (auto value : position) props.writeFloat(value);
                                game::ffa::writeRemoteControlRotation(props,std::uint32_t(view[0])|(std::uint32_t(view[1])<<16),19);
                                props.writeIntPacked(24);for (auto value : position) props.writeFloat(value);
                                props.writeIntPacked(0);game::weapon::content(writer,props,true);
                            })) {close("observer camera position update failed");return;}
                        }
                    }
                }
                if (reader.isError()) return;
                reader.skipBits(paramEnd - reader.posBits());
                continue;
            }
            if(field==62&&params>0&&reader.readBit()&&reader.readIntPacked()==playerObjects_.pawn){nativePossessionReady_=true;ogbg::log::info("startup","client possession acknowledged");}
            if(field==169 && params==1 && nativePossessionReady_ && trainingHealth_>0.f &&
               !ffaDeathViewActive_ && !battleRoyaleAirborne_ && !battleRoyaleVehicleChannel_){
                const bool firstPerson=reader.readBit()!=0;
                if (!queuePlayingCamera(false,firstPerson)) ogbg::log::warn("camera","could not update player perspective");
            }
            if (field == 206 && params == 0 && bunch.reliable) {
                if (!replyToIntentionalMatchLeave())
                    ogbg::log::warn("match","could not queue intentional leave reply");
                return;
            }
            if(params==0 && std::getenv("LITE_CPP_MATCH_ERANGEL_BR")) {
                if(field==205) battleRoyaleActions_|=static_cast<unsigned>(BattleRoyaleAction::Jump);
                if(field==211) battleRoyaleActions_|=static_cast<unsigned>(BattleRoyaleAction::OpenParachute);
                if(field==205||field==211) ogbg::log::info("battle-royale","controller airborne request field="+std::to_string(field));
            }
            if(reader.isError()||reader.posBits()>paramEnd)return;reader.skipBits(paramEnd-reader.posBits());
        }
        if(reader.posBits()>end)return;reader.skipBits(end-reader.posBits());
    }
}

void UeNetConnection::maybeHandleNativeMovementState(const Bunch& bunch,BitReader& reader) {
    if(nativePlayer_&&bunch.chIndex==trainingPawnChannel_&&bunch.partial&&std::getenv("LITE_CPP_TEST_THROWABLE_TRACE"))ogbg::log::info("throw-trace","client pawn partial bunch skipped");
    if(!nativePlayer_ || bunch.chIndex!=trainingPawnChannel_ || bunch.hasPackageMapExports || bunch.partial)return;
    bool justSwitchedGrenade=false;
    unsigned grenadeModeEvents=0,grenadeModeRequests=0;
    while(!reader.isError()&&reader.bitsLeft()>=10){
        const bool props=reader.readBit()!=0,actor=reader.readBit()!=0;
        ClientObjectReference component;
        if(!actor&&!readClientObjectReference(reader,component))return;
        const auto bits=reader.readIntPacked();
        if(reader.isError()||bits>reader.bitsLeft())return;
        const auto end=reader.posBits()+bits;
        if (!props && !actor && std::getenv("LITE_CPP_MATCH_ERANGEL_BR") &&
            (component.path == "BattleRoyaleSkydive" ||
             component.guid == objectIds_.named(playerObjects_.pawn, "BattleRoyaleSkydive", true))) {
            BitReader skydive = reader;
            skydive.setNumBits(end);
            const auto field = skydive.readIntWrapped(27);
            const auto arguments = skydive.readIntPacked();
            if (!skydive.isError() && arguments == skydive.bitsLeft()) {
                if (bunch.reliable && game::erangel::isLandingMontageEnd(field, arguments)) {
                    battleRoyaleLandingMontageFinished_ = true;
                    if (std::getenv("LITE_CPP_ERANGEL_SKYDIVE_TRACE"))
                        ogbg::log::info("battle-royale", "owning landing montage ended");
                }
                if (field == 15 && arguments == 0) {
                    battleRoyaleActions_ |= static_cast<unsigned>(BattleRoyaleAction::OpenParachute);
                    ogbg::log::info("battle-royale", "skydive component requested parachute opening");
                }
                const auto componentId = objectIds_.named(playerObjects_.pawn, "BattleRoyaleSkydive", true);
                if(field==14 && battleRoyaleDescentRecovery_) {
                    auto copy=skydive;game::erangel::CanopyStep step;
                    if(game::erangel::readCanopyStep(copy,step))
                        battleRoyaleDescentRecovery_->acknowledge(std::chrono::steady_clock::now());
                }
                if (battleRoyaleCanopyOpen_ && componentId &&
                    !handleBattleRoyaleCanopyInput(bunch, componentId, field, skydive)) {
                    close("Battle Royale canopy correction failed");
                    return;
                }
            }
        }
        if(!props&&!actor&&(std::getenv("LITE_CPP_TEST_THROWABLE_TRACE")||std::getenv("LITE_CPP_TEST_GRENADE_SKILL_START")||std::getenv("LITE_CPP_TEST_GRENADE_SKILL_RELEASE"))){
            const auto skill=objectIds_.named(playerObjects_.pawn,"UAESkillManager",true);
            if(component.guid==skill||component.path=="UAESkillManager"){
                if(std::getenv("LITE_CPP_TEST_THROWABLE_TRACE")){
                    BitReader copy=reader;std::vector<std::uint8_t> payload((bits+7)/8,0);
                    for(std::size_t bit=0;bit<bits;++bit)if(copy.readBit())payload[bit/8]|=static_cast<std::uint8_t>(1u<<(bit%8));
                    ogbg::log::info("throw-trace","skill component packet="+std::to_string(inPacketId_)+" sequence="+std::to_string(bunch.chSequence)+" guid="+std::to_string(component.guid)+" bits="+std::to_string(bits)+" data="+hex(payload.data(),payload.size()));
                    BitReader eventReader=reader;eventReader.setNumBits(end);unsigned currentEvent=0;
                    if(game::training::readCurrentSkillEvent(eventReader,currentEvent))ogbg::log::info("throw-trace","current skill event="+std::to_string(currentEvent)+" packet="+std::to_string(inPacketId_)+" sequence="+std::to_string(bunch.chSequence));
                }
                BitReader currentEventReader=reader;currentEventReader.setNumBits(end);unsigned currentEvent=0;
                if(game::training::readCurrentSkillEvent(currentEventReader,currentEvent)&&currentEvent==1&&trainingFragSkillPressed_)++grenadeModeEvents;
                BitReader decoded=reader;decoded.setNumBits(end);game::training::SkillTriggerEvent event;
                if(game::training::readSkillTriggerEvent(decoded,event)){
                    ogbg::log::info("throw-trace","skill event decoded id="+std::to_string(event.skillId)+" type="+std::to_string(event.eventType));
                    if(event.skillId>=4&&event.skillId<=8&&event.eventType==0&&std::getenv("LITE_CPP_TEST_FFA_UNARMED")){
                        const bool airborne=remoteMotion_.mode==3;
                        const auto weapon=heldWeaponActor();
                        const auto* attack=game::ffa::meleeAttack(event.skillId,weapon?trainingWeaponItemId_:0,airborne);
                        const bool canStrike=attack&&ffaEnvironmentDamageAllowed_&&trainingHealth_>0.f&&trainingHasClientView_&&
                            periverkaPositionResolved_&&(remoteMotion_.mode==1||airborne)&&!trainingActiveGrenade_&&!trainingFirstAidPending_&&
                            (!weapon||std::getenv("LITE_CPP_TEST_FFA_HELD_MELEE"));
                        const auto now=std::chrono::steady_clock::now();
                        if(canStrike&&now>=ffaMeleeReadyAt_){
                            ffaMeleeAt_=now+std::chrono::milliseconds(attack->impactMs);
                            ffaMeleeReadyAt_=now+std::chrono::milliseconds(attack->durationMs);
                            ffaMeleePresentationPending_=true;
                            ffaMeleeAttack_=attack;
                            ffaMeleeWeapon_=weapon;
                        }
                    }
                    // Isolated frag diagnostic: the reference host reports
                    // one-based phase 2 when high-throw preparation starts.
                    if(trainingThrowReleaseDue_==std::chrono::steady_clock::time_point{}&&
                       std::getenv("LITE_CPP_TEST_GRENADE_SKILL_START")&&(trainingActiveGrenade_==602004||(std::getenv("LITE_CPP_TEST_THROWABLE_TYPES")&&trainingActiveGrenade_>=602001&&trainingActiveGrenade_<=602003))&&!trainingFragSkillPressed_&&event.skillId>=0&&event.eventType==0){
                        trainingIgnoreExpiredGrenadeDetach_=false;
                        if (std::getenv("LITE_CPP_TEST_GRENADE_PROJECTILE")) {
                            if (!trainingHasClientMove_ || !validItemPosition(trainingClientLocation_)) {
                                ogbg::log::warn("throw-trace","grenade preparation skipped: missing or invalid player position");
                                return;
                            }
                            if (!testSpawnTrainingFragProjectile()) {
                                close("experimental grenade projectile creation failed");
                                return;
                            }
                        }
                        trainingThrowSkillId_=event.skillId;
                        if(!sendTrainingGrenadeHoldingState(true)||!sendTrainingSkillState(trainingThrowSkillId_,trainingGrenadeThrowMode_?5:2)||!flush()){close("experimental grenade skill synchronization failed");return;}
                        trainingFragSkillPressed_=true;
                        ogbg::log::info("throw-trace","experimental grenade skill start sent");
                    }
                    // The reference reports one-based phase 4 on high-throw
                    // release. The transition remains an isolated test.
                    if(std::getenv("LITE_CPP_TEST_GRENADE_SKILL_RELEASE")&&trainingFragSkillPressed_&&event.skillId==trainingThrowSkillId_&&event.eventType==1){
                        if(!sendTrainingGrenadeHoldingState(false)||!sendTrainingSkillState(trainingThrowSkillId_,trainingGrenadeThrowMode_?7:4)||!flush()){close("experimental grenade release synchronization failed");return;}
                        const bool flyProjectile = trainingFragProjectile_ && trainingHasClientView_ &&
                            std::getenv("LITE_CPP_TEST_GRENADE_FLY");
                        const bool molotov = trainingFragProjectileItem_ == 602003;
                        const bool erangelThrowable = static_cast<bool>(battleRoyaleThrowableSweep_);
                        const char* terrainFile = std::getenv("LITE_CPP_TEST_GRENADE_SIM_TERRAIN");
                        const bool simulate = flyProjectile &&
                            (terrainFile || erangelThrowable || std::getenv("LITE_CPP_BODIE_SIMPLE_COLLISION"));
                        const bool haveCollision = simulate && (erangelThrowable || loadTrainingCollisionFixtures(terrainFile));
                        bool releaseContact = false;
                        float launchPosition[3] = {trainingClientLocation_[0], trainingClientLocation_[1], trainingClientLocation_[2]};
                        if (flyProjectile) {
                            if (std::getenv("LITE_CPP_TEST_GRENADE_ASSET_ORIGIN")) {
                                constexpr float radiansPerPackedUnit = 6.283185307179586f / 65536.f;
                                const auto pose = remoteMotion_.pose();
                                const auto origin = game::training::throwOrigin(trainingClientLocation_,
                                    static_cast<float>(trainingClientView_ >> 16) * radiansPerPackedUnit,
                                    pose < 6 ? pose % 3 : 0, trainingGrenadeThrowMode_ != 0);
                                std::copy(origin.begin(), origin.end(), launchPosition);
                            }
                            if (molotov && haveCollision) {
                                using namespace game::training::collision;
                                // Check the offset to the launch socket before replicating it.
                                // The character's own capsule is not part of the static scene.
                                const Vec3 hand{trainingClientLocation_[0], trainingClientLocation_[1], launchPosition[2]};
                                const Vec3 origin{launchPosition[0], launchPosition[1], launchPosition[2]};
                                const auto hit = erangelThrowable ? battleRoyaleThrowableSweep_(hand, origin, 4.f)
                                                                  : testTrainingSceneSweep(hand, origin, 4.f, false);
                                ProjectileMotionState launch{hand,{},false};
                                if (stopProjectileAtImpact(launch, origin, hit)) {
                                    launchPosition[0] = launch.position.x;
                                    launchPosition[1] = launch.position.y;
                                    launchPosition[2] = launch.position.z;
                                    releaseContact = true;
                                }
                            }
                            // The attached projectile was prepared at the earlier pawn position.
                            // Replicate the release position before starting the native flight.
                            BitWriter movement(256);
                            if (game::training::repMovementAtRest(movement, launchPosition, 0, 0, 0, itemWorldLimit())) {
                                Bunch update;
                                update.chIndex = trainingFragProjectileChannel_;
                                update.chType = kChTypeActor;
                                update.reliable = true;
                                if (!queueBunch(update, [&](BitWriter& w) {
                                    BitWriter attachment(192);
                                    game::weapon::attachment(attachment, 0, 0, "None");
                                    game::weapon::content(w, attachment, true);
                                    BitWriter props(512);
                                    props.writeBit(0);
                                    props.writeIntPacked(9);
                                    props.writeBit(1);
                                    props.writeIntPacked(14);
                                    props.serializeBits(movement.data(), movement.numBits());
                                    props.writeIntPacked(0);
                                    game::weapon::content(w, props, true);
                                })) { close("grenade launch position failed"); return; }
                            } else {
                                std::copy(std::begin(trainingClientLocation_), std::end(trainingClientLocation_), launchPosition);
                                releaseContact = false;
                            }
                        } else if(std::getenv("LITE_CPP_TEST_GRENADE_DETACH")&&trainingFragProjectile_){
                            if(std::getenv("LITE_CPP_TEST_GRENADE_REPMOVE")){
                                // These quantization settings were observed on the frag CDO in
                                // the unmodified local client. Other actors require their own data.
                                BitWriter movement(256);if(!game::training::repMovementAtRest(movement,trainingClientLocation_,0,0,0,itemWorldLimit())){close("invalid experimental grenade movement");return;}
                                Bunch update;update.chIndex=trainingFragProjectileChannel_;update.chType=kChTypeActor;update.reliable=true;
                                if(!queueBunch(update,[&](BitWriter&w){BitWriter body(512);body.writeBit(0);body.writeIntPacked(9);body.writeBit(1);body.writeIntPacked(14);body.serializeBits(movement.data(),movement.numBits());body.writeIntPacked(0);game::weapon::content(w,body,true);})) {close("experimental grenade position failed");return;}
                                ogbg::log::info("throw-trace","experimental grenade movement state queued");
                            }
                            Bunch detach;detach.chIndex=trainingFragProjectileChannel_;detach.chType=kChTypeActor;detach.reliable=true;
                            if(!queueBunch(detach,[&](BitWriter&w){BitWriter body(512);if(std::getenv("LITE_CPP_TEST_GRENADE_DETACH_OFFSET")){body.writeBit(0);body.writeIntPacked(1);body.writeIntPacked(0);body.writeIntPacked(2);body.writeIntPacked(0);body.writeIntPacked(3);body.writeBit(0);body.writeString("None");body.writeUInt32(2);body.writeIntPacked(4);game::training::attachmentVector100(body,trainingClientLocation_[0],trainingClientLocation_[1],trainingClientLocation_[2]);body.writeIntPacked(5);body.writeIntWrapped(6,30);for(int i=0;i<3;++i)body.writeIntWrapped(228,256);body.writeIntPacked(0);}else game::weapon::attachment(body,0,0,"None");game::weapon::content(w,body,true);})||!flush()){close("experimental grenade projectile detach failed");return;}
                            ogbg::log::info("throw-trace","experimental grenade projectile detach sent");
                        }
                        if(std::getenv("LITE_CPP_TEST_GRENADE_EVENT")&&trainingFragProjectile_){
                            // Blueprint multicast and enum schema from the installed Lite SDK.
                            Bunch rpc;rpc.chIndex=trainingFragProjectileChannel_;rpc.chType=kChTypeActor;rpc.reliable=true;
                            if(!queueBunch(rpc,[](BitWriter&w){BitWriter args(8);args.writeBit(1);args.writeIntWrapped(2,12);BitWriter body(32);body.writeIntWrapped(12,16);body.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));body.serializeBits(args.data(),args.numBits());game::weapon::content(w,body,false);})||!flush()){close("experimental grenade event failed");return;}
                            ogbg::log::info("throw-trace","experimental frag multicast event sent");
                            ogbg::log::info("throw-trace","client move view present="+std::to_string(trainingHasClientView_)+" packed="+std::to_string(trainingClientView_));
                        }
                        if (flyProjectile) {
                            const auto testLaunchTime=std::chrono::steady_clock::now();
                            const float radians=std::acos(-1.f)*2.f/65536.f;
                            const float degreesToRadians=std::acos(-1.f)/180.f;
                            const float pitch=static_cast<float>(trainingClientView_&0xffffu)*radians+(trainingGrenadeThrowMode_?game::training::kGrenadeLowViewPitch:game::training::kGrenadeHighViewPitch)*degreesToRadians;
                            const float yaw=static_cast<float>(trainingClientView_>>16)*radians+(trainingGrenadeThrowMode_?game::training::kGrenadeLowViewYaw:game::training::kGrenadeHighViewYaw)*degreesToRadians;
                            const float speed = releaseContact ? 0.f : trainingGrenadeThrowMode_
                                ? game::training::kGrenadeSpeedForLow : game::training::kGrenadeSpeedForHigh;
                            const float velocity[3]={speed*std::cos(pitch)*std::cos(yaw),speed*std::cos(pitch)*std::sin(yaw),speed*std::sin(pitch)};
                            Bunch fly;fly.chIndex=trainingFragProjectileChannel_;fly.chType=kChTypeActor;fly.reliable=true;
                            if(!queueBunch(fly,[&](BitWriter&w){BitWriter args(128);args.writeBit(1);for(float v:velocity)args.writeFloat(v);args.writeBit(trainingGrenadeThrowMode_?0:1);BitWriter body(160);body.writeIntWrapped(14,16);body.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));body.serializeBits(args.data(),args.numBits());game::weapon::content(w,body,false);})||!flush()){close("experimental grenade flight event failed");return;}
                            if(shareProjectileEvents(trainingFragProjectileItem_)){
                                FfaProjectileEvent event;event.sourceActor=trainingFragProjectile_;event.item=trainingFragProjectileItem_;event.upper=!trainingGrenadeThrowMode_;
                                for(int i=0;i<3;++i){event.position[i]=launchPosition[i];event.velocity[i]=velocity[i];}
                                ffaProjectileEvents_.push_back(event);
                            }
                            ogbg::log::info("throw-trace","experimental grenade flight sent velocity="+std::to_string(velocity[0])+","+std::to_string(velocity[1])+","+std::to_string(velocity[2])+
                                " origin="+std::to_string(launchPosition[0])+","+std::to_string(launchPosition[1])+","+std::to_string(launchPosition[2]));
                            if(simulate){
                                trainingFragTestMotionValid_=false;
                                if(!haveCollision)ogbg::log::warn("throw-trace","experimental grenade sim collision fixtures unavailable");
                                else{
                                    trainingFragTestMotion_={{launchPosition[0],launchPosition[1],launchPosition[2]},{velocity[0],velocity[1],velocity[2]},releaseContact};
                                    trainingFragTestMotionValid_=true;
                                    trainingFragTestMotionActive_=!releaseContact;
                                    trainingFragTestStart_=trainingFragTestTick_=trainingFragTestNextLog_=testLaunchTime;
                                    if (releaseContact && trainingFragFusePending_) {
                                        trainingFragFuseEnd_=testLaunchTime;
                                        ogbg::log::info("throw-trace","Molotov hit between hand and release position");
                                    } else {
                                        ogbg::log::info("throw-trace",erangelThrowable?"Erangel throwable scene simulation started":
                                            trainingFragTestPartialWorld_?"experimental grenade sim started; terrain and partial static collision, not authoritative":"experimental grenade sim started; terrain only, not authoritative");
                                    }
                                }
                            }
                        }
                        if(trainingFragProjectileItem_==602002&&std::getenv("LITE_CPP_TEST_GRENADE_EXPLODE")){trainingFragFusePending_=true;trainingFragFuseEnd_=std::chrono::steady_clock::now()+std::chrono::seconds(3);}
                        trainingFragSkillPressed_ = false;
                        // A committed throw uses one item whether the client's
                        // detach montage notify arrives or the weapon is switched
                        // before the animation completes.
                        if (!consumeTrainingGrenade(trainingActiveGrenade_, true) || !flush()) {
                            close("released grenade inventory update failed");
                            return;
                        }
                        trainingThrowReleaseDue_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
                        ogbg::log::info("throw-trace","experimental grenade skill release sent");
                    }
                }
                BitReader seedReader=reader;seedReader.setNumBits(end);game::training::SkillRandomSeed seed;
                if(game::training::readSkillRandomSeed(seedReader,seed)){
                    if(std::getenv("LITE_CPP_TEST_GRENADE_SKILL_START")){trainingSkillSeed_=seed.value;trainingSkillSeedKnown_=true;}
                    ogbg::log::info("throw-trace","skill random seed decoded value="+std::to_string(seed.value));
                }
            }
        }
        if(!props&&actor){while(!reader.isError()&&reader.posBits()+10<=end){
            const auto field=reader.readIntWrapped(172);const auto params=reader.readIntPacked();
            if(reader.isError()||reader.posBits()>end||params>end-reader.posBits())return;
            const auto paramEnd=reader.posBits()+params;BitReader p=reader;p.setNumBits(paramEnd);
            if ((field == 67 || field == 171) && battleRoyaleDoorRequest_) handleBattleRoyaleDoor(p);
            if (field == 163 && params == 0 && std::getenv("LITE_CPP_MATCH_ERANGEL_BR"))
                battleRoyaleActions_ |= static_cast<unsigned>(BattleRoyaleAction::OpenParachute);
            if(std::getenv("LITE_CPP_TEST_THROWABLE_TRACE")){
                BitReader captureReader=p;std::vector<std::uint8_t> capture((params+7)/8,0);
                for(std::size_t bit=0;bit<params;++bit)if(captureReader.readBit())capture[bit/8]|=static_cast<std::uint8_t>(1u<<(bit%8));
                ogbg::log::info("throw-trace","pawn packet="+std::to_string(inPacketId_)+" sequence="+std::to_string(bunch.chSequence)+" field="+std::to_string(field)+" bits="+std::to_string(params)+" data="+hex(capture.data(),capture.size()));
            }
            // STExtraBaseCharacter field 101 plus 32 inherited net fields.
            // The captured RPC has an optional-value bit followed by one enum bit.
            // High=0, Low=1; MAX=2 is the exclusive serializer bound.
            if(field==133){
                const auto mode=p.readBit()?p.readIntWrapped(2):0;
                if(!p.isError()&&p.atEnd()&&mode<=1){
                    ++grenadeModeRequests;
                    if(!setTrainingGrenadeThrowMode(static_cast<unsigned>(mode))){close("grenade mode synchronization failed");return;}
                }
            }
            if(field==122&&(params==3||params==6)){
                const auto slot=p.readBit()?p.readIntWrapped(8):0;
                const bool animation=p.readBit()!=0,force=p.readBit()!=0;
                if(std::getenv("LITE_CPP_TEST_THROWABLE_TRACE"))ogbg::log::info("throw-trace","switch decoded slot="+std::to_string(slot)+" animation="+std::to_string(animation)+" force="+std::to_string(force)+" end="+std::to_string(p.atEnd())+" error="+std::to_string(p.isError())+" owned="+std::to_string(trainingWeapons_.size()));
                // Item use can also send an empty-slot switch. The weapon is
                // already holstered. Throwable selection can also arrive from
                // a second RPC for a switch that started before this item use.
                const bool ignoreUseSwitch=trainingFirstAidPending_&&
                    ((slot==0&&trainingWeaponHolstered_)||slot==5);
                if(!p.isError()&&p.atEnd()&&!ignoreUseSwitch){
                    if(trainingFirstAidPending_){
                        trainingFirstAidPending_=false;trainingAutoBandage_=false;
                        trainingHealingRestoreWeaponSlot_=0;
                        if(trainingHealingItemId_>=601001&&trainingHealingItemId_<=601006)sendTrainingSkillState(-1,-1);
                        sendTrainingHealNotify(false);flush();
                        ogbg::log::info("inventory","healing canceled by weapon switch; item="+std::to_string(trainingHealingItemId_));
                    }
                    if(slot==5&&justSwitchedGrenade){justSwitchedGrenade=false;}
                    else if(!switchTrainingWeapon(slot,animation,force)){if(std::getenv("LITE_CPP_TEST_THROWABLE_TRACE"))ogbg::log::warn("throw-trace","switch request rejected");return;}
                }
            }
            if((field==73||field==117)&&trainingActiveGrenade_){
                if(!switchBackFromGrenade()){close("grenade weapon switch failed");return;}
            }
            if(field==120){
                if(std::getenv("LITE_CPP_TEST_THROWABLE_TRACE"))ogbg::log::info("throw-trace","grenade request source=pawn120");
                if(p.readBit()){std::string slotName;game::training::readPickupEquipSlot(p,slotName);(void)slotName;}
                std::vector<int> owned;
                for(const auto& s:trainingExtraStacks_)if(s.first>=602001&&s.first<=602004&&s.second.count>0)owned.push_back(s.first);
                if(!owned.empty()){
                    std::sort(owned.begin(),owned.end());
                    int id=owned.front();
                    if(trainingActiveGrenade_==0&&trainingSelectedGrenade_!=0&&std::find(owned.begin(),owned.end(),trainingSelectedGrenade_)!=owned.end()){
                        id=trainingSelectedGrenade_;
                    }else if(trainingActiveGrenade_!=0){
                        for(const int candidate:owned)if(candidate>trainingActiveGrenade_){id=candidate;break;}
                    }
                    switchTrainingGrenade(id,true);
                }
            }
            if(field==121){
                if(std::getenv("LITE_CPP_TEST_THROWABLE_TRACE"))ogbg::log::info("throw-trace","grenade request source=pawn121");
                if(p.readBit()){
                    (void)p.readInt32();(void)p.readBit();(void)p.readBit();
                    (void)p.readUInt32();(void)p.readUInt32();
                    (void)p.readInt32();const int id=p.readInt32();
                    if(!p.isError()&&id>=602001&&id<=602004&&switchTrainingGrenade(id,true))justSwitchedGrenade=true;
                }
            }
            if(field==150){
                if(std::getenv("LITE_CPP_TEST_THROWABLE_TRACE"))ogbg::log::info("throw-trace","grenade request source=pawn150");
                const auto type=p.readBit()?p.readInt32():0;(void)type;
                std::vector<int> owned;for(const auto& s:trainingExtraStacks_)if(s.first>=602001&&s.first<=602004&&s.second.count>0)owned.push_back(s.first);
                if(!owned.empty()){std::sort(owned.begin(),owned.end());int id=owned.front();for(const int candidate:owned)if(candidate>trainingActiveGrenade_){id=candidate;break;}switchTrainingGrenade(id,true);}
            }
            if(field==138){
                if(trainingIgnoreExpiredGrenadeDetach_){trainingIgnoreExpiredGrenadeDetach_=false;}
                else if(trainingThrowReleaseDue_!=std::chrono::steady_clock::time_point{}){
                    if(!switchBackFromGrenade()){close("grenade weapon switch failed");return;}
                }else if(trainingActiveGrenade_&&trainingFragSkillPressed_&&!std::getenv("LITE_CPP_TEST_GRENADE_SKILL_RELEASE")){
                    const int id=trainingActiveGrenade_;
                    if(trainingExtraStacks_.count(id)&&!consumeTrainingGrenade(id)){close("grenade inventory consumption failed");return;}
                    if(!switchBackFromGrenade()){close("grenade weapon switch failed");return;}
                }
            }
            // Client-reported vault/climb task; this does not validate geometry or simulate movement.
            if(field==125){
                game::movement::ClientVault task;
                if(game::movement::readClientVault(p,task)){
                    trainingHasVault_=true;trainingLastVaultAnimation_=task.animation;
                    trainingLastVaultClimb_=task.isClimb;trainingLastVaultLedge_=game::movement::isLedgeGrab(task.animation);
                    for(int i=0;i<3;++i){trainingLastVaultStart_[i]=task.start[i];trainingLastVaultEnd_[i]=task.end[i];}
                    ogbg::log::info("movement","client vault requested; animation="+std::to_string(task.animation)+
                        " climb="+std::to_string(task.isClimb)+" ledge="+std::to_string(trainingLastVaultLedge_));
                    if(std::getenv("LITE_CPP_TEST_REMOTE_VAULT")&&periverkaPositionResolved_&&
                       ffaEnvironmentDamageAllowed_&&trainingHealth_>0.f&&params<=1024){
                        float startDistance=0.f,travel=0.f;
                        for(int i=0;i<3;++i){
                            const float startDelta=task.start[i]-trainingClientLocation_[i];
                            const float travelDelta=task.end[i]-task.start[i];
                            startDistance+=startDelta*startDelta;travel+=travelDelta*travelDelta;
                        }
                        if(startDistance<250.f*250.f&&travel<500.f*500.f){
                            ffaVaultNotice_=FfaVaultNotice{std::move(task),
                                std::chrono::steady_clock::now()+std::chrono::milliseconds(500)};
                        }
                    }
                }
            }
            // Native EPawnState RPC parameter: optional value followed by six enum bits.
            // Only aim states are accepted here; health, death and movement remain authoritative.
            if ((field == 70 || field == 83) && bunch.reliable && trainingHealth_ > 0.f && !observerOnly_) {
                unsigned state = 0;
                if (p.readBit()) p.serializeBits(&state, 6);
                if (!p.isError() && p.atEnd()) {
                    if (state == 9) {trainingAimingDownSight_ = field == 70;watchAdsKnown_=true;watchAdsReceived_=std::chrono::steady_clock::now();}
                    if (state == 29) {trainingShoulderFiring_ = field == 70;watchShoulderKnown_=true;watchShoulderReceived_=std::chrono::steady_clock::now();}
                }
            }
            if (field == 141 && bunch.reliable && trainingHealth_ > 0.f && !observerOnly_) {
                const auto zoom = p.readBit() ? p.readUInt8() : 0;
                if (!p.isError() && p.atEnd()) {trainingWeaponZoom_ = zoom;watchZoomKnown_=true;watchZoomReceived_=std::chrono::steady_clock::now();}
            }
            // Server_PressedSprint(bool), as sent by the unmodified Lite client.
            if (field == 145 && bunch.reliable && trainingHealth_ > 0.f && !observerOnly_) {
                game::ffa::ClientPeekRequest request;
                if (game::ffa::readClientPeekRequest(p, request)) {
                    const auto peek = game::ffa::applyClientPeekRequest(remoteMotion_.peek, request);
                    if (peek != remoteMotion_.peek) {
                        remoteMotion_.peek = peek;
                        if (std::getenv("LITE_CPP_TEST_PEEK_TRACE"))
                            ogbg::log::info("movement", "client peek state=" + std::to_string(peek));
                    }
                }
            }
            if(field==126 && params==1){
                const bool pressed=p.readBit()!=0;
                if(!p.isError()&&p.atEnd()&&pressed!=trainingSprinting_){
                    trainingSprinting_=pressed;
                    ogbg::log::info("movement",pressed?"client sprint requested":"client sprint released");
                }
            }
            // ServerSetAimOffsets carries a FVector_NetQuantizeNormal parameter.
            if(field==140 && (params==1||params==49)){
                const bool hasValue=p.readBit()!=0;
                std::array<std::uint16_t,3> offsets{32768,32768,32768};
                if(hasValue){
                    for(auto& axis:offsets)axis=static_cast<std::uint16_t>(p.readIntWrapped(65536));
                }
                if(!p.isError()&&p.atEnd()){
                    if(!remoteMotion_.aimOffsets)
                        ogbg::log::info("movement","received native remote aim offsets");
                    remoteMotion_.aimOffsets=offsets;watchAimReceived_=std::chrono::steady_clock::now();
                }
            }
            // ServerSetMovementState(FVector Input): this is an input direction,
            // not a request to force the client into the standing pose.
            if(field==143 && (params==1||params==97)){
                float input[3]{};if(p.readBit()){for(auto &value:input)value=p.readFloat();}
                if(!p.isError()&&p.atEnd()&&std::isfinite(input[0])&&std::isfinite(input[1])&&std::isfinite(input[2]))
                    for(int i=0;i<3;++i)trainingMovementInput_[i]=input[i];
            }
            reader.skipBits(paramEnd-reader.posBits());
        }}
        if(reader.posBits()>end)return;reader.skipBits(end-reader.posBits());
    }
    // A mode-change event can accompany an explicit RPC in the same reliable
    // bunch. An event without that RPC still represents one user toggle.
    if(grenadeModeEvents>grenadeModeRequests&&((grenadeModeEvents-grenadeModeRequests)&1u)){
        if(!setTrainingGrenadeThrowMode(trainingGrenadeThrowMode_^1u))close("grenade mode event synchronization failed");
    }
}

void UeNetConnection::maybeAckMovement(const Bunch& bunch, BitReader& reader) {
    game::movement::visitClientMovementRpcs(reader,playerObjects_.movement,
        [&](std::int32_t field,BitReader parameters){handleMovementRpc(bunch,field,parameters);});
}

void UeNetConnection::handleMovementRpc(const Bunch& bunch,std::int32_t field,BitReader reader) {
    // Measured on the live wire, not guessed: the client's movement RPCs are content blocks for its
    // CharacterMovementComponent, netguid 16, laid out as bHasRepLayout=0 bIsActor=0, packed guid,
    // packed NumPayloadBits, wrapped field index, packed NumParamBits, then the parameters
    // (datachannel_418.cpp:2771 and :3035, _418_RepLayout.cpp:3267). The wrapped index reads back as
    // ServerMove=7 / ServerMoveDual=8 only for a modulus in [25,39] (payload-length self-consistency
    // over every live ch3 bunch). Index 2 encodes in five bits for [25,34] and six for [35,39];
    // 32 is the first candidate, flipped to 36 if the client rejects the five-bit form.
    const std::uint32_t kMovementComponentGuid = playerObjects_.movement;
    constexpr std::int32_t kMovementFieldModulus = 32;
    constexpr std::int32_t kServerMove = 7;
    constexpr std::int32_t kServerMoveOld = 10;
    constexpr std::int32_t kClientAckGoodMove = 2;

    const auto parameterBits=reader.bitsLeft();
    float acknowledgement=-1.f;
    if(field>=kServerMove&&field<kServerMoveOld){
        BitReader params=reader;params.setNumBits(reader.posBits()+parameterBits);
        game::movement::ClientMove sample;
        const bool decoded=game::movement::readClientMove(params,sample,field!=kServerMove);
        // A dual's first timestamp belongs to its historical move. Confirm
        // the fully decoded current sample so the owner can retire it too.
        // Never acknowledge an undecodable current move as successfully read.
        if(!decoded)return;
        acknowledgement=sample.timestamp;
        const float reported[]={sample.location[0],sample.location[1],sample.location[2]};
        const bool ffa=std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")!=nullptr;
        const bool resolveFfaBase=ffa&&std::getenv("LITE_CPP_TEST_FFA_RESOLVE_BASE");
        bool resolved=true;
        const bool vehicleBase=std::getenv("LITE_CPP_MATCH_ERANGEL_BR")&&sample.baseComponent=="VehicleMesh";
        if(vehicleBase)resolved=resolveBattleRoyaleMovementBase(sample);
        else if(resolveFfaBase){
            resolved=game::movement::completeAssignedMovementBase(sample,objectIds_)&&game::ffa::resolveSchoolMovementBase(sample);
            if(!resolved)resolved=game::ffa::resolveDeathBoxMovement(sample,testFfaDeathBoxes_);
            if(!resolved&&!periverkaUnknownBaseLogged_){ogbg::log::warn("movement-probe","unresolved Periverka movement base component="+sample.baseComponent+" owner="+sample.baseOwner);periverkaUnknownBaseLogged_=true;}
        }
        if(decoded&&
           (!trainingHasClientMove_||sample.timestamp>=trainingClientTime_||trainingClientTime_-sample.timestamp>10.f)){
            if(resolveFfaBase||vehicleBase){
                periverkaPositionResolved_=resolved;
                // Keep movement timestamps usable for correction, but never
                // treat unidentified base-relative coordinates as world-space.
                if(!resolved)for(int i=0;i<3;++i)sample.location[i]=trainingClientLocation_[i];
            }
            bool blockedByBodieGate = false;
            if (resolved && bodiePreparationGateSeat_) {
                const float safeX = game::bodie::preparationGateX(*bodiePreparationGateSeat_,
                    sample.location[0], trainingTestCapsuleRadius_);
                blockedByBodieGate = safeX != sample.location[0];
                sample.location[0] = safeX;
            }
            if(periverkaMoveTraceRemaining_>0){
                --periverkaMoveTraceRemaining_;
                BitReader raw=reader;std::vector<unsigned char> bytes((parameterBits+7)/8);raw.serializeBits(bytes.data(),parameterBits);
                ogbg::log::info("movement-probe","field="+std::to_string(field)+" bits="+std::to_string(parameterBits)+" timestamp="+std::to_string(sample.timestamp)+" position="+std::to_string(sample.location[0])+","+std::to_string(sample.location[1])+","+std::to_string(sample.location[2])+" reported="+std::to_string(reported[0])+","+std::to_string(reported[1])+","+std::to_string(reported[2])+" resolved="+std::to_string(resolved)+" level="+sample.baseLevel+" owner="+sample.baseOwner+" component="+sample.baseComponent+" data="+hex(bytes.data(),bytes.size()));
            }
            const float previousHalfHeight = trainingTestCapsuleHalfHeight_;
            if(!trainingTestCapsuleOverride_ && (sample.mode==game::erangel::kWalkingMovement ||
               (schoolRoofSupport_ && sample.mode==game::erangel::kNavWalkingMovement))){
                // The stock movement flags distinguish standing, crouching and prone.
                switch(sample.flags & 0x70){
                    case 0: case 0x20: trainingTestCapsuleHalfHeight_=88.f; break;
                    case 0x40: trainingTestCapsuleHalfHeight_=60.f; break;
                    case 0x10: trainingTestCapsuleHalfHeight_=40.f; break;
                    default: break;
                }
            }
            const auto onFoot = [](std::uint8_t mode) {
                return mode == game::erangel::kWalkingMovement || mode == game::erangel::kNavWalkingMovement ||
                    mode == game::erangel::kFallingMovement;
            };
            const char* selectedMap=std::getenv("LITE_CPP_TEST_MAP");
            const bool trainingMap=!std::getenv("LITE_CPP_TEST_ERANGEL") && (!selectedMap || !*selectedMap);
            bool correctedSurface = false;
            if (schoolRoofCrossing_ && trainingHasClientMove_ && !observerOnly_ && !battleRoyaleAirborne_ &&
                !battleRoyalePreparation_ && !battleRoyaleVehicleChannel_ && !battleRoyaleCorrection_ &&
                onFoot(sample.mode)) {
                const game::training::collision::Vec3 previous{trainingClientLocation_[0],
                    trainingClientLocation_[1], trainingClientLocation_[2] - previousHalfHeight};
                const game::training::collision::Vec3 current{sample.location[0], sample.location[1],
                    sample.location[2] - trainingTestCapsuleHalfHeight_};
                const auto now = std::chrono::steady_clock::now();
                auto roof = schoolRoofLanding_.correct(current, now, schoolRoofSupport_);
                if (!roof && onFoot(trainingClientMoveMode_) && sample.timestamp >= trainingClientTime_ &&
                    sample.timestamp - trainingClientTime_ <= .5f)
                    roof = schoolRoofCrossing_(previous, current);
                if (roof) {
                    // Match the stock capsule's resting clearance. Use this position for
                    // fall damage, replication and the acknowledgement of this move.
                    sample.location[2] = *roof + trainingTestCapsuleHalfHeight_ + 2.f;
                    sample.mode = game::erangel::kWalkingMovement;
                    trainingFallVelocityValid_ = false;
                    correctedSurface = true;
                    if (now >= nextSchoolRoofLog_) {
                        nextSchoolRoofLog_ = now + std::chrono::seconds(2);
                        ogbg::log::info("battle-royale", "School roof crossing corrected; x=" +
                            std::to_string(current.x) + " y=" + std::to_string(current.y) +
                            " previousFootZ=" + std::to_string(previous.z) + " reportedFootZ=" +
                            std::to_string(current.z) + " roofZ=" + std::to_string(*roof));
                    }
                }
            } else if (battleRoyaleVehicleChannel_ || sample.mode == game::erangel::kSwimmingMovement) {
                schoolRoofLanding_.reset();
            }
            if (!correctedSurface && resolved && !observerOnly_ && trainingHealth_ > 0.f && !ffaDeathViewActive_ &&
                !battleRoyaleAirborne_ && !battleRoyalePreparation_ && !battleRoyaleVehicleChannel_ &&
                !battleRoyaleCorrection_ && !periverkaFightSpawnPending_ &&
                (onFoot(sample.mode) || sample.mode == game::erangel::kSwimmingMovement)) {
                const game::training::collision::Vec3 position{sample.location[0],sample.location[1],sample.location[2]};
                if (const auto recovery = recoverTerrainPosition(position, trainingMap)) {
                    sample.location[2] = recovery->position.z;
                    sample.mode = recovery->mode;
                    trainingFallVelocityValid_ = false;
                    ffaFallDamage_.reset();
                    correctedSurface = true;
                    const auto now = std::chrono::steady_clock::now();
                    if (now >= nextTerrainRecoveryLog_) {
                        nextTerrainRecoveryLog_ = now + std::chrono::seconds(2);
                        ogbg::log::info("movement", "Below-terrain position corrected; x=" + std::to_string(position.x) +
                            " y=" + std::to_string(position.y) + " reportedZ=" + std::to_string(position.z) +
                            " correctedZ=" + std::to_string(sample.location[2]));
                    }
                }
            }
            if(!correctedSurface && ffa){
                if(!trainingHasClientMove_||!resolved||periverkaFightSpawnPending_)ffaFallDamage_.reset();
                if(resolved&&!periverkaFightSpawnPending_){
                    const float damage=ffaFallDamage_.update(sample);
                    if(damage>0.f&&!applyTrainingDamage(damage,true,nullptr,15))ogbg::log::warn("health","fall damage update failed");
                }
            }else if(!correctedSurface && trainingHasClientMove_ && !battleRoyaleAirborne_ && !battleRoyalePreparation_ && !battleRoyaleVehicleChannel_){
                // Estimate Training's impact speed from consecutive client movement samples.
                const float dt=sample.timestamp-trainingClientTime_;
                if(dt<0.f||dt>0.25f)trainingFallVelocityValid_=false;
                else if(dt==0.f){} // A repeated move does not erase a valid velocity.
                else if(trainingClientMoveMode_==3&&sample.mode==3){
                    float v[3]{};bool valid=true;
                    for(int i=0;i<3;++i){v[i]=(sample.location[i]-trainingClientLocation_[i])/dt;if(!std::isfinite(v[i])||std::abs(v[i])>5000.f)valid=false;}
                    trainingFallVelocityValid_=valid&&v[2]<0;
                    if(trainingFallVelocityValid_){trainingFallSampleDelta_=dt;for(int i=0;i<3;++i)trainingFallVelocity_[i]=v[i];}
                }else if(trainingClientMoveMode_==3&&sample.mode==1){
                    if(trainingFallVelocityValid_){
                        // The final position sample can already be clamped to the
                        // floor. Advance the last falling velocity to its sample
                        // endpoint, then to the impact over the remaining distance.
                        constexpr float gravity=980.f;
                        const float endpointSpeed=-trainingFallVelocity_[2]+gravity*trainingFallSampleDelta_*0.5f;
                        const float remaining=(std::max)(0.f,trainingClientLocation_[2]-sample.location[2]);
                        const float impactSpeed=std::sqrt(endpointSpeed*endpointSpeed+2.f*gravity*remaining);
                        const auto damage=game::training::fallDamage(trainingFallVelocity_[0],trainingFallVelocity_[1],-impactSpeed);
                        if(damage&&*damage>0.f&&!applyTrainingDamage(*damage,true,nullptr,15))ogbg::log::warn("health","fall damage update failed");
                    }
                    trainingFallVelocityValid_=false;
                }else if(sample.mode!=3)trainingFallVelocityValid_=false;
            }
            // The unmodified client remains stuck in swimming at shores and
            // does not switch PoseState on its own. Run water transitions on
            // both Training (measured lake heightfield) and Erangel (sea level
            // Z=0 with native terrain and walkable collision).
            const bool erangelWater=static_cast<bool>(battleRoyaleGroundHeight_) && !battleRoyaleAirborne_ && !battleRoyaleVehicleChannel_;
            bool swimMovementCorrected=false;
            if(trainingMap || erangelWater){
                const auto waterNow=std::chrono::steady_clock::now();
                auto sendPose=[&](bool swimming){
                    Bunch b;b.chIndex=trainingPawnChannel_;b.chType=kChTypeActor;b.reliable=true;
                    return queueBunch(b,[&](BitWriter&w){BitWriter props(32);props.writeBit(0);props.writeIntPacked(85);props.writeIntWrapped(swimming?6:0,12);props.writeIntPacked(0);game::weapon::content(w,props,true);});
                };
                const auto correctMovement=[&](float x,float y,float z,std::uint8_t mode){
                    return queueTrainingMovementCorrection(sample.timestamp,{x,y,z},mode);
                };
                const bool sampleSwimming=sample.mode==4;
                if((sampleSwimming && (!trainingSwimPose_ || !*trainingSwimPose_)) ||
                   (!sampleSwimming && trainingSwimPose_ && *trainingSwimPose_)){
                    if(!sendPose(sampleSwimming)||!flush()){close("Water swim pose update failed");return;}
                    trainingSwimPose_=sampleSwimming;
                }
                if(!correctedSurface && !battleRoyaleCorrection_ && !blockedByBodieGate && !periverkaFightSpawnPending_ &&
                   (sample.mode==4||sample.mode==1)){
                    const auto sampleFloor=[&](float x,float y,float refZ)->std::optional<double>{
                        if(erangelWater){
                            if(const auto h=battleRoyaleGroundHeight_(x,y,refZ))return static_cast<double>(*h);
                            return std::nullopt;
                        }
                        static const auto terrain=[](){
                            game::training::collision::Heightfield h;
                            const char* file=std::getenv("LITE_CPP_TEST_GRENADE_SIM_TERRAIN");
                            const std::array<unsigned char,32> expected{0xf2,0xea,0x19,0x40,0x95,0xb4,0x79,0x89,0xe2,0x68,0x59,0xce,0xa1,0x2b,0x43,0x42,0xfa,0xe7,0x4e,0x98,0x6e,0x23,0xa9,0x1d,0xc4,0x08,0xc0,0x29,0x9a,0xc6,0x1a,0x69};
                            std::ifstream input(file&&*file?file:"tests/training-heightfield-v1.bin",std::ios::binary);
                            if(!input||!h.load(input,expected))ogbg::log::warn("movement","Training water landscape unavailable; shore corrections disabled");
                            return h;
                        }();
                        return terrain.heightAt(x,y);
                    };
                    const double waterZ=erangelWater?static_cast<double>(game::erangel::kClientWaterlineZ)
                                                    :static_cast<double>(game::training::kWaterSurfaceZ);
                    game::training::SwimGroundSample water;
                    water.x=sample.location[0];water.y=sample.location[1];water.z=sample.location[2];
                    water.accelerationX=sample.acceleration[0];water.accelerationY=sample.acceleration[1];
                    water.floor=sampleFloor(water.x,water.y,water.z);
                    const float mag=std::hypot(water.accelerationX,water.accelerationY);
                    if(mag>1.f){
                        const float dirX=water.accelerationX/mag,dirY=water.accelerationY/mag;
                        const float aheadX=water.x+dirX*100.f,aheadY=water.y+dirY*100.f;
                        water.ahead=sampleFloor(aheadX,aheadY,water.z);
                        if(erangelWater){
                            const float stepX=water.x+dirX*60.f,stepY=water.y+dirY*60.f;
                            water.stepAhead=sampleFloor(stepX,stepY,water.z);
                            if(battleRoyaleThrowableSweep_){
                                if(water.stepAhead){
                                    const float startZ=(std::max)(water.z,static_cast<float>(*water.stepAhead)+45.f);
                                    const float endZ=static_cast<float>(*water.stepAhead)+90.f;
                                    water.stepBlocked=battleRoyaleThrowableSweep_({water.x,water.y,startZ},{stepX,stepY,endZ},25.f).hit;
                                }
                                if(water.ahead){
                                    const float startZ=(std::max)(water.z,static_cast<float>(*water.ahead)+45.f);
                                    const float endZ=static_cast<float>(*water.ahead)+90.f;
                                    water.aheadBlocked=battleRoyaleThrowableSweep_({water.x,water.y,startZ},{aheadX,aheadY,endZ},25.f).hit;
                                }
                            }
                        }
                    }
                    if(sample.mode==4 && waterNow>=trainingNextSwimShoreRetry_){
                        std::optional<game::training::SwimExitTarget> exitTarget;
                        if(erangelWater){
                            exitTarget=game::training::erangelWaterExitTarget(water,waterZ);
                        }else if(game::training::shouldExitTrainingWater(water,waterZ)){
                            exitTarget=game::training::SwimExitTarget{water.x,water.y,static_cast<float>(*water.floor)+90.f};
                        }
                        if(exitTarget){
                            if(!sendPose(false)||!correctMovement(exitTarget->x,exitTarget->y,exitTarget->z,1)||!flush()){
                                close("Water shore transition failed");return;
                            }
                            trainingSwimPose_=false;
                            trainingNextSwimShoreRetry_=waterNow+std::chrono::milliseconds(200);
                            swimMovementCorrected=true;
                            ogbg::log::info("movement",erangelWater?"Erangel shallow-water walking transition":"Training shallow-water walking transition");
                        }
                    }
                    if(sample.mode==1 && waterNow>=trainingNextSwimEntryRetry_ && game::training::shouldEnterTrainingWater(water,waterZ)){
                        if(!sendPose(true)||!correctMovement(water.x,water.y,water.z,4)||!flush()){
                            close("Water swim entry failed");return;
                        }
                        trainingSwimPose_=true;
                        trainingNextSwimEntryRetry_=waterNow+std::chrono::milliseconds(300);
                        swimMovementCorrected=true;
                        ogbg::log::info("movement",erangelWater?"Erangel deep-water swimming transition":"Training deep-water swimming transition");
                    }
                    if(sample.mode==4)trainingNextSwimEntryRetry_={};else trainingNextSwimShoreRetry_={};
                }else{trainingNextSwimShoreRetry_={};trainingNextSwimEntryRetry_={};}
            }
            remoteMotion_.update(sample,resolved,periverkaFightSpawnPending_ || correctedSurface);
            if (sample.mode == 5 && (sample.flags & 1u) && std::getenv("LITE_CPP_MATCH_ERANGEL_BR"))
                battleRoyaleActions_ |= static_cast<unsigned>(BattleRoyaleAction::Jump);
            remoteMotionReceived_=std::chrono::steady_clock::now();
            if(battleRoyaleDescentRecovery_&&resolved&&sample.mode==17)
                battleRoyaleDescentRecovery_->acknowledge(remoteMotionReceived_);
            if (battleRoyaleExitRecovery_ && resolved && std::isfinite(sample.timestamp)) {
                const game::BattleRoyaleRound::Position position{sample.location[0], sample.location[1], sample.location[2]};
                battleRoyaleExitRecovery_->observe(position, sample.mode, sample.timestamp, remoteMotionReceived_);
            }
            trainingHasClientMove_=true;trainingClientTime_=sample.timestamp;trainingClientMoveMode_=sample.mode;
            if(sample.hasView){trainingClientView_=sample.view;trainingHasClientView_=true;watchViewReceived_=remoteMotionReceived_;}
            for(int i=0;i<3;++i)trainingClientLocation_[i]=sample.location[i];
            recordWeaponBehavior();
            if (correctedSurface) {
                if (!queueTrainingMovementCorrection(sample.timestamp,
                    {sample.location[0], sample.location[1], sample.location[2]}, sample.mode, false) || !flush())
                    close("Ground movement correction failed");
                return;
            }
            if (swimMovementCorrected) {
                // Do not send ClientAckGoodMove for the same timestamp that was
                // already corrected with ClientAdjustPosition above.
                return;
            }
            if (blockedByBodieGate) {
                if (remoteMotionReceived_ >= nextBodieGateCorrection_) {
                    nextBodieGateCorrection_ = remoteMotionReceived_ + std::chrono::milliseconds(50);
                    if (!queueTrainingMovementCorrection(sample.timestamp,
                        {sample.location[0], sample.location[1], sample.location[2]}, sample.mode, false))
                        close("Bodie gate movement correction failed");
                }
                // Acknowledge the corrected step, not the rejected location.
                return;
            }
            if (battleRoyaleCorrection_) {
                const auto correction = *battleRoyaleCorrection_;
                battleRoyaleCorrection_.reset();
                if (!queueTrainingMovementCorrection(sample.timestamp, correction.position, correction.mode))
                    close("Battle Royale movement correction failed");
                return;
            }
            // Correct the next unacknowledged move; reusing a previously
            // acknowledged timestamp causes the client to ignore the correction.
            if(periverkaFightSpawnPending_){
                periverkaFightSpawnPending_=false;
                if(!sendPeriverkaFightStart()||!flush()){close("FFA fight spawn update failed");return;}
                return;
            }
        }
    }
    // Old moves have no location. Current moves and both dual variants use
    // the current timestamp obtained by the complete parameter decoder above.
    if(field==kServerMoveOld){
        if(parameterBits<33||reader.readBit()==0)return;
        acknowledgement=reader.readFloat();
    }
    if (reader.isError() || !std::isfinite(acknowledgement) || acknowledgement<0) {
        return;
    }
    const float timestamp=acknowledgement;

    Bunch ack;
    ack.chIndex = bunch.chIndex;
    ack.chType = kChTypeActor;
    queueBunch(ack, [timestamp, kMovementFieldModulus, kClientAckGoodMove,
                   kMovementComponentGuid](BitWriter& payload) {
        BitWriter block(64);
        block.writeIntWrapped(kClientAckGoodMove, kMovementFieldModulus);
        block.writeIntPacked(33);  // one Send bit plus the 32-bit float
        block.writeBit(1);
        block.writeFloat(timestamp);
        payload.writeBit(0);  // bHasRepLayout
        payload.writeBit(0);  // bIsActor: the component, not the channel's actor
        payload.writeIntPacked(kMovementComponentGuid);
        // WriteContentBlockHeader adds this bit only on the server side (datachannel_418.cpp:2716):
        // bStablyNamed, then the class guid when the name is not stable. The movement component is a
        // default subobject, so the name is stable and the bit alone follows the guid. Omitting it
        // made the client read the RPC index as a class guid and close channel 0.
        payload.writeBit(1);
        payload.writeIntPacked(static_cast<std::uint32_t>(block.numBits()));
        payload.serializeBits(block.data(), block.numBits());
    });
    ogbg::log::debug("net", "ClientAckGoodMove t=" + std::to_string(timestamp) + " on ch" +
                                std::to_string(bunch.chIndex) + " to " + address_);
}

std::uint32_t UeNetConnection::resolveTrainingReference(const ClientObjectReference&ref,std::int32_t channel){
    struct Export{std::uint32_t guid,outer;const ClientObjectReference*ref;};
    std::vector<Export> exports;
    std::function<std::uint32_t(const ClientObjectReference&)> assign=[&](const ClientObjectReference&r){
        if(r.guid!=1)return r.guid;
        if(!r.outer)return std::uint32_t(0);
        const auto outer=assign(*r.outer);if(r.outer->guid&&!outer)return std::uint32_t(0);
        const auto id=objectIds_.named(outer,r.path,outer==playerObjects_.pawn);
        if(id)exports.push_back({id,outer,&r});return id;
    };
    const auto id=assign(ref);if(!id||exports.empty())return id;
    Bunch exp;exp.chIndex=channel;exp.chType=kChTypeActor;exp.reliable=true;exp.hasPackageMapExports=true;
    if(!queueBunch(exp,[&](BitWriter&w){w.writeBit(0);w.writeUInt32(static_cast<std::uint32_t>(exports.size()));
        for(const auto&e:exports){w.writeIntPacked(e.guid);w.writeUInt8(e.ref->flags);w.writeIntPacked(e.outer);if(e.outer)w.writeUInt8(0);w.writeString(e.ref->path);if(e.ref->flags&4)w.writeUInt32(e.ref->checksum);}
    }))return 0;
    return id;
}

void UeNetConnection::maybeHandlePickup(const Bunch& bunch, BitReader& reader) {
    if(nativePlayer_&&bunch.chIndex!=trainingPawnChannel_)return;
    // The client's pickup request is PickupManagerComponent::ServerPickUpTarget(Target,
    // AdditionalParam, EquipSlotName, PickUpCount), netguid 68 field 5 on the wire; the server's
    // go-ahead is ControlClientPickUpTarget(Target, AdditionalParam), field 2 on the same component
    // (relite_generated_net_fields.lua). The client writes field 5 in three bits, which puts the
    // class modulus in [10,13]; 10 keeps field 2 at three bits as well.
    constexpr std::uint32_t kPickupManagerGuid = 68;
    constexpr std::int32_t kPickupFieldModulus = 10;
    constexpr std::int32_t kServerPickUpTarget = 5;
    constexpr std::int32_t kControlClientPickUpTarget = 2;

    // A bunch may contain several content blocks. Process each bounded block, rather than
    // assuming that PickupManager is the first one. In this Lite build the client can use
    // NetGUID_Default (1) and send a stable object path plus network checksum inline.
    bool foundPickup = false;
    std::size_t pickupEnd = 0;
    while (!reader.isError() && reader.bitsLeft() >= 10) {
        const bool hasRepLayout = reader.readBit() != 0;
        const bool isActor = reader.readBit() != 0;
        std::uint32_t componentGuid = 0;
        std::string componentName;
        if (!isActor) {
            ClientObjectReference component;
            if(!readClientObjectReference(reader,component))return;
            componentGuid=component.guid;componentName=component.path;
        }
        const std::uint32_t payloadBits = reader.readIntPacked();
        if (reader.isError() || payloadBits > reader.bitsLeft()) return;
        if (!hasRepLayout && !isActor &&
            (componentGuid == kPickupManagerGuid || (pickupManagerGuid_ && componentGuid == pickupManagerGuid_) || componentName == "PickupManager")) {
            foundPickup = true;
            pickupEnd = reader.posBits() + payloadBits;
            break;
        }
        reader.skipBits(payloadBits);
    }
    if (!foundPickup) return;
    reader.setNumBits(pickupEnd);
    const std::int32_t field = reader.readIntWrapped(kPickupFieldModulus);
    const std::uint32_t paramBits = reader.readIntPacked();
    if (field != kServerPickUpTarget || reader.isError() || paramBits > reader.bitsLeft()) {
        return;
    }
    reader.setNumBits(reader.posBits() + paramBits);
    if(std::getenv("LITE_CPP_TEST_PICKUP_USE_TRACE")&&paramBits<=2048){
        BitReader sample=reader;BitWriter capture(paramBits+8);
        while(!sample.atEnd()&&!sample.isError())capture.writeBit(sample.readBit());
        ogbg::log::info("pickup-trace","field="+std::to_string(field)+" bits="+std::to_string(paramBits)+" data="+hex(capture.data(),(paramBits+7)/8));
    }
    // The captured M416 request uses a non-null Target, sometimes exported inline.
    // Resolve it against an authoritative world registry before granting any item.
    const bool hasTarget = reader.readBit() != 0;
    ClientObjectReference targetRef;
    if(hasTarget&&!readClientObjectReference(reader,targetRef))return;
    std::uint32_t target = targetRef.guid;
    int itemType=0,itemQuantity=0;
    const bool erangel = std::getenv("LITE_CPP_TEST_ERANGEL") != nullptr;
    const bool preparationPickup = erangel && (target == 1 || battleRoyalePreparationItems_.count(target));
    const game::training::MapItem* preparationItem = nullptr;
    if (preparationPickup) {
        if (!battleRoyalePreparation_ || !trainingHasClientMove_) return;
        std::vector<std::string> path;
        for (auto* part = &targetRef; part && part->guid; part = part->outer.get()) {
            if (part->guid == 1) {
                path.push_back(part->path);
            } else {
                std::vector<std::string> known;
                if (!objectIds_.hierarchy(part->guid, known)) return;
                path.insert(path.end(), known.begin(), known.end());
                break;
            }
        }
        preparationItem = game::erangel::preparationItem(path, trainingClientLocation_);
        if (!preparationItem) return;
    }
    if (hasTarget && target == 1) {
        const auto&path=targetRef.path;
        const auto outer=targetRef.outer?targetRef.outer->guid:0;
        ogbg::log::info("net", "pickup request object=" + path + " outer=" + std::to_string(outer));
        // Explicitly opt-in, isolated M416 protocol experiment. A real server needs an
        // authoritative world-item registry and a dynamically assigned PackageMap.
        const bool trial = std::getenv("LITE_CPP_TEST_PICKUP_M416") != nullptr;
        std::string lower=path;std::transform(lower.begin(),lower.end(),lower.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
        const char* map=std::getenv("LITE_CPP_TEST_MAP");
        const bool bodieMatch=game::bodie::enabled();
        const bool periverka=map&&std::string(map)=="periverka"&&std::getenv("LITE_CPP_TEST_PERIVERKA_FFA");
        const auto* mapped=erangel?preparationItem:
            bodieMatch?game::training::bodieMapItem(lower):game::training::mapItem(lower,periverka);
        const bool old556=!bodieMatch&&lower.rfind("bp_ammo_556mm_",0)==0;
        const bool ammo=std::getenv("LITE_CPP_TEST_AMMO")&&((mapped&&mapped->itemType==3)||old556);
        const bool consumable=std::getenv("LITE_CPP_TEST_CONSUMABLE_PICKUP")&&mapped&&mapped->itemType==6&&
            (!std::getenv("LITE_CPP_FIRST_AID_ONLY")||mapped->itemId==601005)&&
            (!std::getenv("LITE_CPP_HEALING_ONLY")||mapped->itemId==601004||mapped->itemId==601005||mapped->itemId==601006||(mapped->itemId==601001&&std::getenv("LITE_CPP_TEST_DRINK_USE"))||(mapped->itemId==601003&&std::getenv("LITE_CPP_TEST_PAINKILLER_USE"))||(mapped->itemId==601002&&std::getenv("LITE_CPP_TEST_ADRENALINE_USE"))||(mapped->itemType==6&&mapped->itemId>=602001&&mapped->itemId<=602004&&std::getenv("LITE_CPP_TEST_THROWABLE_PICKUP"))||mapped->itemId==603001);
        const bool attachment=std::getenv("LITE_CPP_TEST_ATTACHMENT_PICKUP")&&mapped&&mapped->itemType==2;
        const bool equipment=std::getenv("LITE_CPP_TEST_EQUIPMENT_PICKUP")&&mapped&&(mapped->itemType==5||mapped->itemType==4);
        const bool rifle=mapped&&game::training::pickupEnabled(game::training::rifle(mapped->itemId));
        itemType=(ammo||consumable||attachment||equipment||rifle)?(mapped?mapped->itemId:303001):101004;
        itemQuantity=mapped?mapped->quantity:0;
        const bool oldM416=!bodieMatch&&path.rfind("BP_Rifle_M416_Wrapper_",0)==0;
        if (!trial || (!ammo&&!consumable&&!attachment&&!equipment&&!rifle&&!oldM416) || outer == 0) {
            ogbg::log::warn("net", "pickup target is not yet mapped; no item granted");
            return;
        }
    }
    const bool hasAdditional = reader.readBit() != 0;
    const std::uint32_t additional = hasAdditional ? reader.readUInt32() : 0;
    // A drag to the first weapon sends its actual named slot, MainSlot1.
    // Unknown or unmeasured FName representations remain rejected.
    const bool hasSlot = reader.readBit() != 0;
    if(std::getenv("LITE_CPP_TEST_PICKUP_USE_TRACE"))ogbg::log::info("pickup-trace","request has explicit slot="+std::to_string(hasSlot));
    std::string equipSlot;
    if(reader.isError()||(hasSlot&&!game::training::readPickupEquipSlot(reader,equipSlot)))return;
    if(hasSlot&&std::getenv("LITE_CPP_TEST_PICKUP_USE_TRACE"))ogbg::log::info("pickup-trace","explicit slot name="+equipSlot);
    const bool hasCount = reader.readBit() != 0;
    const auto count = hasCount ? reader.readInt32() : 0;
    if(reader.isError()||!reader.atEnd()||count<0)return;
    if(target>1&&hasAdditional&&ffaDeathBoxClaim_&&trainingHasClientMove_){
        for(const auto& [id,box]:testFfaDeathBoxes_)if(box.listActor==target){
            // The native automatic and manual requests use the same pickup RPC.
            // Wait for the client's manual-pickup state before granting arena crate items.
            if (std::getenv("LITE_CPP_TEST_PERIVERKA_FFA") &&
                (!ffaDeathBoxAutoPickupBlocked_ || ffaDeathBoxAutoPickupSequence_ != 0)) return;
            const auto dx=box.origin[0]-trainingClientLocation_[0];
            const auto dy=box.origin[1]-trainingClientLocation_[1];
            const auto dz=box.origin[2]-trainingClientLocation_[2];
            if(dx*dx+dy*dy+dz*dz<350.f*350.f&&additional<=65535u&&count<=1000&&
               trainingHealth_>0.f)
                ffaDeathBoxClaim_(id,static_cast<int>(additional),count,[&](const auto& item,int amount){
                    return grantFfaDeathBoxItem(item,amount,equipSlot);
                });
            return;
        }
    }
    if(!itemType){auto known=trainingPickupItems_.find(target);if(known!=trainingPickupItems_.end())itemType=known->second;}
    const auto* definition=game::training::itemDefinition(itemType);
    if (reader.isError() || !reader.atEnd() || count < 0 || count > ((game::inventory::ammoDefinition(itemType)||(definition&&definition->type==6))?1000:1) || !target) return;
    if(target==1){
        target=resolveTrainingReference(targetRef,bunch.chIndex);if(!target)return;
        trainingPickupItems_[target]=itemType;
        trainingPickupQuantities_.emplace(target,itemQuantity);
        if(game::bodie::enabled() && definition && definition->type==1)
            bodieTableWeapons_.try_emplace(target);
        if(preparationPickup)battleRoyalePreparationItems_.insert(target);
        ogbg::log::info("net","pickup complete level hierarchy exported");
        const char* stage=std::getenv("LITE_CPP_TEST_STAGE");if(stage&&std::strcmp(stage,"export")==0)return;
    }
    if(trainingPickupItems_.find(target)==trainingPickupItems_.end())return;
    const auto ammoDrop=trainingDroppedAmmo_.find(target);
    if(ammoDrop!=trainingDroppedAmmo_.end()){
        const auto* spec=game::inventory::ammoDefinition(itemType);if(!spec)return;
    }
    if(definition&&definition->type==2&&std::getenv("LITE_CPP_TEST_ATTACHMENT_SCOPE_ONLY")&&!game::training::trainingOpticPickupSupported(itemType))return;
    if(definition&&(definition->type==5||definition->type==4)&&((trainingEquipmentSlots_.count(definition->subtype)&&!std::getenv("LITE_CPP_TEST_EQUIPMENT_SWAP"))||!playerObjects_.avatar||trainingNextAmmoIndex_>=256))return;
    if(definition&&definition->type==5&&definition->subtype==501&&std::getenv("LITE_CPP_TEST_EQUIPMENT_CAPACITY")){
        const auto slot=trainingEquipmentSlots_.find(501);
        if(slot!=trainingEquipmentSlots_.end()){
            const auto old=trainingUniqueItems_.find(slot->second);if(old==trainingUniqueItems_.end())return;
            const auto bonus=[](int id){return id==501001?150.0f:id==501002?200.0f:id==501003?250.0f:0.0f;};
            if(trainingCarriedWeight()>trainingBackpackCapacity_-bonus(old->second)+bonus(itemType))return;
        }
    }
    const bool grenadeSlot=hasSlot&&std::getenv("LITE_CPP_TEST_THROWABLE_PICKUP")&&definition&&definition->type==6&&itemType>=602001&&itemType<=602004&&equipSlot=="GrenadeSlot";
    const bool grenadePickup=std::getenv("LITE_CPP_TEST_THROWABLE_PICKUP")&&definition&&definition->type==6&&itemType>=602001&&itemType<=602004;
    const bool weaponSlot=hasSlot&&definition&&definition->type==1;
    const bool directWeaponAttach=hasSlot&&!grenadeSlot&&!weaponSlot&&definition&&definition->type==2;
    if(weaponSlot){const char* fixed=definition->subtype==106?"SubSlot":definition->subtype==108?"MeleeSlot":nullptr;if(fixed?equipSlot!=fixed:(equipSlot!="MainSlot1"&&equipSlot!="MainSlot2"))return;}
    std::uint32_t attachmentActor=0;
    if(directWeaponAttach){
        const auto weapon=trainingWeapons_.find(equipSlot);
        if(weapon==trainingWeapons_.end()||!game::training::attachmentCompatible(itemType,weapon->second.itemId))return;
        attachmentActor=weapon->second.actor;
    }else if(!hasSlot&&definition&&definition->type==2&&std::getenv("LITE_CPP_TEST_ATTACHMENT_USE")){
        const auto heldActor=trainingWeaponHolstered_||trainingActiveGrenade_?0:trainingWeaponGuid_;
        attachmentActor=game::training::automaticAttachmentTarget(trainingWeapons_,itemType,heldActor);
    }
    int pickupCount=count;
    const auto* ammoSpec=game::inventory::ammoDefinition(itemType);
    if(ammoSpec){
        int available=ammoDrop!=trainingDroppedAmmo_.end()?ammoDrop->second.count:trainingPickupQuantities_[target];
        if(available<=0&&ammoDrop==trainingDroppedAmmo_.end())available=ammoSpec->stack;
        pickupCount=count>0?(std::min)(count,available):available;
        const auto heldStack=trainingExtraStacks_.find(itemType);
        const int held=itemType==303001?trainingAmmoReserve_:(heldStack==trainingExtraStacks_.end()?0:heldStack->second.count);
        pickupCount=(std::min)(pickupCount,(std::numeric_limits<int>::max)()-held);
        if(pickupCount<=0)return;
    }
    if(!attachmentActor&&std::getenv("LITE_CPP_TEST_CAPACITY_ENFORCE")&&definition&&(definition->type==2||definition->type==3||definition->type==6)){
        int available=trainingPickupQuantities_[target];
        if(ammoDrop!=trainingDroppedAmmo_.end())available=ammoDrop->second.count;
        else if(ammoSpec)available=trainingPickupQuantities_[target]>0?trainingPickupQuantities_[target]:ammoSpec->stack;
        const int amount=ammoSpec?pickupCount:(count>0?(std::min)(count,available):available);
        const int fitting=trainingPickupFittingCount(itemType,amount);
        if(ammoSpec){pickupCount=fitting;if(!pickupCount){ogbg::log::info("inventory","ammunition pickup rejected: no capacity");return;}}
        else if(fitting!=amount){
            ogbg::log::info("inventory","experimental capacity rejected pickup; item="+std::to_string(itemType)+" count="+std::to_string(amount));return;
        }
    }
    const bool hideTrial=std::getenv("LITE_CPP_TEST_PICKUP_HIDE")!=nullptr;
    if(hideTrial){
        const auto last=trainingPickedAt_.find(target);
        if(last!=trainingPickedAt_.end()&&std::chrono::steady_clock::now()-last->second<std::chrono::seconds(10))return;
        if(ammoDrop==trainingDroppedAmmo_.end()&&itemType!=303001){if(game::inventory::ammoDefinition(itemType)){
            const auto it=trainingExtraStacks_.find(itemType);
            if(it==trainingExtraStacks_.end()&&trainingNextAmmoIndex_>=256)return;
        }}
        if(definition&&definition->type==2&&trainingNextAmmoIndex_>=256)return;
        if(definition&&definition->type==6){const auto it=trainingExtraStacks_.find(itemType);const int held=it==trainingExtraStacks_.end()?0:it->second.count;
            if(it==trainingExtraStacks_.end()&&trainingNextAmmoIndex_>=256)return;
            const int available=trainingPickupQuantities_[target];const int amount=count>0?(std::min)(count,available):available;
            if(available<=0||held+amount>definition->maxCount)return;}
    }
    // The code below is a single-item wire experiment, not an authoritative inventory.
    // Never fabricate an M416 for a real request in the normal server configuration.
    if (!std::getenv("LITE_CPP_TEST_PICKUP_M416")) {
        ogbg::log::warn("net", "pickup response is experimental; no item granted");
        return;
    }

    const auto tableWeapon=bodieTableWeapons_.find(target);
    if(tableWeapon!=bodieTableWeapons_.end() && !enableBodieTableWeaponRespawn(target))return;

    std::uint32_t replyPickupManagerGuid = kPickupManagerGuid;
    if (std::getenv("LITE_CPP_TEST_PICKUP_MANAGER")) {
        if (pickupManagerGuid_) {
            replyPickupManagerGuid = pickupManagerGuid_;
        } else {
            // Measured object name/checksum; the identifier comes from this connection.
            const auto kManagerTrialGuid = objectIds_.named(playerObjects_.pawn, "PickupManager", true);
            if (!kManagerTrialGuid) return;
            Bunch manager;
            manager.chIndex = bunch.chIndex;
            manager.chType = kChTypeActor;
            manager.reliable = true;
            manager.hasPackageMapExports = true;
            if (!queueBunch(manager, [kManagerTrialGuid,this](BitWriter& payload) {
                    payload.writeBit(0);
                    payload.writeUInt32(1);
                    payload.writeIntPacked(kManagerTrialGuid);
                    payload.writeUInt8(7); // named object, checksum, no-load
                    payload.writeIntPacked(playerObjects_.pawn); // this connection's pawn
                    payload.writeUInt8(6); // known outer: no path
                    payload.writeString("PickupManager");
                    payload.writeUInt32(0xbf9c15c6);
                })) return;
            pickupManagerGuid_ = kManagerTrialGuid;
            replyPickupManagerGuid = kManagerTrialGuid;
            ogbg::log::info("net", "pickup manager exported; guid="+std::to_string(replyPickupManagerGuid)+" pawn="+
                                  std::to_string(playerObjects_.pawn)+" channel="+std::to_string(bunch.chIndex));
        }
    }

    Bunch reply;
    reply.chIndex = bunch.chIndex;
    reply.chType = kChTypeActor;
    reply.reliable = true;
    queueBunch(reply, [target, additional, hasTarget, hasAdditional, kPickupFieldModulus,
                     kControlClientPickUpTarget, replyPickupManagerGuid](BitWriter& payload) {
        BitWriter params(64);
        params.writeBit(hasTarget ? 1 : 0);
        if (hasTarget) {
            params.writeIntPacked(target);
        }
        params.writeBit(hasAdditional ? 1 : 0);
        if (hasAdditional) {
            params.writeUInt32(additional);
        }
        BitWriter block(96);
        block.writeIntWrapped(kControlClientPickUpTarget, kPickupFieldModulus);
        block.writeIntPacked(static_cast<std::uint32_t>(params.numBits()));
        block.serializeBits(params.data(), params.numBits());
        payload.writeBit(0);  // bHasRepLayout
        payload.writeBit(0);  // bIsActor
        payload.writeIntPacked(replyPickupManagerGuid);
        payload.writeBit(1);  // bStablyNamed, server side only
        payload.writeIntPacked(static_cast<std::uint32_t>(block.numBits()));
        payload.serializeBits(block.data(), block.numBits());
    });
    ogbg::log::info("net", "pickup go-ahead: ControlClientPickUpTarget target=" +
                               std::to_string(target) + " param=" + std::to_string(additional) +
                               " on ch" + std::to_string(bunch.chIndex) + " to " + address_);
    if (std::getenv("LITE_CPP_TEST_PICKUP_INVENTORY")) {
        const auto nextItemIndex=trainingNextAmmoIndex_;
        const auto droppedItem=trainingDroppedItems_.find(target);
        const auto droppedWeapon=trainingDroppedWeapons_.find(target);
        const bool isDroppedItem=droppedItem!=trainingDroppedItems_.end();
        const bool isDroppedWeapon=droppedWeapon!=trainingDroppedWeapons_.end();
        const bool isDroppedAmmo=trainingDroppedAmmo_.find(target)!=trainingDroppedAmmo_.end();
        std::uint64_t equipInstance=1003+nextItemIndex;
        const auto ffaActor=std::find_if(testFfaItems_.begin(),testFfaItems_.end(),[&](const auto& entry){return entry.second.actor==target;});
        const bool sharedFfaItem=ffaActor!=testFfaItems_.end();
        const int sharedCount=ammoSpec?pickupCount:(definition&&definition->type==6?(count>0?(std::min)(count,trainingPickupQuantities_[target]):trainingPickupQuantities_[target]):1);
        const bool granted=sharedFfaItem?(testFfaItemClaim_&&testFfaItemClaim_(ffaActor->first,ffaActor->second.generation,sharedCount,[&]{return grantFfaWorldItem(target,sharedCount,equipSlot);})):isDroppedWeapon?restoreTrainingGroundWeapon(target,equipSlot):isDroppedItem?restoreTrainingGroundItem(target,count,&equipInstance):isDroppedAmmo?restoreTrainingGroundAmmo(target,pickupCount):itemType==303001?grantTrainingAmmo(target,pickupCount):
            (ammoSpec?grantTrainingExtraAmmo(target,pickupCount):
             (grenadePickup?grantTrainingGrenade(target,itemType,count,grenadeSlot):
              (definition&&(definition->type==2||definition->type==4||definition->type==5||definition->type==6)?grantTrainingLooseItem(target,count):grantTrainingWeapon(target,equipSlot))));
        if(granted){
            if(preparationPickup)battleRoyalePreparationCollected_=true;
            using game::training::ItemSoundOperation;
            if(attachmentActor){
                if(!equipTrainingAttachment(equipInstance,itemType,attachmentActor)){
                    ogbg::log::warn("inventory","ground attachment was collected but automatic equip failed");
                    sendTrainingItemSound(itemType,ItemSoundOperation::Pickup);
                }
            }else sendTrainingItemSound(itemType,ItemSoundOperation::Pickup);
        }
        if(granted&&sharedFfaItem){
            // A weapon or armor pickup consumes its entire shared actor.
            // Retire it before the next inventory request on this connection.
            if(definition&&(definition->type==1||definition->type==5)&&!testRemoveFfaItem(ffaActor->first))
                ogbg::log::warn("inventory","shared pickup actor could not be retired immediately");
        }else if(granted&&(isDroppedAmmo||isDroppedItem||isDroppedWeapon)){
            // Dropped-item restore closes or updates its own actor.
        }else if(granted&&ammoSpec){
            const int remaining=trainingPickupQuantities_[target]-pickupCount;
            if(remaining>0){
                trainingPickupQuantities_[target]=remaining;
                if(!setTrainingStaticPickupQuantity(target,remaining))ogbg::log::warn("inventory","partial ammunition world update failed");
                ogbg::log::info("inventory","partial ammunition pickup; item="+std::to_string(itemType)+" taken="+std::to_string(pickupCount)+" remaining="+std::to_string(remaining));
            }else if(hideTrial){
                trainingPickupQuantities_[target]=ammoSpec->stack;
                if(!setTrainingStaticPickupQuantity(target,ammoSpec->stack))ogbg::log::warn("inventory","ammunition respawn quantity update failed");
                trainingPickedAt_[target]=std::chrono::steady_clock::now();
                if(!hideTrainingPickup(target))ogbg::log::warn("inventory","pickup hide RPC could not be queued");
            }
        }else if(granted&&hideTrial){
            trainingPickedAt_[target]=std::chrono::steady_clock::now();
            if(!hideTrainingPickup(target))ogbg::log::warn("inventory","pickup hide RPC could not be queued");
            if(tableWeapon!=bodieTableWeapons_.end())tableWeapon->second=trainingPickedAt_[target]+std::chrono::seconds(10);
        }
        return;
    }
    if (std::getenv("LITE_CPP_TEST_REFERENCE_RPC")) {
        // Isolated wire comparison: GUID 28 belongs to a replayed Niva, not a backpack.
        const auto guid = objectIds_.named(2, "BackpackComponent_BP_C_0", true);
        if (!guid) return;
        Bunch exp; exp.chIndex=2; exp.chType=kChTypeActor; exp.reliable=true; exp.hasPackageMapExports=true;
        if (!queueBunch(exp, [guid](BitWriter& w) {
            w.writeBit(0); w.writeUInt32(1); w.writeIntPacked(guid); w.writeUInt8(1);
            w.writeIntPacked(2); w.writeUInt8(0); w.writeString("BackpackComponent_BP_C_0");
        })) return;
        static const unsigned char body[]={0x7f,0x09,0x04,0x00,0x00,0x00,0xb8,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x20,0x00,0x00,0x00,0x80,0x51,0x31,0x00,0xa0,0x05,0x00};
        Bunch update; update.chIndex=2; update.chType=kChTypeActor; update.reliable=true;
        if (!queueBunch(update, [guid](BitWriter& w) {
            w.writeBit(0); w.writeBit(0); w.writeIntPacked(guid); w.writeBit(1);
            w.writeIntPacked(193); w.serializeBits(body,193);
        })) return;
        ogbg::log::info("net", "pickup existing backpack reference RPC diagnostic sent with fresh guid");
        return;
    }
    const char* stage = std::getenv("LITE_CPP_TEST_STAGE");
    if (stage && std::strcmp(stage, "rpc") == 0) return;

    // Do not serialize FBattleItemData from its C++ memory layout. Unreal's
    // replicated array uses a field/delta layout, not the SDK struct order.
    // The former guessed ItemList and pBackpackComp export corrupted the client
    // channel (GUID 28 is already a Niva in the bootstrap).
    ogbg::log::warn("net", "pickup inventory replication is not implemented; no fabricated ItemList sent");

}

bool UeNetConnection::enableBodieTableWeaponRespawn(std::uint32_t target){
    if(trainingPickupChannels_.count(target))return true;
    if(trainingNextPickupChannel_>=8000)return false;
    Bunch b;b.chIndex=trainingNextPickupChannel_;b.chType=kChTypeActor;b.reliable=true;b.open=true;b.hasMustBeMappedGuids=true;
    if(!queueBunch(b,[=](BitWriter&w){
        game::inventory::u16(w,1);w.writeIntPacked(target);w.writeIntPacked(target);
        BitWriter props(32);
        props.writeBit(0);
        props.writeIntPacked(21);props.writeBit(1); // PickUpWrapperActor.bIsTrainingMode
        props.writeIntPacked(0);
        game::weapon::content(w,props,true);
    })||!flush())return false;
    trainingPickupChannels_[target]=trainingNextPickupChannel_++;
    return true;
}

bool UeNetConnection::hideTrainingPickup(std::uint32_t target){
    // Static map actor: its path was already exported by resolveTrainingReference.
    // The actor's own multicast RPC hides it for the supplied duration.
    auto found=trainingPickupChannels_.find(target);
    const bool open=found==trainingPickupChannels_.end();
    const auto channel=open?allocateTrainingPickupChannel():found->second;
    if(!channel)return false;
    Bunch b;b.chIndex=channel;b.chType=kChTypeActor;b.reliable=true;b.open=open;b.hasMustBeMappedGuids=open;
    if(!queueBunch(b,[=](BitWriter&w){
        if(open){game::inventory::u16(w,1);w.writeIntPacked(target);w.writeIntPacked(target);}
        BitWriter args(40);args.writeBit(1);args.writeFloat(10.f);
        BitWriter rpc(64);rpc.writeIntWrapped(21,24);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());
        w.writeBit(0);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));w.serializeBits(rpc.data(),rpc.numBits());
    }))return false;
    if(open)trainingPickupChannels_[target]=channel;
    flush();ogbg::log::info("inventory","pickup hide requested for 10s; target="+std::to_string(target));return true;
}

bool UeNetConnection::setTrainingStaticPickupQuantity(std::uint32_t target,int quantity){
    if(quantity<0)return false;
    const auto found=trainingPickupChannels_.find(target);
    const bool open=found==trainingPickupChannels_.end();
    const auto channel=open?allocateTrainingPickupChannel():found->second;
    if(!channel)return false;
    if(open){
        Bunch opening;opening.chIndex=channel;opening.chType=kChTypeActor;opening.reliable=true;opening.open=true;opening.hasMustBeMappedGuids=true;
        if(!queueBunch(opening,[=](BitWriter&w){game::inventory::u16(w,1);w.writeIntPacked(target);w.writeIntPacked(target);})||!flush())return false;
        trainingPickupChannels_[target]=channel;
    }
    Bunch b;b.chIndex=channel;b.chType=kChTypeActor;b.reliable=true;
    if(!queueBunch(b,[=](BitWriter&w){
        // PickUpWrapperActor.BroadcastDataToAllClients(int32): the original
        // client uses this multicast to update an existing map pickup.
        BitWriter args(40);args.writeBit(1);args.writeInt32(quantity);
        BitWriter rpc(64);rpc.writeIntWrapped(16,24);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());
        game::weapon::content(w,rpc,false);
    }))return false;
    return flush();
}


bool UeNetConnection::applyTrainingDamage(float amount,bool environmentDeath,const FfaBlast* blast,int damageType,unsigned instigatorId){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(closed_)return false;
    const bool ffa=std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")!=nullptr;
    if(ffa&&!ffaEnvironmentDamageAllowed_)return true;
    if(battleRoyalePreparation_)return true;
    if(!trainingHealthInitialized_){trainingHealth_=std::getenv("LITE_CPP_TEST_LOW_HEALTH")?40.f:100.f;trainingHealthInitialized_=true;}
    const bool lethalDamage=ffa||std::getenv("LITE_CPP_MATCH_ERANGEL_BR");
    auto next=game::training::healthAfterDamage(trainingHealth_,amount,lethalDamage);if(!next)return false;
    if(*next==trainingHealth_)return true;
    const bool fatal=lethalDamage&&*next==0.f;
    if (fatal) {
        if (!queueFfaDeathWeaponHolster()) return false;
        detachBattleRoyaleVehicleForDeath();
    }
    const bool radial=fatal&&blast&&std::getenv("LITE_CPP_TEST_FFA_DAMAGE_CONTEXT");
    if(radial&&!sendFfaRadialDeath(trainingPawnChannel_,amount,*blast,0,instigatorId))return false;
    Bunch pawn;pawn.chIndex=trainingPawnChannel_;pawn.chType=kChTypeActor;pawn.reliable=true;
    if(!queueBunch(pawn,[&](BitWriter&w){BitWriter properties(128);properties.writeBit(0);properties.writeIntPacked(72);properties.writeFloat(*next);
        if(fatal){properties.writeIntPacked(74);properties.writeIntWrapped(2,4);}
        properties.writeIntPacked(0);game::weapon::content(w,properties,true);}))return false;
    if(fatal&&!radial){
        if(!queueBunch(pawn,[&](BitWriter&w){BitWriter args(128);args.writeBit(1);args.writeFloat(amount);
            const auto source=damageType==18||damageType==20||damageType==21?ffaPawnGuid(instigatorId):0;
            args.writeBit(0);args.writeBit(source!=0);if(source)args.writeIntPacked(source);
            args.writeBit(0);args.writeBit(1);args.writeBit(0);
            const int field=damageType==18?39:damageType==15&&std::getenv("LITE_CPP_TEST_FFA_FALL_CONTEXT")?41:43;
            BitWriter rpc(192);rpc.writeIntWrapped(field,172);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());game::weapon::content(w,rpc,false);
        }))return false;
    }
    if(!flush())return false;
    const float before=trainingHealth_;trainingHealth_=*next;
    if(ffa)ffaHealthRecovery_.onDamage(*next,std::chrono::steady_clock::now());
    if(fatal){
        if(environmentDeath){ffaEnvironmentFatalDamage_=amount;ffaEnvironmentBlast_=blast?std::optional<FfaBlast>(*blast):std::nullopt;ffaEnvironmentDamageType_=damageType?damageType:blast&&blast->item==602004?17:0;}
        cancelFfaLifeActions();
        if(!enterFfaDeathView())ogbg::log::warn("ffa-probe","death camera update failed");
    }
    ogbg::log::info("health",std::string(ffa?(environmentDeath?"FFA environment":"FFA blast"):"Training")+" damage="+std::to_string(amount)+" health="+std::to_string(before)+"->"+std::to_string(*next));
    return true;
}

std::optional<float> UeNetConnection::ffaBlastDamageAt(const FfaBlast& blast,const float* position,float radius,float halfHeight){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(blast.item!=602004||!position||(!trainingFragTestPartialWorld_&&!battleRoyaleVisibilityCheck_)||radius<=0||halfHeight<radius)return {};
    using namespace game::training::collision;
    const Vec3 origin{blast.x,blast.y,blast.z},victim{position[0],position[1],position[2]};
    const double dx=double(origin.x)-victim.x,dy=double(origin.y)-victim.y,dz=double(origin.z)-victim.z;
    const auto damage=game::training::fragDamageAtDistance(static_cast<float>(std::sqrt(dx*dx+dy*dy+dz*dz)));
    if(!damage||*damage<=0)return damage;
    const auto blocked=[&](Vec3 a,Vec3 b){
        return battleRoyaleVisibilityCheck_?!battleRoyaleVisibilityCheck_(a,b):testTrainingSceneSweep(a,b,0,true).hit;
    };
    if(!anyCapsuleAxisVisible(origin,victim,radius,halfHeight,blocked))return 0.f;
    return damage;
}

bool UeNetConnection::loadTrainingCollisionFixtures(const char* terrainFile){
    return game::training::collision::loadSceneFixtures(terrainFile, trainingFragTestTerrain_,
        trainingFragTestTriangles_, trainingFragTestCapsules_, trainingFragTestComplex_,
        trainingFragTestPartialWorld_, trainingFragTestComplexLoaded_);
}

std::optional<game::movement::TerrainRecovery> UeNetConnection::recoverTerrainPosition(
        game::training::collision::Vec3 position, bool trainingMap) {
    if (terrainRecovery_) return terrainRecovery_(position, trainingTestCapsuleHalfHeight_, trainingTestCapsuleRadius_);
    if (!movementTerrainLoadAttempted_) {
        movementTerrainLoadAttempted_ = true;
        const char* path = std::getenv("LITE_CPP_TEST_GRENADE_SIM_TERRAIN");
        if (trainingFragTestTerrain_.patches.empty())
            loadTrainingCollisionFixtures(path ? path : (trainingMap ? "tests/training-heightfield-v1.bin" : nullptr));
    }
    const auto height = trainingFragTestTerrain_.heightAt(position.x, position.y);
    if (!height) return {};
    const auto waterline = trainingMap ? std::optional{game::training::kWaterSurfaceZ} : std::nullopt;
    return game::movement::recoverBelowTerrain(position, trainingTestCapsuleHalfHeight_, static_cast<float>(*height),
        waterline, [&](float bottom, float top) -> std::optional<float> {
            const auto hit = testTrainingSceneSweep({position.x,position.y,top}, {position.x,position.y,bottom},0.f,false);
            if (!hit.hit || hit.startsOverlapping || hit.normal.z < .55f) return {};
            return top + (bottom - top) * static_cast<float>(hit.fraction);
        });
}

bool UeNetConnection::ffaEffectVisibleAt(const float* origin,const float* position,float radius,float halfHeight){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!origin||!position||radius<=0||halfHeight<radius)return false;
    for(int i=0;i<3;++i)if(!std::isfinite(origin[i])||!std::isfinite(position[i]))return false;
    using namespace game::training::collision;
    if(battleRoyaleVisibilityCheck_){
        return anyCapsuleAxisVisible({origin[0],origin[1],origin[2]},{position[0],position[1],position[2]},radius,halfHeight,[&](Vec3 a,Vec3 b){return !battleRoyaleVisibilityCheck_(a,b);});
    }
    if(!trainingFragTestPartialWorld_){
        // A visibility query can arrive before any throwable has been used.
        const char* terrainFile=std::getenv("LITE_CPP_TEST_GRENADE_SIM_TERRAIN");
        if(!loadTrainingCollisionFixtures(terrainFile)||!trainingFragTestPartialWorld_)return false;
    }
    return anyCapsuleAxisVisible({origin[0],origin[1],origin[2]},{position[0],position[1],position[2]},radius,halfHeight,[&](Vec3 a,Vec3 b){return testTrainingSceneSweep(a,b,0,true).hit;});
}

bool UeNetConnection::ffaPointVisible(const float (&origin)[3], const float (&point)[3]){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    using game::training::collision::Vec3;
    const Vec3 from{origin[0],origin[1],origin[2]}, to{point[0],point[1],point[2]};
    if(battleRoyaleVisibilityCheck_)return battleRoyaleVisibilityCheck_(from,to);
    if(!trainingFragTestPartialWorld_){
        const char* terrain=std::getenv("LITE_CPP_TEST_GRENADE_SIM_TERRAIN");
        if(!loadTrainingCollisionFixtures(terrain)||!trainingFragTestPartialWorld_)return false;
    }
    constexpr unsigned visibilityChannel = 3;
    std::array<unsigned char,32> responses{};
    responses.fill(2);
    // The bot only needs to know whether anything blocks sight. Check the
    // building before the landscape and stop at the first blocking surface.
    return !trainingFragTestTriangles_.sweep(from,to,0.f,visibilityChannel,responses,true).hit &&
           (!trainingFragTestComplexLoaded_ || !trainingFragTestComplex_.sweep(from,to,0.f,visibilityChannel,responses,true).hit) &&
           !trainingFragTestCapsules_.sweep(from,to,0.f,visibilityChannel,responses).hit &&
           !trainingFragTestTerrain_.sweep(from,to,0.f,true).hit;
}

game::training::collision::SphereTriangleHit UeNetConnection::sweepFfaProjectile(
    game::training::collision::Vec3 from, game::training::collision::Vec3 to, float radius) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return testTrainingSceneSweep(from,to,radius,false);
}

bool UeNetConnection::movePeriverkaBot(const float (&position)[3],float x,float y,float (&destination)[3]){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!trainingFragTestPartialWorld_){
        const auto* terrain=std::getenv("LITE_CPP_TEST_GRENADE_SIM_TERRAIN");
        if(!loadTrainingCollisionFixtures(terrain)||!trainingFragTestPartialWorld_)return false;
    }
    game::ffa::Spawn next{};
    const auto sweep = [this](auto from, auto to, float radius) {
        return testTrainingSceneSweep(from, to, radius, true);
    };
    if (!game::ffa::walkPeriverkaBot({position[0],position[1],position[2]}, x, y, next, sweep))
        return false;
    destination[0]=next.x;destination[1]=next.y;destination[2]=next.z;
    return true;
}

void UeNetConnection::testRegisterRemotePawn(unsigned peerId,std::uint32_t guid,int channel){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    testRetireRemotePawn(peerId);
    ffaProxyGuids_[peerId]=guid;
    ffaProxyOwners_[guid]=peerId;
    ffaProxyChannels_[guid]=channel;
}

void UeNetConnection::testRetireRemotePawn(unsigned peerId){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto old=ffaProxyGuids_.find(peerId);
    if(old==ffaProxyGuids_.end())return;
    ffaProxyOwners_.erase(old->second);
    ffaProxyChannels_.erase(old->second);
    ffaProxyVehicles_.erase(old->second);
    ffaProxyGuids_.erase(old);
}

std::uint32_t UeNetConnection::ffaPawnGuid(unsigned peerId) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!peerId)return playerObjects_.pawn;
    const auto found=ffaProxyGuids_.find(peerId);
    return found==ffaProxyGuids_.end()?0:found->second;
}

bool UeNetConnection::sendFfaRadialDeath(int channel,float amount,const FfaBlast& blast,unsigned victimId,unsigned instigatorId,const float* victimPosition){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(channel<=0||channel>=kMaxChannels||!std::isfinite(amount)||amount<=0.f||blast.item!=602004)return false;
    const float origin[]={blast.x,blast.y,blast.z};for(float v:origin)if(!std::isfinite(v))return false;
    const std::string path="/Game/Arts_PlayerBluePrints/Weapon/Grenade/BP_GrenadeDamageType";
    const auto package=objectIds_.named(0,path,false);
    const auto damageType=objectIds_.named(package,"BP_GrenadeDamageType_C",false);
    const auto victim=ffaPawnGuid(victimId),instigator=ffaPawnGuid(instigatorId);
    const auto mesh=objectIds_.named(victim,"CharacterMesh0",true);
    const auto hit=game::ffa::capsuleDamageHit(victimPosition?victimPosition:trainingClientLocation_,trainingTestCapsuleRadius_,trainingTestCapsuleHalfHeight_,origin,victim,mesh);
    if(!package||!damageType||!hit)return false;
    Bunch exp;exp.chIndex=channel;exp.chType=kChTypeActor;exp.reliable=true;exp.hasPackageMapExports=true;
    if(!queueBunch(exp,[&](BitWriter&w){w.writeBit(0);w.writeUInt32(2);w.writeIntPacked(damageType);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(path);w.writeUInt32(0);w.writeString("BP_GrenadeDamageType_C");w.writeUInt32(0);w.writeIntPacked(mesh);w.writeUInt8(7);w.writeIntPacked(victim);w.writeUInt8(0);w.writeString("CharacterMesh0");w.writeUInt32(3360587748u);}))return false;
    const auto args=game::ffa::radialDamage(amount,origin,damageType,instigator,0.f,*hit);
    if(!args||args->isError())return false;
    Bunch event;event.chIndex=channel;event.chType=kChTypeActor;event.reliable=true;
    return queueBunch(event,[&](BitWriter&w){BitWriter rpc(2304);rpc.writeIntWrapped(45,172);rpc.writeIntPacked(static_cast<std::uint32_t>(args->numBits()));rpc.serializeBits(args->data(),args->numBits());game::weapon::content(w,rpc,false);});
}

bool UeNetConnection::stopFfaCountdownSound(){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!nativePlayer_||closed_)return false;
    Bunch pawn;pawn.chIndex=trainingPawnChannel_;pawn.chType=kChTypeActor;pawn.reliable=true;
    return queueBunch(pawn,[](BitWriter& writer){
        BitWriter rpc(32);
        rpc.writeIntWrapped(57,172); // STExtraPlayerCharacter.Client_StopAllSound
        rpc.writeIntPacked(0);
        game::weapon::content(writer,rpc,false);
    })&&flush();
}

bool UeNetConnection::sendFfaRewardPickupNotice(int itemId,const std::string& playerName){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(closed_||playerName.empty()||(itemId!=101005&&itemId!=101006))return false;
    BitWriter args(1024);
    args.writeBit(1);args.writeInt32(itemId);
    args.writeBit(1);args.writeString(playerName);
    if(args.isError())return false;
    Bunch event;event.chIndex=2;event.chType=kChTypeActor;event.reliable=true;
    // Stock STExtraPlayerController.ClientNotifyPickupItem(ItemSpecificID, PlayerName).
    return queueBunch(event,[&](BitWriter& w){
        BitWriter rpc(1088);rpc.writeIntWrapped(131,268);
        rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));
        rpc.serializeBits(args.data(),args.numBits());game::weapon::content(w,rpc,false);
    })&&flush();
}

bool UeNetConnection::applyFfaBlastDamage(float amount,float& healthAfter,const FfaBlast* blast,unsigned instigatorId,int damageType){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!nativePlayer_||closed_||!ffaEnvironmentDamageAllowed_||trainingHealth_<=0.f||!std::isfinite(amount)||amount<=0.f)return false;
    if(!applyTrainingDamage(amount,false,blast,damageType,instigatorId))return false;
    healthAfter=trainingHealth_;return true;
}

void UeNetConnection::rememberFfaReadyLoadout(){
    FfaReadyLoadout ready;
    ready.weapons=trainingWeapons_;
    ready.stacks=trainingExtraStacks_;
    ready.uniqueItems=trainingUniqueItems_;
    ready.equipmentSlots=trainingEquipmentSlots_;
    ready.durability=trainingEquipmentDurability_;
    ready.length=trainingInventoryLength_;
    ready.nextIndex=trainingNextAmmoIndex_;
    ready.ammoIndex=trainingAmmoIndex_;
    ready.reserve=trainingAmmoReserve_;
    ready.grenade=trainingSelectedGrenade_;
    ready.capacity=trainingBackpackCapacity_;
    for(auto& entry:ready.weapons)if(entry.second.actor==trainingWeaponGuid_){
        entry.second.magazine=trainingMagazine_;
        entry.second.clipId=trainingClipId_;
        ready.selectedWeapon=entry.second.instance;
        break;
    }
    ffaReadyLoadout_=std::move(ready);
}

bool UeNetConnection::retainFfaRespawnAttachments(FfaReadyLoadout& restored) const{
    const auto& readyItems=ffaReadyLoadout_->uniqueItems;
    std::set<std::uint64_t> equippedInstances;
    std::vector<TrainingWeapon*> absentWeapons;

    for(auto& [slot,weapon]:restored.weapons){
        const auto carried=std::find_if(trainingWeapons_.begin(),trainingWeapons_.end(),[&](const auto& entry){
            return entry.second.instance==weapon.instance&&entry.second.itemId==weapon.itemId;
        });
        if(carried==trainingWeapons_.end()){
            absentWeapons.push_back(&weapon);
            continue;
        }

        weapon.attachments.clear();
        for(const auto& [socket,attachment]:carried->second.attachments){
            const auto index=static_cast<std::uint16_t>(attachment.instance-1003);
            const auto readyItem=readyItems.find(index);
            if(readyItem!=readyItems.end()&&readyItem->second==attachment.itemId){
                weapon.attachments.emplace(socket,attachment);
            }else{
                // Allocate only the equipped items. Keep these indices dense so
                // unrelated arena pickups do not use up later lives' inventory slots.
                if(restored.nextIndex>=256)return false;
                const auto restoredIndex=restored.nextIndex++;
                restored.uniqueItems.emplace(restoredIndex,attachment.itemId);
                weapon.attachments.emplace(socket,TrainingWeapon::Attachment{1003ULL+restoredIndex,attachment.itemId});
            }
            equippedInstances.insert(attachment.instance);
        }
        if(!weapon.attachments.empty())
            ogbg::log::info("inventory","FFA equipped attachments restored; weapon="+
                std::to_string(weapon.itemId)+" count="+std::to_string(weapon.attachments.size()));
    }

    // A starter attachment may have moved off a gun that we are returning
    // from the saved kit. Keep only its live assignment in that case.
    for(auto* weapon:absentWeapons){
        for(auto it=weapon->attachments.begin();it!=weapon->attachments.end();){
            if(equippedInstances.count(it->second.instance))it=weapon->attachments.erase(it);
            else ++it;
        }
    }
    for(auto& entry:restored.weapons)
        entry.second.magazine=(std::min)(entry.second.magazine,trainingWeaponCapacity(entry.second));
    restored.length=(std::max)(restored.length,restored.nextIndex);
    return true;
}

bool UeNetConnection::restoreFfaReadyLoadout(bool keepEquippedAttachments){
    auto& ready=*ffaReadyLoadout_;
    std::uint64_t newPrimary=0;
    if(ready.weapons.count("SubSlot")&&!ready.weapons.count("MainSlot1")&&!ready.weapons.count("MainSlot2")){
        for(const auto* slot:{"MainSlot1","MainSlot2"}){
            const auto carried=trainingWeapons_.find(slot);
            if(carried==trainingWeapons_.end())continue;
            const int item=carried->second.itemId;
            const auto* definition=game::training::itemDefinition(item);
            if(!definition||definition->subtype!=101||item==101005||item==101006)continue;
            const auto* rifle=game::training::rifle(item);
            if(!rifle||ready.nextIndex>=256)continue;
            // Keep the pistol-only kit's regular AR on later lives. Its arena
            // attachments are restored separately from their live assignment.
            auto weapon=carried->second;
            weapon.magazine=rifle->capacity;
            weapon.attachments.clear();
            weapon.index=ready.nextIndex++;
            ready.length=(std::max)(ready.length,ready.nextIndex);
            newPrimary=weapon.instance;
            ready.selectedWeapon=newPrimary;
            ready.weapons.emplace(slot,std::move(weapon));
            ogbg::log::info("inventory","Periverka pistol loadout promoted; item="+std::to_string(item));
            break;
        }
    }
    auto restored=ready;
    if(keepEquippedAttachments&&!retainFfaRespawnAttachments(restored))return false;
    if (keepEquippedAttachments) {
        for (auto& [slot, weapon] : restored.weapons) {
            if (weapon.magazine > 0) continue;
            const auto* rifle = game::training::rifle(weapon.itemId);
            if (!rifle || !rifle->ammoId) continue;
            const int capacity = trainingWeaponCapacity(weapon);
            if (capacity <= 0) continue;
            if (rifle->ammoId == 303001) {
                weapon.magazine = restored.reserve > 0 ? (std::min)(capacity, restored.reserve) : capacity;
                restored.reserve = (std::max)(0, restored.reserve - weapon.magazine);
                ++weapon.clipId;
                continue;
            }
            const auto reserve = restored.stacks.find(rifle->ammoId);
            if (reserve == restored.stacks.end() || reserve->second.count <= 0) {
                weapon.magazine = capacity;
                ++weapon.clipId;
                continue;
            }
            weapon.magazine = (std::min)(capacity, reserve->second.count);
            ++weapon.clipId;
            reserve->second.count -= weapon.magazine;
            if (!reserve->second.count) restored.stacks.erase(reserve);
            ogbg::log::info("ammo", std::string("FFA respawn loaded ") + rifle->label +
                "; clip=" + std::to_string(weapon.magazine));
        }
    }

    std::set<std::uint16_t> previousIndices;
    if(trainingAmmoReserve_>0)previousIndices.insert(trainingAmmoIndex_);
    for(const auto& entry:trainingExtraStacks_)previousIndices.insert(entry.second.index);
    for(const auto& entry:trainingUniqueItems_)previousIndices.insert(entry.first);
    for(const auto& entry:trainingWeapons_){
        const auto& weapon=entry.second;
        previousIndices.insert(weapon.index);
        Bunch retire;retire.chIndex=weapon.channel;retire.chType=kChTypeActor;retire.reliable=true;retire.close=true;
        if(weapon.channel&&!queueBunch(retire,[](BitWriter&){}))return false;
    }
    const auto lastWeapon=newPrimary?newPrimary:(trainingWeaponGuid_?trainingWeaponInstance_:0);
    trainingWeapons_=std::move(restored.weapons);
    trainingExtraStacks_=std::move(restored.stacks);
    trainingUniqueItems_=std::move(restored.uniqueItems);
    trainingEquipmentSlots_=std::move(restored.equipmentSlots);
    trainingEquipmentDurability_=std::move(restored.durability);
    trainingInventoryLength_=restored.length;
    trainingNextAmmoIndex_=restored.nextIndex;
    trainingAmmoIndex_=restored.ammoIndex;
    trainingAmmoReserve_=restored.reserve;
    trainingSelectedGrenade_=restored.grenade;
    trainingBackpackCapacity_=restored.capacity;
    const auto findWeapon=[&](std::uint64_t instance){
        return std::find_if(trainingWeapons_.begin(),trainingWeapons_.end(),[&](const auto& entry){return entry.second.instance==instance;});
    };
    auto selected=findWeapon(lastWeapon);
    if(selected==trainingWeapons_.end())selected=findWeapon(ready.selectedWeapon);
    if(selected==trainingWeapons_.end())selected=trainingWeapons_.begin();
    for(auto& entry:trainingWeapons_)entry.second.channel=0; // recreated on the new pawn
    trainingWeaponGuid_=0;
    trainingWeaponItemId_=0;
    trainingWeaponHolstered_=true;
    trainingMagazine_=0;
    trainingClipId_=0;
    trainingPreviousWeaponSlot_=0;
    if(selected!=trainingWeapons_.end()&&!selectTrainingWeapon(selected->second.actor))return false;
    return sendFfaReadyInventory(previousIndices);
}

bool UeNetConnection::setBattleRoyalePreparation(bool permitted) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (battleRoyalePreparation_ == permitted) return true;
    battleRoyalePreparation_ = permitted;
    if (permitted) {
        rememberFfaReadyLoadout();
        return true;
    }
    trainingFallVelocityValid_ = false;
    if (trainingBreathAmount_ < 100.f) {
        trainingBreathAmount_ = 100.f;
        Bunch pawn; pawn.chIndex = trainingPawnChannel_; pawn.chType = kChTypeActor; pawn.reliable = true;
        if (!queueBunch(pawn, [&](BitWriter& w) {
            BitWriter properties(64); properties.writeBit(0); properties.writeIntPacked(58);
            properties.writeFloat(trainingBreathAmount_); properties.writeIntPacked(0);
            game::weapon::content(w, properties, true);
        }) || !flush()) return false;
    }
    if (battleRoyalePreparationCollected_) {
        if (!trainingWeapons_.empty() && !switchTrainingWeapon(0, false, true)) return false;
        cancelFfaLifeActions();
        ffaReadyLoadout_->length = (std::max)(ffaReadyLoadout_->length, trainingInventoryLength_);
        if (!restoreFfaReadyLoadout()) return false;
        periverkaHitProbes_.clear();
        battleRoyalePreparationCollected_ = false;
        ogbg::log::info("battle-royale", "Erangel preparation inventory cleared before boarding");
    }
    ffaReadyLoadout_.reset();
    return true;
}

bool UeNetConnection::grantBattleRoyaleLandingKit(int smg,int pistol) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!nativePlayer_ || closed_ || trainingHealth_ <= 0.f || !trainingHasClientMove_) return false;
    constexpr std::uint32_t target = 0xfffffff0u;
    if (trainingPickupItems_.count(target) || trainingPickupQuantities_.count(target)) return false;
    const auto grant = [&](int item, bool gun) {
        trainingPickupItems_[target] = item;
        trainingPickupQuantities_[target] = 1;
        const bool accepted = gun ? grantTrainingWeapon(target, "", true) : grantTrainingLooseItem(target, 1);
        trainingPickupItems_.erase(target);
        trainingPickupQuantities_.erase(target);
        return accepted;
    };
    if (smg && pistol) {
        std::map<int,int> reserves;
        for (const int item : {smg,pistol}) {
            const auto* rifle=game::training::rifle(item);
            if (!rifle) return false;
            const char* slot=item==smg ? "MainSlot1" : "SubSlot";
            if (!trainingWeapons_.count(slot)) {
                trainingPickupItems_[target]=item;
                trainingPickupQuantities_[target]=1;
                const bool accepted=grantTrainingWeapon(target,"",true,item==pistol);
                trainingPickupItems_.erase(target);
                trainingPickupQuantities_.erase(target);
                if (!accepted) return false;
            }
            reserves[rifle->ammoId]+=rifle->capacity;
        }
        for (const auto& [caliber,quantity] : reserves) {
            const auto existing=trainingExtraStacks_.find(caliber);
            const int held=existing==trainingExtraStacks_.end()?0:existing->second.count;
            if (held<quantity && !setTrainingAmmoCount(caliber,quantity)) return false;
        }
        return flush();
    }
    for (const int item : {501001,502001,503001}) {
        if (!trainingEquipmentSlots_.count(item / 1000) && !grant(item, false)) return false;
    }
    if (!trainingWeapons_.count("MainSlot1") && !trainingWeapons_.count("MainSlot2")) {
        if (!setTrainingAmmoCount(303001, (std::max)(60, trainingAmmoReserve_)) || !grant(101004, true)) return false;
    }
    return flush();
}

bool UeNetConnection::sendFfaReadyInventory(const std::set<std::uint16_t>& previousIndices){
    using namespace game::inventory;
    ItemId parent;parent.instance=playerObjects_.inventoryInstance;parent.type=1073741825;parent.specific=1;
    const auto attachTo=[](Item& item,const ItemId& owner){
        item.associationCount=1;
        item.associations.push_back({0,"Parent",owner,0});
    };
    std::map<std::uint16_t,Item> items;
    for(const auto index:previousIndices)if(index>0&&index<trainingInventoryLength_){
        Item removed;removed.id={0,false,false,0,0,0};removed.count=0;removed.maxCount=0;
        items.emplace(index,std::move(removed));
    }
    if(trainingAmmoReserve_>0)items[trainingAmmoIndex_]=ammo556(1002,trainingAmmoReserve_);
    for(const auto& entry:trainingExtraStacks_){
        const auto& stack=entry.second;
        if(const auto* spec=ammoDefinition(entry.first))items[stack.index]=ammo(*spec,1003+stack.index,stack.count);
        else if(const auto* def=game::training::itemDefinition(entry.first)){
            auto item=trainingItem(*def,1003+stack.index,stack.count);
            if(entry.first>=602001&&entry.first<=602004){
                item.equipped=entry.first==trainingSelectedGrenade_;
                attachTo(item,parent);
            }
            items[stack.index]=std::move(item);
        }
    }
    for(const auto& entry:trainingUniqueItems_){
        const auto* def=game::training::itemDefinition(entry.second);
        if(!def)return false;
        auto item=trainingItem(*def,1003+entry.first,1);
        const auto equipment=trainingEquipmentSlots_.find(def->subtype);
        if(equipment!=trainingEquipmentSlots_.end()&&equipment->second==entry.first){
            item.equipped=true;item.unique=true;item.stackable=false;
            attachTo(item,parent);
        }
        const auto durability=trainingEquipmentDurability_.find(entry.first);
        if(durability!=trainingEquipmentDurability_.end())item.additionalData.push_back({"RemainingDuability",durability->second,""});
        items[entry.first]=std::move(item);
    }
    for(const auto& entry:trainingWeapons_){
        const auto& weapon=entry.second;
        const auto* def=game::training::itemDefinition(weapon.itemId);
        if(!def)return false;
        auto item=weapon.itemId==101004?m416(weapon.instance):trainingItem(*def,weapon.instance,1);item.id.avatar=weapon.avatarId;
        item.unique=true;item.equipped=weapon.actor==trainingWeaponGuid_;
        attachTo(item,parent);
        items[weapon.index]=std::move(item);
        ItemId gun;gun.instance=weapon.instance;gun.specific=weapon.itemId;gun.avatar=weapon.avatarId;
        for(const auto& fitting:weapon.attachments){
            const auto attachment=items.find(static_cast<std::uint16_t>(fitting.second.instance-1003));
            if(attachment==items.end())return false;
            attachment->second.equipped=true;attachment->second.unique=true;
            attachTo(attachment->second,gun);
        }
    }

    Item root;buildTrainingRootItem(root);
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
    auto next=items.begin();
    do {
        std::vector<Update> batch{{0,root,2}};
        while(next!=items.end()&&batch.size()<3){
            batch.push_back({next->first,std::move(next->second),0x7fffff});
            ++next;
        }
        BitWriter data(kMaxBunchDataBits);
        data.writeBit(0);data.writeIntPacked(3);data.writeFloat(trainingBackpackCapacity_);
        BitWriter inventory(kMaxBunchDataBits);delta(inventory,trainingInventoryLength_,batch);
        if(inventory.isError())return false;
        BitReader fields(inventory.data(),inventory.numBits());fields.readBit();
        while(!fields.atEnd())data.writeBit(fields.readBit());
        if(data.isError()||!queueBunch(bag,[&](BitWriter& w){
            w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);
            w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(data.numBits()));w.serializeBits(data.data(),data.numBits());
        }))return false;
    } while(next!=items.end());
    return flush();
}

bool UeNetConnection::testRestoreFfaRespawnEquipment(){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_FFA_RESPAWN")||!nativePlayer_||closed_||!playerObjects_.avatar)return false;
    std::vector<game::training::AvatarSlot> visible;
    std::vector<game::inventory::Update> durability;
    for(const auto& entry:trainingEquipmentSlots_){
        const int slot=entry.first==501?8:entry.first==502?9:entry.first==503?10:0;
        const auto item=trainingUniqueItems_.find(entry.second);if(!slot||item==trainingUniqueItems_.end())continue;
        visible.push_back({slot,item->second,1003ULL+entry.second,avatarGender_,0,5});
        const float maximum=static_cast<float>(game::training::equipmentMaxDurability(item->second));
        if(maximum>0.f){game::inventory::Item update;update.additionalData.push_back({"RemainingDuability",maximum,""});durability.push_back({entry.second,update,1});trainingEquipmentDurability_[entry.second]=maximum;}
    }
    if(!durability.empty()){
        std::sort(durability.begin(),durability.end(),[](const auto&a,const auto&b){return a.index<b.index;});
        BitWriter delta(2048);game::inventory::delta(delta,trainingInventoryLength_,durability);if(delta.isError())return false;
        Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
        if(!queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());}))return false;
    }
    if(!visible.empty()){
        Bunch avatar;avatar.chIndex=trainingPawnChannel_;avatar.chType=kChTypeActor;avatar.reliable=true;
        if(!queueBunch(avatar,[&](BitWriter&w){BitWriter data(1024);data.writeBit(0);data.writeIntPacked(15);game::training::avatarArray(data,visible);data.writeIntPacked(0);w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.avatar);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(data.numBits()));w.serializeBits(data.data(),data.numBits());}))return false;
    }
    return flush();
}

bool UeNetConnection::finishFfaRespawnUi(){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!nativePlayer_||closed_||!trainingHasClientMove_)return false;
    if(trainingSelectedGrenade_){
        const auto stack=trainingExtraStacks_.find(trainingSelectedGrenade_);
        if(stack!=trainingExtraStacks_.end()&&stack->second.count>0){
            if(!switchTrainingGrenade(trainingSelectedGrenade_,false))return false;
        }else trainingSelectedGrenade_=0;
    }
    // Runtime controller NetFields: 127 = ClientInitIngameUIAfterRespawn.
    // No parameters. Send only after possession/movement and equipment restore.
    Bunch controller;controller.chIndex=2;controller.chType=kChTypeActor;controller.reliable=true;
    if(!queueBunch(controller,[](BitWriter&w){
        // The original FFA restart broadcasts completion before resetting its HUD.
        for(const auto field:{91u,127u}){
            BitWriter rpc(32);
            rpc.writeIntWrapped(field,268);
            rpc.writeIntPacked(0);
            game::weapon::content(w,rpc,false);
        }
    }))return false;
    return queuePlayingCamera(true) && flush();
}

bool UeNetConnection::testRestoreFfaRespawnWeapons(){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_FFA_RESPAWN")||!nativePlayer_||closed_)return false;
    return restoreNativePawnWeapons(std::getenv("LITE_CPP_TEST_FFA_RESPAWN_AMMO")!=nullptr, game::bodie::enabled());
}

bool UeNetConnection::restoreBattleRoyalePawnWeapons() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return nativePlayer_ && !closed_ && restoreNativePawnWeapons(true, false);
}

bool UeNetConnection::restoreNativePawnWeapons(bool restoreAmmo, bool bodieMatch) {
    if (trainingWeapons_.empty()) return true;
    if(restoreAmmo){
        for(auto& entry:trainingWeapons_)if(entry.second.actor==trainingWeaponGuid_){entry.second.magazine=trainingMagazine_;entry.second.clipId=trainingClipId_;}
        trainingRestoredLifeAmmo_.clear();
    }
    if(trainingNextWeaponChannel_+static_cast<int>(trainingWeapons_.size())>kMaxChannels)return false;
    std::set<int> bodieCalibers;
    for(const auto& entry:trainingWeapons_){
        const auto* rifle=game::training::rifle(entry.second.itemId);
        if(!rifle||!game::training::itemDefinition(entry.second.itemId))return false;
        if(bodieMatch&&restoreAmmo&&game::bodie::revivalAmmo(rifle->ammoId)>0)
            bodieCalibers.insert(rifle->ammoId);
        for(const auto& attachment:entry.second.attachments){
            if(!game::training::attachmentCompatible(attachment.second.itemId,entry.second.itemId))return false;
        }
    }
    for(const auto ammoId:bodieCalibers){
        if(!setTrainingAmmoCount(ammoId,game::bodie::revivalAmmo(ammoId)))return false;
    }
    const auto mesh=objectIds_.named(playerObjects_.pawn,"CharacterMesh0",true);if(!mesh)return false;
    Bunch exports;exports.chIndex=2;exports.chType=kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;
    if(!queueBunch(exports,[&](BitWriter&w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(mesh);w.writeUInt8(7);w.writeIntPacked(playerObjects_.pawn);w.writeUInt8(6);w.writeString("CharacterMesh0");w.writeUInt32(3360587748u);})||!flush())return false;
    unsigned activeSlot=0;
    for(auto& entry:trainingWeapons_){
        auto& weapon=entry.second;
        const auto* rifle=game::training::rifle(weapon.itemId);
        const auto* definition=game::training::itemDefinition(weapon.itemId);
        if(!rifle||!definition||trainingNextWeaponChannel_>=kMaxChannels)return false;
        if(bodieCalibers.count(rifle->ammoId)){
            weapon.magazine=trainingWeaponCapacity(weapon);
            ++weapon.clipId;
        }
        const bool wasActive=weapon.actor==trainingWeaponGuid_;
        const auto package=objectIds_.named(0,rifle->package,false);
        const auto archetype=objectIds_.named(package,rifle->archetype,false);
        const auto newActor=objectIds_.named(0,std::string(rifle->actor)+"_Respawn_"+std::to_string(++trainingWeaponOperation_),true);
        if(!package||!archetype||!newActor)return false;
        Bunch retire;retire.chIndex=weapon.channel;retire.chType=kChTypeActor;retire.reliable=true;retire.close=true;
        if(weapon.channel&&!queueBunch(retire,[](BitWriter&){}))return false;
        weapon.actor=newActor;weapon.channel=trainingNextWeaponChannel_++;
        // Let switchTrainingWeapon select the recreated actor and load its
        // magazine and clip ID together. The old actor no longer exists.
        Bunch weaponExports;weaponExports.chIndex=2;weaponExports.chType=kChTypeActor;weaponExports.reliable=true;weaponExports.hasPackageMapExports=true;
        if(!queueBunch(weaponExports,[&](BitWriter&w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(archetype);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(rifle->package);w.writeUInt32(0);w.writeString(rifle->archetype);w.writeUInt32(rifle->checksum);}))return false;
        game::weapon::State state;state.actor=weapon.actor;state.archetype=archetype;state.pawn=playerObjects_.pawn;state.mesh=mesh;
        auto gun=weapon.itemId==101004?game::inventory::m416(weapon.instance):game::inventory::trainingItem(*definition,weapon.instance,1);gun.id.avatar=weapon.avatarId;
        state.id=gun.id;state.playerName="CppUnmodified";state.slot=entry.first;
        state.magazineCapacity=rifle->capacity;state.fireModes=rifle->fireModes>=0?rifle->fireModes:game::training::defaultFireModes(rifle->itemId);
        state.fireMode=weapon.fireMode;state.shootWeapon=rifle->ammoId!=0;state.operation=trainingWeaponOperation_;
        if(restoreAmmo)state.autoUse=wasActive&&!trainingWeaponHolstered_;
        Bunch open;open.chIndex=weapon.channel;open.chType=kChTypeActor;open.reliable=true;open.open=true;open.hasMustBeMappedGuids=true;
        if(!queueBunch(open,[&](BitWriter&w){game::inventory::u16(w,1);w.writeIntPacked(archetype);game::weapon::initial(w,state);}))return false;
        Bunch properties;properties.chIndex=weapon.channel;properties.chType=kChTypeActor;properties.reliable=true;
        if(!queueBunch(properties,[&](BitWriter&w){BitWriter body(4096);game::weapon::properties(body,state);game::weapon::content(w,body,true);game::weapon::initialAttachments(w,state.id.specific,state.id.instance);}))return false;
        if(rifle->stateModulus&&!queueBunch(properties,[&](BitWriter&w){for(auto value:{1u,5u,2u})game::weapon::freshState(w,value,rifle->stateModulus);}))return false;
        for(const auto& attachment:weapon.attachments){
            if(!sendTrainingWeaponAttachments(weapon,attachment.first,attachment.second.itemId,attachment.second.instance,false))return false;
        }
        if(!weapon.attachments.empty()&&(!sendTrainingWeaponAttachmentAssociation(weapon)||!sendTrainingWeaponCombatState(weapon)))return false;
        if(wasActive)activeSlot=entry.first=="MainSlot1"?1:entry.first=="MainSlot2"?2:entry.first=="SubSlot"?3:4;
        if(restoreAmmo&&rifle->ammoId)trainingRestoredLifeAmmo_.push_back({weapon.actor,weapon.channel,weapon.magazine,weapon.clipId});
    }
    if(!flush())return false;
    if(activeSlot&&!switchTrainingWeapon(activeSlot,false,true))return false;
    if(!flush())return false;
    if(restoreAmmo&&!trainingRestoredLifeAmmo_.empty()){
        if(!snapshotReliableBarrier(trainingRestoredAmmoBarrier_))return false;
        trainingRestoredAmmoActor_=trainingRestoredLifeAmmo_.front().actor;trainingRestoredSwitchSlot_=activeSlot;
    }
    return true;
}

// Isolated DM experiment. Death, respawn, observer replication and complete
// collision validation are not implemented by this function.
bool UeNetConnection::retireTrainingGrenadeActors(){
    // Thrown projectiles use separate actors and retain their fuses.
    for(const auto& entry:trainingGrenadeChannels_){
        Bunch retire;retire.chIndex=entry.second;retire.chType=kChTypeActor;
        retire.reliable=true;retire.close=true;
        if(!queueBunch(retire,[](BitWriter&){}))return false;
    }
    trainingGrenadeChannels_.clear();
    trainingGrenadeActors_.clear();
    return true;
}

bool UeNetConnection::retireFfaHeldThrowables(){
    if(!retireTrainingGrenadeActors())return false;
    trainingActiveGrenade_=0;
    trainingSkillSeedKnown_=false;
    trainingSkillSeed_=0;
    trainingBurn_={};
    return flush();
}

bool UeNetConnection::enterFfaDeathView(){
    if(ffaDeathViewActive_||!std::getenv("LITE_CPP_TEST_FFA_DEATH_VIEW"))return true;
    Bunch pawn;pawn.chIndex=trainingPawnChannel_;pawn.chType=kChTypeActor;pawn.reliable=true;
    if(!queueBunch(pawn,[](BitWriter& writer){
        BitWriter props(32);props.writeBit(0);
        props.writeIntPacked(77);props.writeBit(0); // IsFPP, including first-person mesh visibility
        props.writeIntPacked(0);
        game::weapon::content(writer,props,true);
    }))return false;
    Bunch controller;controller.chIndex=2;controller.chType=kChTypeActor;controller.reliable=true;
    if(!queueBunch(controller,[](BitWriter& writer){
        BitWriter input(32);input.writeIntWrapped(26,268); // ClientIgnoreMoveInput
        input.writeIntPacked(1);input.writeBit(1);
        game::weapon::content(writer,input,false);
        // APlayerController.ClientSetCameraMode. Keep the dead pawn as the
        // view target while the camera manager frames it from third person.
        BitWriter mode(192);
        mode.writeBit(1);
        game::inventory::name(mode,"ThirdPerson");
        BitWriter camera(256);
        camera.writeIntWrapped(44,268);
        camera.writeIntPacked(static_cast<std::uint32_t>(mode.numBits()));
        camera.serializeBits(mode.data(),mode.numBits());
        game::weapon::content(writer,camera,false);
    }))return false;
    ffaDeathViewActive_=true;
    return flush();
}

bool UeNetConnection::leaveFfaDeathView(){
    if(!ffaDeathViewActive_)return true;
    Bunch controller;controller.chIndex=2;controller.chType=kChTypeActor;controller.reliable=true;
    if(!queueBunch(controller,[](BitWriter& writer){
        BitWriter input(32);input.writeIntWrapped(26,268); // ClientIgnoreMoveInput
        input.writeIntPacked(1);input.writeBit(0);
        game::weapon::content(writer,input,false);
    }))return false;
    ffaDeathViewActive_=false;
    return true;
}

bool UeNetConnection::queueTrainingMovementCorrection(float timestamp, game::training::collision::Vec3 location,
                                                      std::uint8_t mode, bool reliable) {
    if(!playerObjects_.movement)return false;
    Bunch update;update.chIndex=trainingPawnChannel_;update.chType=kChTypeActor;update.reliable=reliable;
    return queueBunch(update,[&](BitWriter& w){
        BitWriter params(256);params.writeBit(1);params.writeFloat(timestamp);params.writeBit(1);
        params.writeFloat(location.x);params.writeFloat(location.y);params.writeFloat(location.z);
        params.writeBit(0);params.writeBit(0);params.writeBit(0);params.writeBit(0);params.writeBit(1);params.writeUInt8(mode);
        BitWriter rpc(320);rpc.writeIntWrapped(6,32);rpc.writeIntPacked(static_cast<std::uint32_t>(params.numBits()));
        rpc.serializeBits(params.data(),params.numBits());
        w.writeBit(0);w.writeBit(0);w.writeIntPacked(playerObjects_.movement);w.writeBit(1);
        w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));w.serializeBits(rpc.data(),rpc.numBits());
    });
}

bool UeNetConnection::correctBattleRoyalePosition(game::training::collision::Vec3 location, std::uint8_t mode) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!nativePlayer_ || closed_) return false;
    battleRoyaleAirborne_ = mode != 1 && mode != 4;
    if (battleRoyaleAirborne_) {
        trainingSwimPose_.reset();
        trainingNextSwimShoreRetry_ = {};
        trainingNextSwimEntryRetry_ = {};
    }
    trainingFallVelocityValid_ = false;
    battleRoyaleCorrection_ = BattleRoyaleCorrection{location, mode};
    return true;
}

bool UeNetConnection::captureReliableHandoff(ReliableAckBarrier& barrier) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!flush())return false;
    snapshotReliableBarrier(barrier);
    return true;
}
bool UeNetConnection::reliableHandoffDelivered(const ReliableAckBarrier& barrier) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    for(std::size_t i=0;i<sentPackets_.size();++i)if(sentPacketIds_[i]>=0)
        for(const auto& sent:sentPackets_[i])if(barrier.contains(sent.bunch.chIndex,sent.bunch.chSequence))return false;
    return true;
}
void UeNetConnection::beginBattleRoyaleNativeDescent() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    battleRoyaleDescentRecovery_.emplace(std::chrono::steady_clock::now());
}
void UeNetConnection::tickBattleRoyaleNativeDescent() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!battleRoyaleDescentRecovery_||battleRoyaleDescentRecovery_->confirmed||!battleRoyaleAirborne_||closed_)return;
    const auto motion=testRemoteMotion();
    if(!motion)return;
    const auto now=std::chrono::steady_clock::now();
    if(!battleRoyaleDescentRecovery_->shouldRepair(now,remoteMotionReceived_,motion->mode,motion->timestamp))return;
    // Correct only a fresh, still-falling move at its CURRENT location. Leave
    // native component state untouched so opening animation/audio cannot replay.
    if(correctBattleRoyalePosition({motion->location[0],motion->location[1],motion->location[2]},17))
        ogbg::log::warn("battle-royale","native descent activation retried at current client position");
}
void UeNetConnection::beginBattleRoyaleAircraftExit(game::BattleRoyaleRound::Position departure) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    battleRoyaleExitRecovery_.emplace(departure, std::chrono::steady_clock::now());
}

void UeNetConnection::markBattleRoyaleAircraftExitRetried() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (battleRoyaleExitRecovery_) battleRoyaleExitRecovery_->markRetrySent(std::chrono::steady_clock::now());
}

std::optional<game::erangel::AircraftExitStep> UeNetConnection::battleRoyaleAircraftExitStep() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!battleRoyaleExitRecovery_) return std::nullopt;
    return battleRoyaleExitRecovery_->next(std::chrono::steady_clock::now());
}

void UeNetConnection::finishBattleRoyaleAircraftExit() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    battleRoyaleExitRecovery_.reset();
}

void UeNetConnection::completeBattleRoyaleWalking(game::BattleRoyaleRound::Position landing) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    battleRoyaleAirborne_ = false;
    battleRoyaleDescentRecovery_.reset();
    trainingFallVelocityValid_ = false;
    battleRoyaleCorrection_.reset();
    if (schoolRoofSupport_) {
        landing.z -= trainingTestCapsuleHalfHeight_;
        schoolRoofLanding_.begin(landing, std::chrono::steady_clock::now(), schoolRoofSupport_);
    }
}

bool UeNetConnection::applyBattleRoyaleZoneDamage(float amount) {
    return applyTrainingDamage(amount, false);
}

bool UeNetConnection::applyBattleRoyaleBurnDamage(float amount, float& healthAfter, unsigned instigatorId) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!nativePlayer_ || closed_ || trainingHealth_ <= 0.f || !std::isfinite(amount) || amount <= 0.f) return false;
    if (!applyTrainingDamage(amount, false, nullptr, game::ffa::damageType(game::ffa::FatalDamageType::Burning),
                             instigatorId)) return false;
    healthAfter = trainingHealth_;
    return true;
}

bool UeNetConnection::applyBattleRoyaleBlastDamage(float amount, float& healthAfter, const FfaBlast* blast, unsigned instigatorId) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!nativePlayer_ || closed_ || trainingHealth_ <= 0.f || !std::isfinite(amount) || amount <= 0.f) return false;
    if (!applyTrainingDamage(amount, false, blast, game::ffa::damageType(game::ffa::FatalDamageType::Grenade),
                             instigatorId)) return false;
    healthAfter = trainingHealth_;
    return true;
}

bool UeNetConnection::applyBattleRoyaleVehicleImpactDamage(float amount, float& healthAfter, unsigned instigatorId) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!nativePlayer_ || closed_ || trainingHealth_ <= 0.f || !std::isfinite(amount) || amount <= 0.f) return false;
    if (!applyTrainingDamage(amount, false, nullptr, game::ffa::damageType(game::ffa::FatalDamageType::VehicleImpact),
                             instigatorId)) return false;
    healthAfter = trainingHealth_;
    return true;
}

bool UeNetConnection::applyBattleRoyaleVehicleExplosionDamage(float amount, float& healthAfter, unsigned instigatorId) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!nativePlayer_ || closed_ || trainingHealth_ <= 0.f || !std::isfinite(amount) || amount <= 0.f) return false;
    if (!applyTrainingDamage(amount, false, nullptr,
            game::ffa::damageType(game::ffa::FatalDamageType::VehicleExplosion), instigatorId)) return false;
    healthAfter = trainingHealth_;
    return true;
}

void UeNetConnection::setBattleRoyaleCanopy(bool open) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (battleRoyaleCanopyOpen_ == open) return;
    battleRoyaleCanopyOpen_ = open;
    if(open)battleRoyaleDescentRecovery_.reset();
    if (open) battleRoyaleLandingMontageFinished_ = false;
    battleRoyaleCanopyForward_ = battleRoyaleCanopyRight_ = 0.f;
    battleRoyaleCanopyStep_.reset();
    battleRoyaleCanopySteered_ = false;
}

bool UeNetConnection::battleRoyaleLandingMontageFinished() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return battleRoyaleLandingMontageFinished_;
}

bool UeNetConnection::handleBattleRoyaleCanopyInput(const Bunch& incoming, std::uint32_t component,
                                                   unsigned field, BitReader& arguments) {
    using namespace game::erangel;
    if (field == 17 || field == 19) {
        const float value = arguments.readBit() ? arguments.readFloat() : 0.f;
        if (arguments.isError() || arguments.bitsLeft() != 0 ||
            !std::isfinite(value) || std::abs(value) > 1.f) return true;
        if (field == 17) battleRoyaleCanopyForward_ = value;
        else battleRoyaleCanopyRight_ = value;
        battleRoyaleCanopySteered_ |= battleRoyaleCanopyForward_ != 0.f || battleRoyaleCanopyRight_ != 0.f;
        if (std::getenv("LITE_CPP_ERANGEL_SKYDIVE_TRACE"))
            ogbg::log::info("skydive-trace", "axis=" + std::to_string(field) + " value=" + std::to_string(value));
        return true;
    }
    if (field == 18 && std::getenv("LITE_CPP_ERANGEL_SKYDIVE_TRACE")) {
        const float heading = arguments.readBit() ? arguments.readFloat() : 0.f;
        if (!arguments.isError() && arguments.bitsLeft() == 0 && std::isfinite(heading))
            ogbg::log::info("skydive-trace", "axis=18 value=" + std::to_string(heading));
    }
    if (field != 14) return true;
    CanopyStep step;
    if (!readCanopyStep(arguments, step)) return true;
    if (battleRoyaleCanopyStep_) {
        const auto delta = static_cast<std::uint16_t>(step.number - *battleRoyaleCanopyStep_);
        if (delta < 12 || delta > 32768) return true;
    }
    battleRoyaleCanopyStep_ = step.number;
    if (std::getenv("LITE_CPP_ERANGEL_SKYDIVE_TRACE"))
        ogbg::log::info("skydive-trace", "step=" + std::to_string(step.number) +
            " xy=" + std::to_string(step.position.x) + "," + std::to_string(step.position.y) +
            " input=" + std::to_string(step.forward) + "," + std::to_string(step.right) +
            " filtered=" + std::to_string(step.currentForward) + "," + std::to_string(step.currentRight) +
            " pitch=" + std::to_string(step.currentPitch) +
            " speed=" + std::to_string(std::hypot(step.velocity[0], step.velocity[1])));
    if (!battleRoyaleCanopySteered_) return true;
    setCanopyInput(step, battleRoyaleCanopyForward_, battleRoyaleCanopyRight_);
    // Correct the acknowledged native simulation step so the owner can replay
    // newer input while preserving its position, altitude and descent speed.
    BitWriter params(560);
    writeCanopyStep(params, step);
    params.writeBit(step.number != 0);
    if (step.number) params.writeInt32(step.number);
    Bunch update;
    update.chIndex = incoming.chIndex;
    update.chType = kChTypeActor;
    return queueBunch(update, [&](BitWriter& writer) {
        BitWriter rpc(640);
        rpc.writeIntWrapped(7, 27); // Client_ReceiveServerCorrection
        rpc.writeIntPacked(static_cast<std::uint32_t>(params.numBits()));
        rpc.serializeBits(params.data(), params.numBits());
        writer.writeBit(0);
        writer.writeBit(0);
        writer.writeIntPacked(component);
        writer.writeBit(1);
        writer.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));
        writer.serializeBits(rpc.data(), rpc.numBits());
    });
}

unsigned UeNetConnection::takeBattleRoyaleActions() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto actions = battleRoyaleActions_;
    battleRoyaleActions_ = 0;
    return actions;
}

void UeNetConnection::cancelFfaLifeActions(){
    if(!syncTrainingBoostProp(-1,0,trainingBoostPropChannel_))close("boost prop retirement failed");
    equipmentAvatarStates_ = {};
    // Consumable and reload timers belong to one life, not the connection.
    // World projectiles deliberately remain alive after their owner dies.
    ffaHealthRecovery_.clear();
    trainingFirstAidPending_=false;
    trainingAutoBandage_=false;
    trainingBandageTicks_=0;
    trainingBoost_=0.f;
    trainingBoostNextTick_={};
    trainingBoostHealNextTick_={};
    trainingBoostAppliedSpeedPhase_=0;
    trainingHealingRestoreWeaponSlot_=0;
    trainingUseHasStartLocation_=false;
    trainingFiring_=false;
    trainingRestoredAmmoActor_=0;trainingRestoredSwitchSlot_=0;trainingRestoredLifeAmmo_.clear();trainingRestoredAmmoBarrier_={};
    trainingReloading_=false;
    trainingFragSkillPressed_=false;
    trainingDelayedGrenade_=0;
    trainingDelayedGrenadeActor_=0;
    trainingThrowSkillId_=-1;
    trainingThrowReleaseDue_={};
    ffaVaultNotice_.reset();
    ffaMeleeAt_={};ffaMeleeReadyAt_={};ffaMeleePresentationPending_=false;ffaMeleeAttack_=nullptr;ffaMeleeWeapon_=0;
    trainingHasReloadGraph_=false;
    trainingReloadGraph_=0;
    trainingReloadGraphTid_=0;
    trainingReloadOwnerNode_=0;
}

bool UeNetConnection::sendFfaPointDamage(int channel,float damage,int weaponId,const std::string& bone,std::uint32_t attackId,const game::ffa::ReportedImpact& impact,unsigned victimId,unsigned instigatorId,float healthAfter){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(channel<=0||channel>=kMaxChannels||bone.empty())return false;
    const auto* definition=game::training::itemDefinition(weaponId);
    if(!definition||definition->type!=1)return false;
    // Original ShootWeaponEntity.DamageType defaults: pistols use their own
    // damage class; measured AR/SMG/sniper/shotgun defaults share the rifle class.
    const bool pistol=definition->subtype==106;
    const std::string path=pistol?"/Game/BluePrints/Weapon/PlayerWeapon/Pistol/BP_PlayerPistolBulletDamageType":"/Game/BluePrints/Weapon/PlayerWeapon/RifleGun/BP_PlayerRifleBulletDamageType";
    const char* typeName=pistol?"BP_PlayerPistolBulletDamageType_C":"BP_PlayerRifleBulletDamageType_C";
    const auto package=objectIds_.named(0,path,false),damageType=objectIds_.named(package,typeName,false);
    const auto victim=ffaPawnGuid(victimId),instigator=ffaPawnGuid(instigatorId);
    const auto mesh=objectIds_.named(victim,"CharacterMesh0",true);
    if(!package||!damageType||!victim||!mesh)return false;
    game::ffa::DamageHit hit;hit.actor=victim;hit.component=mesh;hit.bone=bone;hit.separateLocation=true;
    for(int i=0;i<3;++i){hit.point[i]=impact.point[i];hit.location[i]=impact.location[i];hit.normal[i]=impact.normal[i];hit.traceStart[i]=impact.origin[i];}
    const bool head=bone=="Head"||bone=="neck_01";
    const auto args=game::ffa::pointDamage(damage,attackId,damageType,instigator,healthAfter,hit,impact.direction,head);
    if(!args)return false;
    Bunch exp;exp.chIndex=channel;exp.chType=kChTypeActor;exp.reliable=true;exp.hasPackageMapExports=true;
    if(!queueBunch(exp,[&](BitWriter&w){w.writeBit(0);w.writeUInt32(2);w.writeIntPacked(damageType);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(path);w.writeUInt32(0);w.writeString(typeName);w.writeUInt32(0);w.writeIntPacked(mesh);w.writeUInt8(7);w.writeIntPacked(victim);w.writeUInt8(0);w.writeString("CharacterMesh0");w.writeUInt32(3360587748u);}))return false;
    Bunch event;event.chIndex=channel;event.chType=kChTypeActor;event.reliable=true;
    return queueBunch(event,[&](BitWriter&w){BitWriter rpc(2304);rpc.writeIntWrapped(43,172);rpc.writeIntPacked(static_cast<std::uint32_t>(args->numBits()));rpc.serializeBits(args->data(),args->numBits());game::weapon::content(w,rpc,false);});
}

bool UeNetConnection::applyFfaDamageProbe(int weaponId,const std::string& bone,float distance,float& healthAfter,float* damageOut,const game::ffa::ReportedImpact* impact,std::uint32_t attackId,const game::ffa::MeleeAttack* melee,unsigned instigatorId,bool* armorBroken,const watch::ShotLink* watchLink){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_FFA_DAMAGE_PROBE")||!nativePlayer_||closed_||!std::isfinite(distance)||distance<0.f)return false;
    if(std::getenv("LITE_CPP_PERIVERKA_CONTINUOUS")&&!ffaEnvironmentDamageAllowed_)return false;
    if(melee&&(weaponId!=melee->item||impact))return false;
    if(!trainingHealthInitialized_){trainingHealth_=100.f;trainingHealthInitialized_=true;}
    if(trainingHealth_<=0.f)return false;
    const bool head=bone=="Head"||bone=="neck_01";
    const bool torso=bone=="spine_02"||bone=="spine_03"||bone=="clavicle_r"||bone=="clavicle_l";
    const int subtype=head?502:torso?503:0;
    int armorId=0;std::uint16_t armorIndex=0;float durability=0.f;
    if(subtype){
        const auto slot=trainingEquipmentSlots_.find(subtype);
        if(slot!=trainingEquipmentSlots_.end()){
            const auto item=trainingUniqueItems_.find(slot->second);const auto value=trainingEquipmentDurability_.find(slot->second);
            if(item==trainingUniqueItems_.end()||value==trainingEquipmentDurability_.end())return false;
            armorIndex=slot->second;armorId=item->second;durability=value->second;
        }
    }
    const auto result=melee?game::ffa::meleeDamage(melee->damage,head,armorId,durability):game::ffa::weaponDamage(weaponId,bone,distance,armorId,durability);
    if(!result)return false;
    const float next=(std::max)(0.f,trainingHealth_-result->healthDamage);
    if (next <= 0.f) {
        if (!queueFfaDeathWeaponHolster()) return false;
        detachBattleRoyaleVehicleForDeath();
    }
    if(armorId&&result->durabilityAfter!=durability){
        game::inventory::Item item;item.additionalData.push_back({"RemainingDuability",result->durabilityAfter,""});
        BitWriter delta(512);game::inventory::delta(delta,trainingInventoryLength_,{{armorIndex,item,1}});
        if(delta.isError())return false;
        Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
        if(!queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());}))return false;
    }
    Bunch pawn;pawn.chIndex=trainingPawnChannel_;pawn.chType=kChTypeActor;pawn.reliable=true;
    if(!queueBunch(pawn,[&](BitWriter&w){BitWriter props(128);props.writeBit(0);props.writeIntPacked(72);props.writeFloat(next);
        if(next<=0.f&&std::getenv("LITE_CPP_TEST_FFA_DEATH_STATUS")){props.writeIntPacked(74);props.writeIntWrapped(2,4);}
        props.writeIntPacked(0);game::weapon::content(w,props,true);})){close("experimental FFA health replication failed");return false;}
    const bool nativePoint=impact&&std::getenv("LITE_CPP_TEST_FFA_POINT_CONTEXT");
    if(nativePoint&&!sendFfaPointDamage(trainingPawnChannel_,result->healthDamage,weaponId,bone,attackId,*impact,0,instigatorId,next)){close("native FFA point context failed");return false;}
    if(next<=0.f&&!nativePoint&&std::getenv("LITE_CPP_TEST_FFA_DEATH_MULTICAST")){
        // Probe the stock client's point-damage multicast with an empty hit
        // context. This is not a complete death event or a production path.
        Bunch death;death.chIndex=trainingPawnChannel_;death.chType=kChTypeActor;death.reliable=true;
        if(!queueBunch(death,[&](BitWriter&w){BitWriter args(128);args.writeBit(1);args.writeFloat(result->healthDamage);
            args.writeBit(0);args.writeBit(0);args.writeBit(0);args.writeBit(1);args.writeBit(head?1:0);
            BitWriter rpc(192);rpc.writeIntWrapped(melee?42:43,172);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());game::weapon::content(w,rpc,false);
        })){close("experimental FFA damage multicast failed");return false;}
    }
    if(armorId)trainingEquipmentDurability_[armorIndex]=result->durabilityAfter;
    if(next<trainingHealth_&&std::getenv("LITE_CPP_TEST_PERIVERKA_FFA"))
        ffaHealthRecovery_.onDamage(next,std::chrono::steady_clock::now());
    watch::emit("damage",watch::Fields().integer("id",watchPlayerId_).integer("attacker",instigatorId)
        .integer("attack",attackId).num("weapon",weaponId).str("bone",bone).num("distance",distance)
        .num("before",trainingHealth_).num("after",next).num("amount",result->healthDamage)
        .num("armor",armorId).num("durability_before",durability).num("durability_after",result->durabilityAfter)
        .str("source","server_damage").link(watchLink?*watchLink:watch::ShotLink{}));
    trainingHealth_=next;healthAfter=next;if(damageOut)*damageOut=result->healthDamage;
    if(next<=0.f){
        cancelFfaLifeActions();
        if(!enterFfaDeathView())ogbg::log::warn("ffa-probe","death camera update failed");
    }
    if(!flush())return false;
    if(armorBroken)*armorBroken=armorId&&durability>0.f&&result->durabilityAfter<=0.f;
    ogbg::log::info("ffa-probe","experimental damage="+std::to_string(result->healthDamage)+" health="+std::to_string(next)+" armor="+std::to_string(armorId)+" durability="+std::to_string(result->durabilityAfter));
    return true;
}

const game::ffa::MeleeAttack* UeNetConnection::takeFfaMeleePresentation(){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const bool show=ffaMeleePresentationPending_&&!closed_&&ffaEnvironmentDamageAllowed_&&trainingHealth_>0.f;
    ffaMeleePresentationPending_=false;
    return show?ffaMeleeAttack_:nullptr;
}

const game::ffa::MeleeAttack* UeNetConnection::takeFfaMeleeStrike(float (&position)[3],std::uint32_t& view){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto now=std::chrono::steady_clock::now();
    if(ffaMeleeAt_==std::chrono::steady_clock::time_point{}||now<ffaMeleeAt_)return nullptr;
    const bool fresh=now-ffaMeleeAt_<std::chrono::milliseconds(250);
    ffaMeleeAt_={};
    if(!fresh||closed_||!ffaEnvironmentDamageAllowed_||trainingHealth_<=0.f||
       !periverkaPositionResolved_||(remoteMotion_.mode!=1&&remoteMotion_.mode!=3)||trainingActiveGrenade_||trainingFirstAidPending_||
       heldWeaponActor()!=ffaMeleeWeapon_)return nullptr;
    std::copy_n(trainingClientLocation_,3,position);
    view=trainingClientView_;
    return ffaMeleeAttack_;
}

bool UeNetConnection::testTrainingDamage(float amount){
    if(!std::getenv("LITE_CPP_TEST_DAMAGE_FIXTURE"))return false;
    return applyTrainingDamage(amount);
}

bool UeNetConnection::testTrainingCapsule(float radius,float halfHeight){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_DAMAGE_FIXTURE")||!std::isfinite(radius)||!std::isfinite(halfHeight)||radius<=0||halfHeight<radius||halfHeight>=1000)return false;
    trainingTestCapsuleRadius_=radius;trainingTestCapsuleHalfHeight_=halfHeight;trainingTestCapsuleOverride_=true;
    ogbg::log::info("throw-trace","experimental player capsule radius="+std::to_string(radius)+" halfheight="+std::to_string(halfHeight));return true;
}

game::training::collision::SphereTriangleHit UeNetConnection::testTrainingSceneSweep(game::training::collision::Vec3 a,game::training::collision::Vec3 b,float radius,bool visibility) const{
    const char* source = nullptr;
    const auto best = game::training::collision::sweepScene(a, b, radius, visibility, trainingFragTestTerrain_,
        trainingFragTestPartialWorld_ ? &trainingFragTestTriangles_ : nullptr,
        trainingFragTestPartialWorld_ ? &trainingFragTestCapsules_ : nullptr,
        trainingFragTestPartialWorld_ && trainingFragTestComplexLoaded_ ? &trainingFragTestComplex_ : nullptr,
        &source);
    if(best.hit&&std::getenv("LITE_CPP_TEST_GRENADE_COLLISION_TRACE"))ogbg::log::info("throw-trace","experimental grenade sim collision source="+std::string(source)+" visibility="+std::to_string(visibility)+" fraction="+std::to_string(best.fraction)+" start="+std::to_string(a.x)+","+std::to_string(a.y)+","+std::to_string(a.z)+" normal="+std::to_string(best.normal.x)+","+std::to_string(best.normal.y)+","+std::to_string(best.normal.z));
    return best;
}

bool UeNetConnection::placeBattleRoyaleMolotovImpact(int channel,game::training::collision::Vec3 position){
    const float location[]{position.x,position.y,position.z};
    BitWriter movement(256);
    // BP_Grenade_Burn uses whole-centimetre vectors and byte rotators.
    if(!game::training::repMovementAtRest(movement,location,0,0,0,game::erangel::kMapWidth))return false;
    Bunch update;update.chIndex=channel;update.chType=kChTypeActor;update.reliable=true;
    return queueBunch(update,[&](BitWriter& w){
        BitWriter props(384);props.writeBit(0);
        props.writeIntPacked(9);props.writeBit(1);
        props.writeIntPacked(14);props.serializeBits(movement.data(),movement.numBits());
        // UAEProjectile::IsServerAlreadyExplodedCpp runs the stock contact-to-floor step.
        props.writeIntPacked(16);props.writeBit(1);
        props.writeIntPacked(0);game::weapon::content(w,props,true);
    });
}

game::training::collision::Vec3 UeNetConnection::trainingDropLocation(bool inFront) {
    using game::training::collision::Vec3;
    const bool erangel=static_cast<bool>(battleRoyaleThrowableSweep_);
    const float groundClearance=erangel?1.5f:5.f;
    const Vec3 feet{trainingClientLocation_[0],trainingClientLocation_[1],
                    trainingClientLocation_[2]-trainingTestCapsuleHalfHeight_};
    const Vec3 fallback{feet.x,feet.y,feet.z+groundClearance};
    if(!erangel && !trainingFragTestPartialWorld_){
        const auto* terrain=std::getenv("LITE_CPP_TEST_GRENADE_SIM_TERRAIN");
        if(!loadTrainingCollisionFixtures(terrain)||!trainingFragTestPartialWorld_)return fallback;
    }
    const auto sweep=[&](Vec3 from,Vec3 to,float radius){
        return erangel?battleRoyaleThrowableSweep_(from,to,radius):testTrainingSceneSweep(from,to,radius,true);
    };
    const auto surface=[&](float x,float y)->std::optional<Vec3>{
        const Vec3 top{x,y,feet.z+28.f};
        const Vec3 bottom{x,y,feet.z-65.f};
        const auto hit=sweep(top,bottom,0.f);
        if(!hit.hit||hit.startsOverlapping||hit.normal.z<0.55f)return std::nullopt;
        return Vec3{x,y,top.z+static_cast<float>(hit.fraction)*(bottom.z-top.z)+groundClearance};
    };
    if(inFront){
        constexpr float turn=1.57079632679f;
        const auto yaw=static_cast<float>(trainingClientView_>>16)*(4.f*turn/65536.f);
        const Vec3 start{feet.x,feet.y,feet.z+24.f};
        for(const auto angle:{yaw,yaw+turn,yaw-turn,yaw+2.f*turn}){
            const float x=feet.x+85.f*std::cos(angle),y=feet.y+85.f*std::sin(angle);
            if(sweep(start,{x,y,start.z},16.f).hit)continue;
            if(auto position=surface(x,y))return *position;
        }
    }
    return surface(feet.x,feet.y).value_or(fallback);
}

bool UeNetConnection::testTrainingLook(float pitch,float yaw,bool reliable,bool observerFollowOnly) {
    // Ordinary Controller::ClientSetRotation RPC, on the original client protocol.
    // Host reflection: Actor 10 fields, Controller index 1; PC hierarchy 268 fields.
    // The bootstrap also contains field 11 with a compressed-rotation RPC.
    Bunch update;update.chIndex=2;update.chType=kChTypeActor;update.reliable=reliable;
    update.observerFollowOnly = observerFollowOnly;
    const auto compress=[](float value){return static_cast<unsigned>(std::lround(value*65536.f/360.f))&65535u;};
    return queueBunch(update,[pitch,yaw,compress](BitWriter&w){
        BitWriter params(64);params.writeBit(1); // NewRotation present
        params.writeBit(1);params.writeIntWrapped(compress(pitch),65536);
        params.writeBit(1);params.writeIntWrapped(compress(yaw),65536);
        params.writeBit(0); // roll zero
        params.writeBit(0); // bool bResetCamera (bool properties have no Send bit)
        BitWriter rpc(128);rpc.writeIntWrapped(11,268);rpc.writeIntPacked(static_cast<std::uint32_t>(params.numBits()));rpc.serializeBits(params.data(),params.numBits());
        w.writeBit(0);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));w.serializeBits(rpc.data(),rpc.numBits());
    });
}

bool UeNetConnection::sendPeriverkaFightStart(){
    if(!trainingHasClientMove_||!playerObjects_.movement)return false;
    if (game::bodie::enabled() && !periverkaTestMovePending_) {
        if (!ffaReadyLoadout_) rememberFfaReadyLoadout();
        periverkaInitialFightSpawnSent_=true;
        ogbg::log::info("bodie", "fight started at current player position");
        return true;
    }
    auto spawn=game::ffa::kPeriverkaSpawns[15];
    const bool fixtureMove=periverkaTestMovePending_;
    std::size_t spawnIndex=15;
    if(periverkaTestMovePending_){
        spawn={periverkaTestPosition_[0],periverkaTestPosition_[1],periverkaTestPosition_[2]};periverkaTestMovePending_=false;
    }else if(!game::bodie::enabled()&&std::getenv("LITE_CPP_TEST_FFA_PAIR_START")&&!periverkaInitialFightSpawnSent_){
        // Use adjacent original-map starts for a two-client visibility probe.
        static std::mutex pairMutex;
        static unsigned pairCount=0;
        std::lock_guard<std::mutex> lock(pairMutex);
        spawnIndex=(pairCount++%2)==0?15:16;
        spawn=game::ffa::kPeriverkaSpawns[spawnIndex];
    }else if(game::bodie::enabled()||std::getenv("LITE_CPP_TEST_FFA_RANDOM_SPAWN")){
        if(periverkaSpawnReservation_){
            spawnIndex=periverkaSpawnReservation_(periverkaPreviousSpawn_);
            if(spawnIndex==game::ffa::kNoPeriverkaSpawn){
                periverkaFightSpawnPending_=true;
                return true;
            }
        }else{
            if (game::bodie::enabled()) return false;
            static std::mutex spawnMutex;
            static std::mt19937 generator(std::random_device{}());
            std::lock_guard<std::mutex> lock(spawnMutex);
            spawnIndex=game::ffa::randomSpawnIndexAvoiding(generator,periverkaPreviousSpawn_);
        }
        spawn=game::bodie::arenaSpawn(spawnIndex);
    }
    // Adjust the owning client's prediction along with its position.
    const bool queued=queueTrainingMovementCorrection(trainingClientTime_,{spawn.x,spawn.y,spawn.z},1);
    if(queued&&!fixtureMove){
        if(std::getenv("LITE_CPP_PERIVERKA_CONTINUOUS")&&!ffaReadyLoadout_)rememberFfaReadyLoadout();
        periverkaInitialFightSpawnSent_=true;
        periverkaPreviousSpawn_=spawnIndex;
    }
    if(queued){if(std::getenv("LITE_CPP_TEST_MOVE_DIAGNOSTIC"))periverkaMoveTraceRemaining_=8;ogbg::log::info("ffa-probe","fight-start location sent: "+std::to_string(spawn.x)+","+std::to_string(spawn.y)+","+std::to_string(spawn.z));}
    return queued;
}

bool UeNetConnection::swapTrainingMainWeapons(){
    auto first=trainingWeapons_.extract("MainSlot1");
    auto second=trainingWeapons_.extract("MainSlot2");
    if(first.empty()&&second.empty())return true;
    if(!first.empty()){first.key()="MainSlot2";trainingWeapons_.insert(std::move(first));}
    if(!second.empty()){second.key()="MainSlot1";trainingWeapons_.insert(std::move(second));}
    if(trainingPreviousWeaponSlot_==1)trainingPreviousWeaponSlot_=2;
    else if(trainingPreviousWeaponSlot_==2)trainingPreviousWeaponSlot_=1;

    game::inventory::Item root;buildTrainingRootItem(root);
    BitWriter inventory(4096);game::inventory::delta(inventory,trainingInventoryLength_,{{0,root,2}});
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
    if(!queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(inventory.numBits()));w.serializeBits(inventory.data(),inventory.numBits());}))return false;
    Bunch reply;reply.chIndex=2;reply.chType=kChTypeActor;reply.reliable=true;
    if(!queueBunch(reply,[&](BitWriter&w){BitWriter rpc(32);rpc.writeIntWrapped(177,268);rpc.writeIntPacked(0);w.writeBit(0);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));w.serializeBits(rpc.data(),rpc.numBits());}))return false;
    const auto mesh=objectIds_.named(playerObjects_.pawn,"CharacterMesh0",true);if(!mesh)return false;
    for(const auto& entry:trainingWeapons_){
        if(entry.first!="MainSlot1"&&entry.first!="MainSlot2")continue;
        const bool active=!trainingWeaponHolstered_&&!trainingActiveGrenade_&&entry.second.actor==trainingWeaponGuid_;
        const char* socket=active?"WeaponSocket":entry.first=="MainSlot1"?"MainWeaponBackSocketR":"MainWeaponBackSocketL";
        Bunch attach;attach.chIndex=entry.second.channel;attach.chType=kChTypeActor;attach.reliable=true;
        if(!queueBunch(attach,[&](BitWriter&w){BitWriter body(256);game::weapon::attachment(body,mesh,playerObjects_.pawn,socket);game::weapon::content(w,body,true);}))return false;
    }
    ogbg::log::info("inventory","main weapon slots swapped");return flush();
}

bool UeNetConnection::switchTrainingWeapon(unsigned slot,bool animation,bool force){
    const char* names[]={"","MainSlot1","MainSlot2","SubSlot","MeleeSlot","GrenadeSlot"};
    if(slot>5)return false;
    TrainingWeapon* chosen=(slot>=1&&slot<=4&&trainingWeapons_.count(names[slot]))?&trainingWeapons_.at(names[slot]):nullptr;
    if(slot>=1&&slot<=4&&!chosen)return false;
    if(slot==5){
        if(std::getenv("LITE_CPP_TEST_THROWABLE_TRACE"))ogbg::log::info("throw-trace","grenade request source=weapon-slot5");
        std::vector<int> owned;
        for(const auto& s:trainingExtraStacks_)if(s.first>=602001&&s.first<=602004&&s.second.count>0)owned.push_back(s.first);
        if(owned.empty())return false;
        std::sort(owned.begin(),owned.end());
        int id=owned.front();
        if(trainingActiveGrenade_!=0){
            for(const int candidate:owned)if(candidate>trainingActiveGrenade_){id=candidate;break;}
        }else if(trainingSelectedGrenade_!=0&&std::find(owned.begin(),owned.end(),trainingSelectedGrenade_)!=owned.end()){
            id=trainingSelectedGrenade_;
        }
        return switchTrainingGrenade(id,true);
    }
    if(!clearTrainingHeldGrenade())return false;
    if(slot>=1&&slot<=4&&chosen)trainingPreviousWeaponSlot_=static_cast<int>(slot);
    if(chosen&&!selectTrainingWeapon(chosen->actor))return false;
    trainingWeaponHolstered_=slot==0||!chosen;
    if(trainingWeaponHolstered_){
        for(auto& entry:trainingWeapons_)if(entry.second.actor==trainingWeaponGuid_){
            entry.second.magazine=trainingMagazine_;entry.second.clipId=trainingClipId_;
            break;
        }
        if(!queueTrainingStopFire()||!stopTrainingReload())return false;
    }
    for(int pass=0;pass<2;++pass){
        for(const auto& entry:trainingWeapons_){const auto& weapon=entry.second;const bool active=chosen&&weapon.actor==chosen->actor;if(active!=(pass==1))continue;
            const char* socket=active?"WeaponSocket":game::weapon::backAttachmentSocket(entry.first);
            const auto mesh=objectIds_.named(playerObjects_.pawn,"CharacterMesh0",true);if(!mesh)return false;
            Bunch attach;attach.chIndex=weapon.channel;attach.chType=kChTypeActor;attach.reliable=true;
            if(!queueBunch(attach,[&](BitWriter&w){BitWriter body(256);game::weapon::attachment(body,mesh,playerObjects_.pawn,socket);game::weapon::content(w,body,true);}))return false;
            Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
            auto item=game::inventory::trainingItem(*game::training::itemDefinition(weapon.itemId),weapon.instance,1);item.id.avatar=weapon.avatarId;item.equipped=active;item.unique=true;
            if(!queueBunch(bag,[&](BitWriter&w){BitWriter delta(2048);game::inventory::delta(delta,trainingInventoryLength_,{{weapon.index,item,4}});w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());}))return false;
        }
        if(pass==0&&!flush())return false;
    }
    if(chosen){if(!sendTrainingWeaponCombatState(*chosen)||!sendTrainingMagazine())return false;}
    if(!queueTrainingWeaponSwitch(slot,animation,force||chosen!=nullptr))return false;
    ogbg::log::info("weapon","switch slot="+std::to_string(slot)+" active="+std::to_string(chosen?chosen->actor:0));return flush();
}

bool UeNetConnection::queueTrainingWeaponSwitch(unsigned slot,bool animation,bool force){
    Bunch reply;reply.chIndex=trainingPawnChannel_;reply.chType=kChTypeActor;reply.reliable=true;
    return queueBunch(reply,[&](BitWriter& w){
        BitWriter args(40);
        args.writeBit(slot!=0);
        if(slot)args.writeIntWrapped(slot,8);
        args.writeBit(animation);
        args.writeBit(force);
        BitWriter rpc(64);
        rpc.writeIntWrapped(115,172); // STExtraBaseCharacter.RPC_Client_SwitchWeapon
        rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));
        rpc.serializeBits(args.data(),args.numBits());
        game::weapon::content(w,rpc,false);
    });
}

bool UeNetConnection::queueTrainingStopFire(){
    if (!trainingFiring_) return true;
    if (trainingWeaponGuid_ && trainingWeaponChannel_ && !sendTrainingMagazine()) return false;
    trainingFiring_ = false;
    return true;
}

bool UeNetConnection::queueFfaDeathWeaponHolster(){
    // The scope widget outlives this pawn. Holster on the old pawn before death
    // so the stock client broadcasts aim exit and hides its zeroing distance.
    // Keep the recorded active slot and weapon data for respawn and death loot.
    return queueTrainingStopFire() &&
        (trainingWeaponHolstered_||!trainingWeaponGuid_||queueTrainingWeaponSwitch(0,false,true));
}

bool UeNetConnection::selectTrainingWeapon(std::uint32_t actor){
    TrainingWeapon* selected=nullptr;
    for(auto& entry:trainingWeapons_)if(entry.second.actor==actor){selected=&entry.second;break;}
    if(!selected)return false;
    if(trainingWeaponGuid_==actor)return true;
    if(!queueTrainingStopFire()||!stopTrainingReload())return false;
    for(auto& entry:trainingWeapons_)if(entry.second.actor==trainingWeaponGuid_){
        entry.second.magazine=trainingMagazine_;entry.second.clipId=trainingClipId_;
        break;
    }
    trainingWeaponGuid_=selected->actor;trainingWeaponItemId_=selected->itemId;trainingWeaponChannel_=selected->channel;
    trainingWeaponIndex_=selected->index;trainingWeaponInstance_=selected->instance;
    trainingMagazine_=selected->magazine;trainingClipId_=selected->clipId;
    trainingFiring_=false;trainingHasReloadGraph_=false;trainingWeaponHolstered_=false;
    return true;
}

int UeNetConnection::trainingWeaponCapacity() const{
    for(const auto& entry:trainingWeapons_)if(entry.second.actor==trainingWeaponGuid_)return trainingWeaponCapacity(entry.second);
    const auto* weapon=game::training::rifle(trainingWeaponItemId_);
    return weapon?weapon->capacity:0;
}

std::string UeNetConnection::primaryPickupSlot(const std::string& requestedSlot) const {
    if(!requestedSlot.empty())return requestedSlot;
    const auto first=trainingWeapons_.find("MainSlot1");
    if(first==trainingWeapons_.end())return "MainSlot1";
    const auto second=trainingWeapons_.find("MainSlot2");
    if(second==trainingWeapons_.end()||second->second.actor==trainingWeaponGuid_)return "MainSlot2";
    return "MainSlot1";
}

bool UeNetConnection::grantTrainingWeapon(std::uint32_t target,const std::string& requestedSlot,bool loadMagazine,
                                          bool keepHeldWeapon) {
    if(trainingRestoredAmmoActor_)return false;
    const auto found=trainingPickupItems_.find(target);if(found==trainingPickupItems_.end())return false;
    const auto* rifle=game::training::rifle(found->second);
    const auto* definition=game::training::itemDefinition(found->second);
    if(!rifle||!definition||!game::training::pickupEnabled(rifle))return false;
    const char* fixedSlot=definition->subtype==106?"SubSlot":definition->subtype==108?"MeleeSlot":nullptr;
    const auto slot=fixedSlot&&requestedSlot.empty() ? std::string(fixedSlot) : primaryPickupSlot(requestedSlot);
    if(fixedSlot?slot!=fixedSlot:(slot!="MainSlot1"&&slot!="MainSlot2"))return false;
    auto previous=trainingWeapons_.find(slot);
    const auto replacementAttachments=previous==trainingWeapons_.end()
        ? std::map<int,TrainingWeapon::Attachment>{} : previous->second.attachments;
    const bool swapping=!fixedSlot&&previous!=trainingWeapons_.end();
    if(swapping&&keepHeldWeapon&&requestedSlot.empty())return false;
    const auto swapIndex=swapping?previous->second.index:std::uint16_t{};
    if(trainingNextWeaponChannel_>=kMaxChannels)return false;
    if(swapping&&(!spawnTrainingGroundWeapon(previous->second.instance,previous->second.itemId,false)))return false;
    if(swapping)previous=trainingWeapons_.end();
    const bool replacing=previous!=trainingWeapons_.end();
    const bool first=!trainingWeaponAllocated_;
    const bool equipNow = swapping || replacing || !trainingWeaponGuid_ || trainingWeaponHolstered_ ||
                          (!keepHeldWeapon && !trainingReloading_ && !trainingFiring_);
    if(!first&&!replacing&&!swapping&&trainingNextAmmoIndex_>=256)return false;
    if(replacing){
        if(!selectTrainingWeapon(previous->second.actor))return false;
        while(!previous->second.attachments.empty()){const auto fitting=previous->second.attachments.begin()->second;if(!removeTrainingAttachment(fitting.instance,fitting.itemId))return false;}
    }else if(equipNow && trainingWeaponGuid_ && !switchTrainingWeapon(0,false,true))return false;
    const auto index=swapping?swapIndex:replacing?previous->second.index:first?std::uint16_t(1):trainingNextAmmoIndex_;
    const auto package=objectIds_.named(0,rifle->package,false);
    const auto archetype=objectIds_.named(package,rifle->archetype,false);
    const auto actor=objectIds_.named(0,std::string(rifle->actor)+"_"+std::to_string(++trainingWeaponOperation_),true);
    const auto mesh=objectIds_.named(playerObjects_.pawn,"CharacterMesh0",true);
    if(!package||!archetype||!actor||!mesh)return false;
    const auto instance=first?std::uint64_t(1001):(std::uint64_t(1)<<32)|actor;
    const auto classChecksum=std::getenv("LITE_CPP_TEST_ZERO_WEAPON_CHECKSUM")?0u:rifle->checksum;
    const int channel=first?9000:trainingNextWeaponChannel_++;
    Bunch exp;exp.chIndex=2;exp.chType=kChTypeActor;exp.reliable=true;exp.hasPackageMapExports=true;
    if(!queueBunch(exp,[=](BitWriter&w){
        w.writeBit(0);w.writeUInt32(2);
        w.writeIntPacked(archetype);w.writeUInt8(5);
        w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);
        w.writeString(rifle->package);w.writeUInt32(0);
        w.writeString(rifle->archetype);w.writeUInt32(classChecksum);
        w.writeIntPacked(mesh);w.writeUInt8(7);w.writeIntPacked(playerObjects_.pawn);w.writeUInt8(6);
        w.writeString("CharacterMesh0");w.writeUInt32(3360587748u);
    }))return false;
    game::weapon::State state;state.actor=actor;state.archetype=archetype;state.pawn=playerObjects_.pawn;state.mesh=mesh;
    auto gun=rifle->itemId==101004?game::inventory::m416(instance):game::inventory::trainingItem(*definition,instance,1);gun.id.avatar=matchWeaponSkin(rifle->itemId);
    gun.unique=true;gun.equipped=equipNow;state.id=gun.id;state.playerName="CppUnmodified";state.slot=slot;
    state.magazineCapacity=rifle->capacity;state.fireModes=rifle->fireModes>=0?rifle->fireModes:game::training::defaultFireModes(rifle->itemId);state.fireMode=game::training::initialFireMode(state.fireModes);state.shootWeapon=rifle->ammoId!=0;state.operation=trainingWeaponOperation_;
    const auto pickupState=ffaWeaponPickupState_.find(target);
    const bool transferred=pickupState!=ffaWeaponPickupState_.end()&&rifle->ammoId;
    const bool loadedPickup=loadMagazine&&rifle->ammoId&&std::getenv("LITE_CPP_TEST_RESTORE_SWITCH_ACK");
    const bool deferSwitch=transferred||loadedPickup;
    state.heldAttachment=equipNow;
    state.autoUse=equipNow&&!loadedPickup;
    if(pickupState!=ffaWeaponPickupState_.end()){
        // A saved non-default mode is applied with the acknowledged switch.
        state.autoUse=state.autoUse&&(!transferred||state.fireMode==pickupState->second.second);
        state.fireMode=pickupState->second.second;
    }
    Bunch open;open.chIndex=channel;open.chType=kChTypeActor;open.reliable=true;open.open=true;open.hasMustBeMappedGuids=true;
    if(!queueBunch(open,[&](BitWriter&w){game::inventory::u16(w,1);w.writeIntPacked(archetype);game::weapon::initial(w,state);}))return false;
    Bunch properties;properties.chIndex=channel;properties.chType=kChTypeActor;properties.reliable=true;
    if(!queueBunch(properties,[&](BitWriter&w){BitWriter body(4096);game::weapon::properties(body,state);game::weapon::content(w,body,true);game::weapon::initialAttachments(w,state.id.specific,state.id.instance);}))return false;
    game::inventory::ItemId parent;parent.instance=playerObjects_.inventoryInstance;parent.type=1073741825;parent.specific=1;
    gun.associationCount=1;gun.associations.push_back({0,"Parent",parent,0});
    game::inventory::Item owner;buildTrainingRootItem(owner,slot,&gun.id);
    std::vector<game::inventory::Update> items={{0,owner,2},{index,gun,0x7ffffe}};
    if(first&&trainingAmmoReserve_>0)items.push_back({2,game::inventory::ammo556(1002,trainingAmmoReserve_),0x7ffffe});
    std::sort(items.begin(),items.end(),[](const auto&a,const auto&b){return a.index<b.index;});
    const auto length=(std::max)(trainingInventoryLength_,static_cast<std::uint16_t>(first&&trainingAmmoReserve_>0?3:index+1));
    BitWriter inventory(8192);game::inventory::delta(inventory,length,items);
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;bag.hasMustBeMappedGuids=true;
    if(!queueBunch(bag,[&](BitWriter&w){game::inventory::u16(w,1);w.writeIntPacked(playerObjects_.backpackClass);w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(0);w.writeIntPacked(playerObjects_.backpackClass);w.writeIntPacked(static_cast<std::uint32_t>(inventory.numBits()));w.serializeBits(inventory.data(),inventory.numBits());}))return false;
    if(rifle->stateModulus&&!queueBunch(properties,[&](BitWriter&w){for(auto value:{1u,5u,2u})game::weapon::freshState(w,value,rifle->stateModulus);}))return false;
    if(replacing){
        Bunch retired;retired.chIndex=previous->second.channel;retired.chType=kChTypeActor;retired.reliable=true;retired.close=true;
        if(!queueBunch(retired,[](BitWriter&){}))return false;
        if(trainingWeaponGuid_==previous->second.actor)trainingWeaponGuid_=0;
    }
    TrainingWeapon owned;owned.actor=actor;owned.itemId=rifle->itemId;owned.avatarId=gun.id.avatar;owned.channel=channel;owned.index=index;owned.instance=instance;
    owned.fireMode=state.fireMode;
    if(pickupState!=ffaWeaponPickupState_.end())owned.magazine=pickupState->second.first;
    else if(loadMagazine&&rifle->ammoId)owned.magazine=rifle->capacity;
    trainingWeapons_[slot]=owned;trainingInventoryLength_=length;trainingWeaponAllocated_=true;trainingAmmoIndex_=2;if(!first&&!replacing&&!swapping)++trainingNextAmmoIndex_;
    if(equipNow){
        trainingWeaponHolstered_=false;
        if(!selectTrainingWeapon(actor))return false;
    }
    if(!transferTrainingReplacementAttachments(replacementAttachments,actor))return false;
    const unsigned switchSlot=equipNow ? (slot=="MainSlot1"?1:slot=="MainSlot2"?2:slot=="SubSlot"?3:4) : 0;
    if((!loadedPickup&&!queueTrainingMagazine(owned.channel,owned.magazine,owned.clipId))||
       (!deferSwitch&&switchSlot&&!switchTrainingWeapon(switchSlot,true,true))||!flush())return false;
    if(deferSwitch){
        if(!snapshotReliableBarrier(trainingRestoredAmmoBarrier_)){close("shared weapon acknowledgement barrier is empty");return false;}
        trainingRestoredAmmoActor_=actor;trainingRestoredSwitchSlot_=switchSlot;
    }
    ogbg::log::info("inventory",std::string("pickup generated ")+rifle->label+" inventory and actor; target="+std::to_string(target)+" weapon="+std::to_string(actor)+" channel="+std::to_string(channel)+" slot="+slot);
    return true;
}

bool UeNetConnection::equipTrainingGrenade(std::uint64_t instance,int itemId){
    if(!std::getenv("LITE_CPP_TEST_THROWABLE_EQUIP")||itemId!=602004||trainingWeaponGuid_)return false;
    const auto owned=trainingExtraStacks_.find(itemId);const auto* spec=game::training::itemDefinition(itemId);
    if(owned==trainingExtraStacks_.end()||owned->second.count<=0||!spec||instance!=1003+owned->second.index)return false;
    const auto package=objectIds_.named(0,"/Game/Arts_PlayerBluePrints/Weapon/Grenade/Grenade_Shoulei/BP_Grenade_Shoulei_Weapon",false);
    const auto archetype=objectIds_.named(package,"Default__BP_Grenade_Shoulei_Weapon_C",false);
    const auto actor=objectIds_.named(0,"Training_Grenade_1001",true);const auto mesh=objectIds_.named(playerObjects_.pawn,"CharacterMesh0",true);
    if(!package||!archetype||!actor||!mesh)return false;
    Bunch exp;exp.chIndex=2;exp.chType=kChTypeActor;exp.reliable=true;exp.hasPackageMapExports=true;
    if(!queueBunch(exp,[&](BitWriter&w){w.writeBit(0);w.writeUInt32(2);w.writeIntPacked(archetype);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString("/Game/Arts_PlayerBluePrints/Weapon/Grenade/Grenade_Shoulei/BP_Grenade_Shoulei_Weapon");w.writeUInt32(0);w.writeString("Default__BP_Grenade_Shoulei_Weapon_C");w.writeUInt32(0);w.writeIntPacked(mesh);w.writeUInt8(7);w.writeIntPacked(playerObjects_.pawn);w.writeUInt8(6);w.writeString("CharacterMesh0");w.writeUInt32(3360587748u);}))return false;
    game::weapon::State state;state.actor=actor;state.archetype=archetype;state.pawn=playerObjects_.pawn;state.mesh=mesh;state.id.instance=instance;state.id.type=6;state.id.specific=itemId;state.playerName="CppUnmodified";
    constexpr int channel=9001;Bunch open;open.chIndex=channel;open.chType=kChTypeActor;open.reliable=true;open.open=true;open.hasMustBeMappedGuids=true;
    if(!queueBunch(open,[&](BitWriter&w){game::inventory::u16(w,1);w.writeIntPacked(archetype);game::weapon::initial(w,state);}))return false;
    Bunch props;props.chIndex=channel;props.chType=kChTypeActor;props.reliable=true;
    const bool specificSlot=std::getenv("LITE_CPP_TEST_THROWABLE_SPECIFIC_SLOT")!=nullptr;
    const char* grenadeSlot=specificSlot?"GrenadeSlot4":"GrenadeSlot";
    if(!queueBunch(props,[&](BitWriter&w){BitWriter data(4096);game::weapon::throwableProperties(data,state,grenadeSlot);game::weapon::content(w,data,true);}))return false;
    auto item=game::inventory::trainingItem(*spec,instance,owned->second.count);item.equipped=true;
    game::inventory::ItemId parent;parent.instance=playerObjects_.inventoryInstance;parent.type=1073741825;parent.specific=1;item.associationCount=1;item.associations.push_back({0,"Parent",parent,0});
    game::inventory::Item root;root.associationCount=specificSlot?8:7;root.associations.push_back({6,"GrenadeSlot",item.id,0});if(specificSlot)root.associations.push_back({7,"GrenadeSlot4",item.id,0});
    BitWriter inventory(4096);game::inventory::delta(inventory,trainingInventoryLength_,{{0,root,2},{owned->second.index,item,0x7ffffe}});
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
    if(!queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(inventory.numBits()));w.serializeBits(inventory.data(),inventory.numBits());}))return false;
    if(std::getenv("LITE_CPP_TEST_THROWABLE_NOTIFY")){
        // Diagnostic only: BackpackComponent's client item-operation delegate.
        // The original server invokes it after processing a use operation.
        if(!queueBunch(bag,[&](BitWriter&w){
            BitWriter args(256);args.writeBit(1);for(int field=0;field<6;++field)game::inventory::idField(args,item.id,field);
            args.writeBit(1);args.writeIntWrapped(2,4);args.writeBit(0);
            BitWriter rpc(320);rpc.writeIntWrapped(3,6);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());
            w.writeBit(0);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));w.serializeBits(rpc.data(),rpc.numBits());
        }))return false;
    }
    // Isolated diagnostic: ask the unmodified pawn to perform its own grenade
    // switch after the server has replicated the owned item and weapon actor.
    if(std::getenv("LITE_CPP_TEST_THROWABLE_SWITCH_RPC")){
        Bunch pawn;pawn.chIndex=trainingPawnChannel_;pawn.chType=kChTypeActor;pawn.reliable=true;
        if(!queueBunch(pawn,[&](BitWriter&w){BitWriter args(128);args.writeBit(1);game::inventory::name(args,grenadeSlot);BitWriter rpc(256);rpc.writeIntWrapped(113,172);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());game::weapon::content(w,rpc,false);}))return false;
    }
    if(std::getenv("LITE_CPP_TEST_THROWABLE_FRESH"))if(!queueBunch(props,[&](BitWriter&w){for(auto value:{1u,5u,2u})game::weapon::throwableFreshState(w,value);}))return false;
    trainingWeaponGuid_=actor;trainingWeaponItemId_=itemId;ogbg::log::info("inventory","experimental grenade actor queued");return flush();
}

bool UeNetConnection::grantTrainingGrenade(std::uint32_t target,int itemId,int count,bool directSlot){
    const auto* spec=game::training::itemDefinition(itemId);
    const auto pickup=trainingPickupQuantities_.find(target);
    if(!spec||spec->type!=6||itemId<602001||itemId>602004||pickup==trainingPickupQuantities_.end()||pickup->second<=0)return false;
    const int quantity=count>0?(std::min)(count,pickup->second):pickup->second;
    auto existing=trainingExtraStacks_.find(itemId);const bool fresh=existing==trainingExtraStacks_.end();
    if(fresh&&trainingNextAmmoIndex_>=256)return false;
    const int previous=fresh?0:existing->second.count;if(previous+quantity>spec->maxCount)return false;
    const auto index=fresh?trainingNextAmmoIndex_:existing->second.index;
    const auto instance=1003+index;
    const auto length=(std::max)(trainingInventoryLength_,static_cast<std::uint16_t>(index+1));
    const bool selectNow=(!trainingSelectedGrenade_||directSlot||trainingActiveGrenade_==0);
    auto item=game::inventory::trainingItem(*spec,instance,previous+quantity);item.equipped=selectNow||(trainingSelectedGrenade_==itemId);
    game::inventory::ItemId parent;parent.instance=playerObjects_.inventoryInstance;parent.type=1073741825;parent.specific=1;item.associationCount=1;item.associations.push_back({0,"Parent",parent,0});
    BitWriter inventory(2048);game::inventory::delta(inventory,length,{{index,item,0x7ffffe}});
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
    if(!queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(inventory.numBits()));w.serializeBits(inventory.data(),inventory.numBits());}))return false;
    trainingExtraStacks_[itemId]={index,previous+quantity};if(fresh)++trainingNextAmmoIndex_;trainingInventoryLength_=length;
    if(selectNow){
        if(!switchTrainingGrenade(itemId,trainingActiveGrenade_!=0||trainingWeaponGuid_==0))return false;
    }
    ogbg::log::info("inventory","grenade pickup accepted; item="+std::to_string(itemId)+" count="+std::to_string(previous+quantity));return flush();
}

void UeNetConnection::buildTrainingRootItem(game::inventory::Item& root,const std::string& overrideSlot,const game::inventory::ItemId* overrideId) const{
    const std::uint16_t base=wardrobeAssociations_;
    const auto gStack=trainingSelectedGrenade_?trainingExtraStacks_.find(trainingSelectedGrenade_):trainingExtraStacks_.end();
    const bool hasGrenade=(gStack!=trainingExtraStacks_.end()&&gStack->second.count>0);
    root.associationCount=hasGrenade?static_cast<std::uint16_t>(base+6):static_cast<std::uint16_t>(base+5);
    const std::string slots[]={"MainSlot1","MainSlot2","SubSlot","MeleeSlot"};
    for(std::uint16_t i=0;i<4;++i){
        if(slots[i]==overrideSlot){
            if(overrideId)root.associations.push_back({static_cast<std::uint16_t>(base+i),slots[i],*overrideId,0});
            else{game::inventory::ItemId empty;empty.validInstance=false;empty.validItem=false;empty.instance=0;empty.specific=0;root.associations.push_back({static_cast<std::uint16_t>(base+i),slots[i],empty,0});}
        }else if(const auto held=trainingWeapons_.find(slots[i]);held!=trainingWeapons_.end()){
            game::inventory::ItemId wid;wid.instance=held->second.instance;wid.specific=held->second.itemId;wid.avatar=held->second.avatarId;wid.avatar=held->second.avatarId;
            root.associations.push_back({static_cast<std::uint16_t>(base+i),slots[i],wid,0});
        }else{
            game::inventory::ItemId empty;empty.validInstance=false;empty.validItem=false;empty.instance=0;empty.specific=0;
            root.associations.push_back({static_cast<std::uint16_t>(base+i),slots[i],empty,0});
        }
    }
    if(hasGrenade){
        game::inventory::ItemId gid;gid.instance=1003+gStack->second.index;gid.type=6;gid.specific=trainingSelectedGrenade_;
        const char* specSlot=trainingSelectedGrenade_==602001?"GrenadeSlot1":trainingSelectedGrenade_==602002?"GrenadeSlot2":trainingSelectedGrenade_==602003?"GrenadeSlot3":"GrenadeSlot4";
        root.associations.push_back({static_cast<std::uint16_t>(base+4),"GrenadeSlot",gid,0});
        root.associations.push_back({static_cast<std::uint16_t>(base+5),specSlot,gid,0});
    }else{
        game::inventory::ItemId empty;empty.validInstance=false;empty.validItem=false;empty.instance=0;empty.type=0;empty.specific=0;
        root.associations.push_back({static_cast<std::uint16_t>(base+4),"GrenadeSlot",empty,0});
    }

}

std::int32_t UeNetConnection::allocateTrainingPickupChannel(std::int32_t exclude){
    constexpr int first=6000;
    constexpr int end=8000;
    std::array<bool,end-first> busy{};
    const auto mark=[&](int channel){if(channel>=first&&channel<end)busy[static_cast<std::size_t>(channel-first)]=true;};
    mark(exclude);
    for(const auto& entry:trainingPickupChannels_)mark(entry.second);
    for(const auto& entry:testFfaDeathBoxes_){mark(entry.second.channel);mark(entry.second.listChannel);}
    for(const auto& sent:pendingPacket_)mark(sent.bunch.chIndex);
    for(std::size_t i=0;i<sentPackets_.size();++i)if(sentPacketIds_[i]>=0)
        for(const auto& sent:sentPackets_[i])mark(sent.bunch.chIndex);
    if(trainingNextPickupChannel_<first||trainingNextPickupChannel_>=end)trainingNextPickupChannel_=first;
    for(int i=0;i<end-first;++i){
        const int channel=trainingNextPickupChannel_++;
        if(trainingNextPickupChannel_>=end)trainingNextPickupChannel_=first;
        if(!busy[static_cast<std::size_t>(channel-first)])return channel;
    }
    return 0;
}

std::int32_t UeNetConnection::allocateTrainingTransientChannel(){
    constexpr int first=9100;
    int end=kMaxChannels;
    if(std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND"))if(const char* limit=std::getenv("LITE_CPP_TEST_GRENADE_CHANNEL_LIMIT")){
        const int value=std::atoi(limit);if(value>=first+6&&value<=kMaxChannels)end=value;
    }
    std::array<bool,kMaxChannels-first> busy{};
    const auto mark=[&](int channel){if(channel>=first&&channel<kMaxChannels)busy[static_cast<std::size_t>(channel-first)]=true;};
    for(const auto& entry:trainingGrenadeChannels_)mark(entry.second);
    for(const int channel:trainingBoostPropChannels_)mark(channel);
    for(const auto& entry:trainingWeapons_)mark(entry.second.channel);
    for(const auto& entry:trainingPickupChannels_)mark(entry.second);
    for(const auto& entry:trainingDroppedWeapons_)mark(entry.second.weapon.channel);
    for(const auto& entry:replayChannelActors_)mark(entry.first);
    for(const auto& entry:replayVehicles_)mark(entry.second);
    for(const auto& entry:replayTargets_)mark(entry.second);
    for(const auto& entry:vehicleStates_)mark(entry.second.ch);
    if(trainingFragProjectile_)mark(trainingFragProjectileChannel_);
    for(const auto& entry:pendingFragProjectiles_)mark(entry.channel);
    for(const auto& entry:ffaRemoteProjectiles_)mark(entry.second.channel);
    for(const auto& sent:pendingPacket_)mark(sent.bunch.chIndex);
    for(std::size_t i=0;i<sentPackets_.size();++i)if(sentPacketIds_[i]>=0)
        for(const auto& sent:sentPackets_[i])mark(sent.bunch.chIndex);
    if(trainingNextGrenadeChannel_<first||trainingNextGrenadeChannel_>=end)trainingNextGrenadeChannel_=first;
    for(int i=0;i<end-first;++i){
        const int channel=trainingNextGrenadeChannel_++;
        if(trainingNextGrenadeChannel_>=end)trainingNextGrenadeChannel_=first;
        if(!busy[static_cast<std::size_t>(channel-first)]){
            if(std::getenv("LITE_CPP_TEST_THROWABLE_TRACE"))ogbg::log::info("throw-trace","grenade channel allocated="+std::to_string(channel));
            return channel;
        }
    }
    return 0;
}

bool UeNetConnection::switchTrainingGrenade(int itemId,bool holdInHand){
    if(holdInHand&&trainingFirstAidPending_)return false;
    const bool startHolster=holdInHand&&!trainingWeaponHolstered_&&trainingWeaponGuid_;
    const auto stack=trainingExtraStacks_.find(itemId);const auto* spec=game::training::itemDefinition(itemId);
    if(stack==trainingExtraStacks_.end()||stack->second.count<=0||!spec)return false;
    // Repeated selection RPCs must not destroy and respawn the actor while
    // its equip animation is pending. Keep the original delayed activation.
    if(holdInHand&&trainingActiveGrenade_==itemId&&
       trainingGrenadeActors_.count(itemId)&&trainingGrenadeChannels_.count(itemId))return true;
    const auto mesh=objectIds_.named(playerObjects_.pawn,"CharacterMesh0",true);if(!mesh)return false;
    const char* specificSlot=itemId==602001?"GrenadeSlot1":itemId==602002?"GrenadeSlot2":itemId==602003?"GrenadeSlot3":"GrenadeSlot4";
    // The inventory can own several types. The pawn has a single throwable
    // actor, so retire its previous actor before creating the replacement.
    if(!clearTrainingHeldGrenade()||!retireTrainingGrenadeActors())return false;
    const char* leaf=itemId==602001?"BP_Grenade_Stun_Weapon":itemId==602002?"BP_Grenade_Smoke_Weapon":itemId==602003?"BP_Grenade_Burn_Weapon":"BP_Grenade_Shoulei_Weapon";
    const char* dir=itemId==602001?"Grenade_Stun":itemId==602002?"Grenade_Smoke":itemId==602003?"Grenade_Burn":"Grenade_Shoulei";
    const std::string packageStr=std::string("/Game/Arts_PlayerBluePrints/Weapon/Grenade/")+dir+"/"+leaf;
    const std::string archetypeName=std::string("Default__")+leaf+"_C";
    const auto package=objectIds_.named(0,packageStr,false),archetype=objectIds_.named(package,archetypeName,false);
    if(!package||!archetype)return false;
    const auto channel=allocateTrainingTransientChannel();if(!channel)return false;
    const auto actor=objectIds_.named(0,std::string("Training_")+leaf+"_"+std::to_string(++trainingGrenadeActorSerial_),true);
    if(!actor)return false;
    Bunch exp;exp.chIndex=2;exp.chType=kChTypeActor;exp.reliable=true;exp.hasPackageMapExports=true;
    if(!queueBunch(exp,[&](BitWriter&w){w.writeBit(0);w.writeUInt32(2);w.writeIntPacked(archetype);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(packageStr);w.writeUInt32(0);w.writeString(archetypeName);w.writeUInt32(0);w.writeIntPacked(mesh);w.writeUInt8(7);w.writeIntPacked(playerObjects_.pawn);w.writeUInt8(6);w.writeString("CharacterMesh0");w.writeUInt32(3360587748u);}))return false;
    game::weapon::State state;state.actor=actor;state.archetype=archetype;state.pawn=playerObjects_.pawn;state.mesh=mesh;state.id.instance=1003+stack->second.index;state.id.type=6;state.id.specific=itemId;state.playerName="CppUnmodified";
    Bunch open;open.chIndex=channel;open.chType=kChTypeActor;open.reliable=true;open.open=true;open.hasMustBeMappedGuids=true;
    if(!queueBunch(open,[&](BitWriter&w){game::inventory::u16(w,1);w.writeIntPacked(archetype);game::weapon::initial(w,state);}))return false;
    Bunch props;props.chIndex=channel;props.chType=kChTypeActor;props.reliable=true;
    const bool autoUse=holdInHand&&!startHolster&&std::getenv("LITE_CPP_TEST_THROWABLE_AUTO_USE");
    if(!queueBunch(props,[&](BitWriter&w){BitWriter data(4096);game::weapon::throwableProperties(data,state,"GrenadeSlot",holdInHand,autoUse);game::weapon::content(w,data,true);}))return false;
    if(!queueBunch(props,[&](BitWriter&w){for(auto value:{1u,5u,2u})game::weapon::throwableFreshState(w,value);}))return false;
    trainingGrenadeActors_[itemId]=actor;trainingGrenadeChannels_[itemId]=channel;
    if(holdInHand){
        if(!queueTrainingStopFire()||!stopTrainingReload())return false;
        if(!trainingWeaponHolstered_){
            trainingWeaponHolstered_=true;
            for(const auto& entry:trainingWeapons_){const auto& weapon=entry.second;
                const bool main=entry.first=="MainSlot1";const bool pistol=entry.first=="SubSlot";const bool melee=entry.first=="MeleeSlot";
                const std::string socket=main?"MainWeaponBackSocketR":entry.first=="MainSlot2"?"MainWeaponBackSocketL":pistol?"SubWeaponBackSocket":melee?"MeleeWeapon":"MainWeaponBackSocketL";
                Bunch wattach;wattach.chIndex=weapon.channel;wattach.chType=kChTypeActor;wattach.reliable=true;
                if(!queueBunch(wattach,[&](BitWriter&w){BitWriter body(256);game::weapon::attachment(body,mesh,playerObjects_.pawn,socket);game::weapon::content(w,body,true);}))return false;
                Bunch wbag;wbag.chIndex=2;wbag.chType=kChTypeActor;wbag.reliable=true;
                auto witem=game::inventory::trainingItem(*game::training::itemDefinition(weapon.itemId),weapon.instance,1);witem.equipped=false;witem.unique=true;
                if(!queueBunch(wbag,[&](BitWriter&w){BitWriter delta(2048);game::inventory::delta(delta,trainingInventoryLength_,{{weapon.index,witem,4}});w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());}))return false;
            }
        }
        trainingActiveGrenade_=itemId;
    }
    trainingSelectedGrenade_=itemId;
    std::vector<game::inventory::Update> updates;
    game::inventory::Item root;buildTrainingRootItem(root);
    updates.push_back({0,root,2});
    for(const auto& s:trainingExtraStacks_)if(s.first>=602001&&s.first<=602004&&s.second.count>0){
        if(const auto* gspec=game::training::itemDefinition(s.first)){
            auto item=game::inventory::trainingItem(*gspec,1003+s.second.index,s.second.count);
            item.equipped=(s.first==itemId);
            game::inventory::ItemId parent;parent.instance=playerObjects_.inventoryInstance;parent.type=1073741825;parent.specific=1;
            item.associationCount=1;item.associations.push_back({0,"Parent",parent,0});
            updates.push_back({s.second.index,item,4});
        }
    }
    std::sort(updates.begin(),updates.end(),[](const auto&a,const auto&b){return a.index<b.index;});
    BitWriter inventory(4096);game::inventory::delta(inventory,trainingInventoryLength_,updates);
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
    if(!queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(inventory.numBits()));w.serializeBits(inventory.data(),inventory.numBits());}))return false;
    if(!flush())return false;
    if(holdInHand){
        Bunch pawn;pawn.chIndex=trainingPawnChannel_;pawn.chType=kChTypeActor;pawn.reliable=true;
        if(startHolster&&!queueBunch(pawn,[&](BitWriter&w){BitWriter args(40);args.writeBit(1);args.writeIntWrapped(5,8);args.writeBit(1);args.writeBit(1);BitWriter rpc(64);rpc.writeIntWrapped(115,172);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());game::weapon::content(w,rpc,false);}))return false;
        if(!queueBunch(pawn,[&](BitWriter&w){BitWriter args(128);args.writeBit(1);game::inventory::name(args,specificSlot);BitWriter rpc(256);rpc.writeIntWrapped(113,172);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());game::weapon::content(w,rpc,false);}))return false;
    }
    if(startHolster){trainingDelayedGrenade_=itemId;trainingDelayedGrenadeActor_=actor;trainingDelayedGrenadeDue_=std::chrono::steady_clock::now()+std::chrono::milliseconds(700);}
    ogbg::log::info("inventory","grenade switch requested; item="+std::to_string(itemId)+" hold="+std::to_string(holdInHand));return flush();
}

bool UeNetConnection::clearTrainingHeldGrenade(){
    if(!trainingActiveGrenade_)return true;
    // The inventory choice survives holstering. Retire the first-person actor;
    // a throw that has already left the hand uses a separate projectile actor.
    if(!retireTrainingGrenadeActors())return false;
    if(!sendTrainingGrenadeHoldingState(false))return false;
    if(trainingThrowSkillId_>=0&&!sendTrainingSkillState(-1,-1))return false;
    const bool released = trainingThrowReleaseDue_ != std::chrono::steady_clock::time_point{};
    trainingActiveGrenade_=0;
    trainingFragSkillPressed_=false;
    trainingThrowSkillId_=-1;
    trainingThrowReleaseDue_={};
    trainingDelayedGrenade_=0;
    trainingDelayedGrenadeActor_=0;
    return !released || refreshTrainingGrenadeRoot();
}

bool UeNetConnection::switchBackFromGrenade(){
    const char* names[]={"","MainSlot1","MainSlot2","SubSlot","MeleeSlot"};
    if(trainingPreviousWeaponSlot_>=1&&trainingPreviousWeaponSlot_<=4&&trainingWeapons_.count(names[trainingPreviousWeaponSlot_])){
        return switchTrainingWeapon(static_cast<unsigned>(trainingPreviousWeaponSlot_),true,true);
    }
    for(unsigned s=1;s<=4;++s)if(trainingWeapons_.count(names[s]))return switchTrainingWeapon(s,true,true);
    return switchTrainingWeapon(0,true,true);
}

bool UeNetConnection::consumeTrainingGrenade(int id,bool retainHeldActor){
    auto stack=trainingExtraStacks_.find(id);const auto* spec=game::training::itemDefinition(id);
    if(stack==trainingExtraStacks_.end()||stack->second.count<=0||!spec)return false;
    const int remaining=stack->second.count-1;
    game::inventory::Item item=remaining>0?game::inventory::trainingItem(*spec,1003+stack->second.index,remaining):game::inventory::Item{};
    if(remaining>0){item.equipped=(trainingSelectedGrenade_==id);game::inventory::ItemId parent;parent.instance=playerObjects_.inventoryInstance;parent.type=1073741825;parent.specific=1;item.associationCount=1;item.associations.push_back({0,"Parent",parent,0});}
    else{item.id={0,false,false,0,0,0};item.count=0;item.maxCount=0;}
    BitWriter delta(2048);game::inventory::delta(delta,trainingInventoryLength_,{{stack->second.index,item,0x7ffffe}});
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
    if(!queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());}))return false;
    if(remaining>0)stack->second.count=remaining;
    else{
        trainingExtraStacks_.erase(stack);
        if(!retainHeldActor){
            if(const auto gc=trainingGrenadeChannels_.find(id);gc!=trainingGrenadeChannels_.end()){
                Bunch closeG;closeG.chIndex=gc->second;closeG.chType=kChTypeActor;closeG.reliable=true;closeG.close=true;
                if(!queueBunch(closeG,[](BitWriter&){}))return false;trainingGrenadeChannels_.erase(gc);
            }
            trainingGrenadeActors_.erase(id);
            if(trainingSelectedGrenade_==id&&!refreshTrainingGrenadeRoot())return false;
        }
    }
    ogbg::log::info("inventory","grenade consumed; item="+std::to_string(id)+" remaining="+std::to_string(remaining));return true;
}

bool UeNetConnection::disuseTrainingGrenade(int itemId){
    const auto s=trainingExtraStacks_.find(itemId);const auto* gspec=game::training::itemDefinition(itemId);
    if(s==trainingExtraStacks_.end()||s->second.count<=0||!gspec)return false;
    if(const auto gc=trainingGrenadeChannels_.find(itemId);gc!=trainingGrenadeChannels_.end()){
        Bunch closeG;closeG.chIndex=gc->second;closeG.chType=kChTypeActor;closeG.reliable=true;closeG.close=true;
        queueBunch(closeG,[](BitWriter&){});trainingGrenadeChannels_.erase(gc);
    }
    trainingGrenadeActors_.erase(itemId);
    const bool wasActive=(trainingActiveGrenade_==itemId);
    if(trainingSelectedGrenade_==itemId)trainingSelectedGrenade_=0;
    auto item=game::inventory::trainingItem(*gspec,1003+s->second.index,s->second.count);item.equipped=false;
    game::inventory::ItemId parent;parent.instance=playerObjects_.inventoryInstance;parent.type=1073741825;parent.specific=1;
    item.associationCount=1;item.associations.push_back({0,"Parent",parent,0});
    game::inventory::Item root;buildTrainingRootItem(root);
    BitWriter rdelta(2048);game::inventory::delta(rdelta,trainingInventoryLength_,{{0,root,2},{s->second.index,item,4}});
    Bunch rbag;rbag.chIndex=2;rbag.chType=kChTypeActor;rbag.reliable=true;
    queueBunch(rbag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(rdelta.numBits()));w.serializeBits(rdelta.data(),rdelta.numBits());});
    if(wasActive)return switchBackFromGrenade();
    return flush();
}

bool UeNetConnection::refreshTrainingGrenadeRoot(){
    const auto current=trainingExtraStacks_.find(trainingSelectedGrenade_);
    if(current==trainingExtraStacks_.end()||current->second.count<=0){
        trainingSelectedGrenade_=0;
        for(const auto& s:trainingExtraStacks_)if(s.first>=602001&&s.first<=602004&&s.second.count>0){trainingSelectedGrenade_=s.first;break;}
    }
    if(trainingSelectedGrenade_)return switchTrainingGrenade(trainingSelectedGrenade_,false);
    if(!retireTrainingGrenadeActors())return false;
    game::inventory::Item root;buildTrainingRootItem(root);
    BitWriter rdelta(2048);game::inventory::delta(rdelta,trainingInventoryLength_,{{0,root,2}});
    Bunch rbag;rbag.chIndex=2;rbag.chType=kChTypeActor;rbag.reliable=true;
    return queueBunch(rbag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(rdelta.numBits()));w.serializeBits(rdelta.data(),rdelta.numBits());});
}

bool UeNetConnection::sendTrainingAmmoInventory(){
    auto item=game::inventory::ammo556(1002,trainingAmmoReserve_);
    if(!trainingAmmoReserve_){item.id={0,false,false,0,0,0};item.count=0;item.maxCount=0;}
    trainingInventoryLength_=(std::max)(trainingInventoryLength_,static_cast<std::uint16_t>(trainingAmmoIndex_+1));
    std::vector<game::inventory::Update> updates={{trainingAmmoIndex_,item,0x7ffffe}};
    BitWriter delta(2048);game::inventory::delta(delta,trainingInventoryLength_,updates);
    Bunch b;b.chIndex=2;b.chType=kChTypeActor;b.reliable=true;
    return queueBunch(b,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());});
}

bool UeNetConnection::grantTrainingExtraAmmo(std::uint32_t target,int requested){
    if(!std::getenv("LITE_CPP_TEST_AMMO"))return false;
    const auto found=trainingPickupItems_.find(target);if(found==trainingPickupItems_.end())return false;
    const auto* spec=game::inventory::ammoDefinition(found->second);if(!spec||spec->id==303001)return false;
    const int quantity=requested>0?(std::min)(requested,spec->stack):spec->stack;
    auto existing=trainingExtraStacks_.find(spec->id);
    const int previous=existing==trainingExtraStacks_.end()?0:existing->second.count;
    if(quantity>(std::numeric_limits<int>::max)()-previous)return false;
    const bool fresh=existing==trainingExtraStacks_.end();
    if(fresh&&trainingNextAmmoIndex_>=256)return false;
    const auto index=fresh?trainingNextAmmoIndex_:existing->second.index;
    const auto length=(std::max)(trainingInventoryLength_,static_cast<std::uint16_t>(index+1));
    // Include the current root associations when growing the inventory: sending
    // only a high-index ammo element disconnected the original client with a
    // populated loadout. Keep this update together with the ammo delta.
    game::inventory::Item root;buildTrainingRootItem(root);
    std::vector<game::inventory::Update> updates={{0,root,2}};
    updates.push_back({index,game::inventory::ammo(*spec,1003+index,previous+quantity),0x7ffffe});
    // An equipped throwable adds a root association. With the 7.62mm item
    // description, a complete root and ammo delta can exceed 4096 bits.
    BitWriter delta(kMaxBunchDataBits - 128);
    game::inventory::delta(delta,length,updates);
    if(delta.isError())return false;
    Bunch b;b.chIndex=2;b.chType=kChTypeActor;b.reliable=true;
    if(!queueBunch(b,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());}))return false;
    trainingExtraStacks_[spec->id]={index,previous+quantity};if(fresh)++trainingNextAmmoIndex_;trainingInventoryLength_=length;flush();
    ogbg::log::info("ammo",std::string(spec->name)+" pickup accepted; quantity="+std::to_string(quantity)+" reserve="+std::to_string(previous+quantity));return true;
}

int UeNetConnection::trainingWeaponAmmoReserve() const{
    const auto* rifle=game::training::rifle(trainingWeaponItemId_);
    if(!game::training::ammunitionEnabled(rifle))return 0;
    if(rifle->ammoId==303001)return trainingAmmoReserve_;
    const auto it=trainingExtraStacks_.find(rifle->ammoId);return it==trainingExtraStacks_.end()?0:it->second.count;
}

bool UeNetConnection::consumeTrainingWeaponAmmo(int quantity){
    if(quantity<=0||quantity>trainingWeaponAmmoReserve())return false;
    const auto* rifle=game::training::rifle(trainingWeaponItemId_);
    if(!game::training::ammunitionEnabled(rifle))return false;
    if(rifle->ammoId==303001){trainingAmmoReserve_-=quantity;if(sendTrainingAmmoInventory())return true;trainingAmmoReserve_+=quantity;return false;}
    auto it=trainingExtraStacks_.find(rifle->ammoId);const auto* spec=game::inventory::ammoDefinition(rifle->ammoId);
    if(it==trainingExtraStacks_.end()||!spec)return false;
    const int remaining=it->second.count-quantity;
    // Match the root-and-stack update used for pickup when consuming ammo:
    // occupied equipment slots also have to remain represented in the delta.
    game::inventory::Item root;buildTrainingRootItem(root);
    BitWriter delta(kMaxBunchDataBits - 128);
    game::inventory::delta(delta,trainingInventoryLength_,{{0,root,2},{it->second.index,game::inventory::ammo(*spec,1003+it->second.index,remaining),0x7ffffe}});
    if(delta.isError())return false;
    Bunch b;b.chIndex=2;b.chType=kChTypeActor;b.reliable=true;
    if(!queueBunch(b,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());}))return false;
    it->second.count=remaining;return true;
}

bool UeNetConnection::isAttachmentEquipped(std::uint16_t index) const{
    const auto instance=static_cast<std::uint64_t>(1003)+index;
    for(const auto& entry:trainingWeapons_)for(const auto& fitting:entry.second.attachments)if(fitting.second.instance==instance)return true;
    return false;
}

float UeNetConnection::trainingCarriedWeight() const{
    double weight=trainingAmmoReserve_*0.5;
    for(const auto& entry:trainingExtraStacks_){const auto* spec=game::training::itemDefinition(entry.first);if(spec&&entry.second.count>0)weight+=static_cast<double>(spec->weight)*entry.second.count;}
    for(const auto& entry:trainingUniqueItems_){if(isAttachmentEquipped(entry.first))continue;const auto* spec=game::training::itemDefinition(entry.second);if(spec&&spec->type!=5)weight+=spec->weight;}
    return static_cast<float>(weight);
}

int UeNetConnection::trainingPickupFittingCount(int itemId,int requested) const{
    const auto* definition=game::training::itemDefinition(itemId);
    if(!std::getenv("LITE_CPP_TEST_CAPACITY_ENFORCE")||!definition||(definition->type!=2&&definition->type!=3&&definition->type!=6))return requested;
    float capacity=trainingBackpackCapacity_;
    if(const char* limit=std::getenv("LITE_CPP_TEST_CAPACITY_LIMIT")){char* end=nullptr;const float parsed=std::strtof(limit,&end);if(end&&!*end&&std::isfinite(parsed)&&parsed>=0&&parsed<=1000)capacity=parsed;}
    return game::training::fittingCount(capacity,trainingCarriedWeight(),definition->weight,requested);
}

bool UeNetConnection::grantTrainingLooseItem(std::uint32_t target,int requested){
    const auto found=trainingPickupItems_.find(target);if(found==trainingPickupItems_.end())return false;
    const auto* spec=game::training::itemDefinition(found->second);
    const auto pickup=trainingPickupQuantities_.find(target);
    if(!spec||!((spec->type==6&&std::getenv("LITE_CPP_TEST_CONSUMABLE_PICKUP"))||(spec->type==2&&std::getenv("LITE_CPP_TEST_ATTACHMENT_PICKUP"))||((spec->type==5||spec->type==4)&&std::getenv("LITE_CPP_TEST_EQUIPMENT_PICKUP")))||pickup==trainingPickupQuantities_.end()||pickup->second<=0)return false;
    const int quantity=requested>0?(std::min)(requested,pickup->second):pickup->second;
    const bool unique=spec->type==2||spec->type==4||spec->type==5;
    auto existing=trainingExtraStacks_.find(spec->id);const bool fresh=unique||existing==trainingExtraStacks_.end();
    if(fresh&&trainingNextAmmoIndex_>=256)return false;
    const int previous=fresh?0:existing->second.count;if(previous+quantity>spec->maxCount)return false;
    const auto index=fresh?trainingNextAmmoIndex_:existing->second.index;
    const auto length=(std::max)(trainingInventoryLength_,static_cast<std::uint16_t>(index+1));
    auto inventoryItem=game::inventory::trainingItem(*spec,1003+index,previous+quantity);
    // The fresh-equipment bar uses the Lite item table's maximum durability.
    // Damage and subsequent durability updates are not implemented yet.
    if(std::getenv("LITE_CPP_TEST_EQUIPMENT_DURABILITY")){
        const float maximum=static_cast<float>(game::training::equipmentMaxDurability(spec->id));
        // The original Lite UI looks up this exact (game-authored) spelling
        // for current durability; "durability" is the configuration maximum.
        if(maximum>0){const auto saved=trainingPickupDurability_.find(target);const float value=saved==trainingPickupDurability_.end()?maximum:saved->second;inventoryItem.additionalData.push_back({"RemainingDuability",value,""});}
    }
    if(spec->type==5||spec->type==4){inventoryItem.equipped=true;inventoryItem.unique=true;inventoryItem.stackable=false;game::inventory::ItemId owner;owner.instance=playerObjects_.inventoryInstance;owner.type=1073741825;owner.specific=1;inventoryItem.associationCount=1;inventoryItem.associations.push_back({0,"Parent",owner,0});}
    std::vector<game::inventory::Update> updates;
    const game::training::ItemDefinition* oldEquipment=nullptr;
    bool oldDropped=false;
    if(spec->type==5||spec->type==4){const auto slot=trainingEquipmentSlots_.find(spec->subtype);if(slot!=trainingEquipmentSlots_.end()){
        const auto old=trainingUniqueItems_.find(slot->second);if(old==trainingUniqueItems_.end())return false;
        oldEquipment=game::training::itemDefinition(old->second);if(!oldEquipment)return false;
        const std::uint16_t oldIndex=slot->second;
        const float replacementCapacity=spec->id==501001?150.f:spec->id==501002?200.f:spec->id==501003?250.f:0.f;
        oldDropped=spawnTrainingGroundItem(1003+oldIndex,old->second,1,true,replacementCapacity);
        // Never delete equipped gear just because its world drop failed.
        if(!oldDropped){ogbg::log::warn("inventory","equipment replacement rejected: old item could not be dropped");return false;}
    }}
    updates.push_back({index,inventoryItem,inventoryItem.additionalData.empty()?0x7ffffeu:0x7fffffu});
    std::sort(updates.begin(),updates.end(),[](const auto&a,const auto&b){return a.index<b.index;});
    BitWriter delta(4096);game::inventory::delta(delta,length,updates);
    Bunch b;b.chIndex=2;b.chType=kChTypeActor;b.reliable=true;
    if(!queueBunch(b,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());}))return false;
    if(spec->type==5||spec->type==4){
        const int slot=spec->subtype==403?5:spec->subtype==501?8:spec->subtype==502?9:spec->subtype==503?10:0;if(!slot)return false;
        const int avatarType=spec->type==4?4:5;
        if(!equipTrainingWearableAvatar(slot,spec->id,1003ULL+index,avatarType))return false;
        if(std::getenv("LITE_CPP_TEST_EQUIPMENT_CAPACITY")&&(spec->subtype==501||spec->subtype==503)){
            const auto bonus=[](const game::training::ItemDefinition* item){return !item?0.0f:item->subtype==503?50.0f:item->id==501001?150.0f:item->id==501002?200.0f:250.0f;};
            const float capacity=trainingBackpackCapacity_+bonus(spec)-(oldDropped?0.0f:bonus(oldEquipment));Bunch cap;cap.chIndex=2;cap.chType=kChTypeActor;cap.reliable=true;
            if(!queueBunch(cap,[&](BitWriter&w){BitWriter data(128);data.writeBit(0);data.writeIntPacked(3);data.writeFloat(capacity);data.writeIntPacked(0);w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(data.numBits()));w.serializeBits(data.data(),data.numBits());}))return false;
            trainingBackpackCapacity_=capacity;
        }
        if(!notifyTrainingWearableOperation(spec->type,spec->id,1003+index,true))return false;
        trainingEquipmentSlots_[spec->subtype]=index;
        if(!inventoryItem.additionalData.empty())trainingEquipmentDurability_[index]=inventoryItem.additionalData.front().value;
    }
    if(unique)trainingUniqueItems_[index]=spec->id;else trainingExtraStacks_[spec->id]={index,previous+quantity};
    if(fresh)++trainingNextAmmoIndex_;trainingInventoryLength_=length;flush();
    ogbg::log::info("inventory",std::string(spec->name)+" experimental pickup accepted; id="+std::to_string(spec->id)+" quantity="+std::to_string(quantity));return true;
}

bool UeNetConnection::sendTrainingWeaponAttachmentAssociation(TrainingWeapon& weapon){
    game::inventory::Item gun;game::inventory::ItemId owner;owner.instance=playerObjects_.inventoryInstance;owner.type=1073741825;owner.specific=1;
    gun.associationCount=static_cast<std::uint16_t>(weapon.attachments.size()+1);gun.associations.push_back({0,"Parent",owner,0});
    std::uint16_t index=1;
    for(const auto& entry:weapon.attachments){game::inventory::ItemId id;id.instance=entry.second.instance;id.type=2;id.specific=entry.second.itemId;gun.associations.push_back({index++,game::training::attachmentSocketName(entry.first),id,0});}
    BitWriter delta(4096);game::inventory::delta(delta,trainingInventoryLength_,{{weapon.index,gun,2}});
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
    return queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());});
}

int UeNetConnection::trainingWeaponCapacity(const TrainingWeapon& weapon) const{
    const auto* rifle=game::training::rifle(weapon.itemId);if(!rifle)return 0;
    int bonus=0;const auto mag=weapon.attachments.find(2);if(mag!=weapon.attachments.end())bonus=game::training::magazineCapacityBonus(mag->second.itemId,weapon.itemId);
    return rifle->capacity+bonus;
}

bool UeNetConnection::sendTrainingWeaponCombatState(TrainingWeapon& weapon){
    const auto* rifle=game::training::rifle(weapon.itemId);if(!rifle||!rifle->ammoId)return true;
    bool compensator=false,flash=false,silencer=false;
    const auto muzzle=weapon.attachments.find(0);
    if(muzzle!=weapon.attachments.end()){const int id=muzzle->second.itemId;
        compensator=id==201002||id==201003||id==201009;
        flash=id==201004||id==201005||id==201010;
        silencer=id==201006||id==201007||id==201008||id==201011;}
    Bunch b;b.chIndex=weapon.channel;b.chType=kChTypeActor;b.reliable=true;
    return queueBunch(b,[&](BitWriter&w){BitWriter body(256);game::weapon::combatState(body,trainingWeaponCapacity(weapon),weapon.fireMode,compensator,flash,silencer,rifle->fireModes>=0?rifle->fireModes:game::training::defaultFireModes(rifle->itemId));game::weapon::content(w,body,true);});
}

int UeNetConnection::trainingBoostUseSkill() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return trainingFirstAidPending_?game::training::boostUseSkill(trainingHealingItemId_):-1;
}

bool UeNetConnection::sendTrainingHealNotify(bool start,bool complete){
    Bunch pc;pc.chIndex=2;pc.chType=kChTypeActor;pc.reliable=true;
    // RPC 130 is ClientNotifyCharacterHealStart() without a parameter; RPC 129 is
    // ClientNotifyCharacterHealEnd(bool IsHealComplete) and always carries one.
    // A cancel must send false: an empty payload leaves the client without a heal
    // end, so it keeps its item-use state engaged and no further item can be used.
    if(!queueBunch(pc,[start,complete](BitWriter&w){BitWriter args(1);if(!start)args.writeBit(complete);BitWriter rpc(32);rpc.writeIntWrapped(start?130:129,268);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());game::weapon::content(w,rpc,false);}))return false;

    // The selected throwable's actor was retired to free the character's
    // hands. Restore its inventory representation so slot 5 can select it again.
    if(!start&&trainingSelectedGrenade_&&trainingGrenadeChannels_.empty()){
        const auto selected=trainingExtraStacks_.find(trainingSelectedGrenade_);
        if(selected!=trainingExtraStacks_.end()&&selected->second.count>0)
            return switchTrainingGrenade(trainingSelectedGrenade_,false);
    }
    return true;
}

bool UeNetConnection::sendTrainingBoostAddBuff(const char* name,float duration){
    const auto component=objectIds_.named(playerObjects_.pawn,"AttrModifierComponent",true);if(!component)return false;
    // The checksum identifies STBaseBuffSystemComponent in the supported Lite build.
    Bunch exports;exports.chIndex=trainingPawnChannel_;exports.chType=kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;exports.partial=true;exports.partialInitial=true;
    if(!queueBunch(exports,[&](BitWriter&w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(component);w.writeUInt8(7);w.writeIntPacked(playerObjects_.pawn);w.writeUInt8(6);w.writeString("AttrModifierComponent");w.writeUInt32(3214677446u);}))return false;
    Bunch b;b.chIndex=trainingPawnChannel_;b.chType=kChTypeActor;b.reliable=true;b.partial=true;b.partialFinal=true;
    return queueBunch(b,[&](BitWriter&w){BitWriter args(512);args.writeBit(1);game::inventory::name(args,name);args.writeBit(1);args.writeIntPacked(playerObjects_.controller);args.writeBit(1);args.writeInt32(1);args.writeBit(1);args.writeFloat(duration);BitWriter rpc(640);rpc.writeIntWrapped(4,6);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());w.writeBit(0);w.writeBit(0);w.writeIntPacked(component);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));w.serializeBits(rpc.data(),rpc.numBits());});
}

bool UeNetConnection::sendTrainingBoostRemoveBuff(const char* name){
    const auto component=objectIds_.named(playerObjects_.pawn,"AttrModifierComponent",true);if(!component)return false;
    Bunch b;b.chIndex=trainingPawnChannel_;b.chType=kChTypeActor;b.reliable=true;
    return queueBunch(b,[&](BitWriter&w){BitWriter args(512);args.writeBit(1);game::inventory::name(args,name);args.writeBit(0);BitWriter rpc(640);rpc.writeIntWrapped(5,6);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());w.writeBit(0);w.writeBit(0);w.writeIntPacked(component);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));w.serializeBits(rpc.data(),rpc.numBits());});
}

bool UeNetConnection::sendTrainingBoostSpeed(int phase){
    if(trainingBoostAppliedSpeedPhase_>=3&&!sendTrainingBoostRemoveBuff(trainingBoostAppliedSpeedPhase_==3?"buff_EnergyPhase3":"buff_EnergyPhase4"))return false;
    // Refresh the native movement buff on each boost use. The server removes it
    // when its boost phase changes; the expiry also protects against stale buffs.
    if(phase>=3&&!sendTrainingBoostAddBuff(phase==3?"buff_EnergyPhase3":"buff_EnergyPhase4",(trainingBoost_-(phase==3?60.0f:90.0f)+1.0f)*3.0f))return false;
    trainingBoostAppliedSpeedPhase_=phase;return true;
}

bool UeNetConnection::setTrainingGrenadeThrowMode(unsigned mode){
    if(mode>1)return false;
    const bool changed=trainingGrenadeThrowMode_!=mode;trainingGrenadeThrowMode_=mode;
    Bunch update;update.chIndex=trainingPawnChannel_;update.chType=kChTypeActor;update.reliable=true;
    if(!queueBunch(update,[&](BitWriter&w){BitWriter data(32);data.writeBit(0);data.writeIntPacked(92);data.writeIntWrapped(mode,2);data.writeIntPacked(0);game::weapon::content(w,data,true);}))return false;
    if(changed&&trainingFragSkillPressed_&&!sendTrainingSkillState(trainingThrowSkillId_,mode?5:2))return false;
    if(!flush())return false;
    ogbg::log::info("throw-trace","grenade throw mode accepted="+std::to_string(mode));return true;
}

bool UeNetConnection::sendTrainingGrenadeHoldingState(bool active){
    // The unmodified PC client permits a throw-mode change only while
    // EPawnState::HoldGrenade (bit 14) is present in its pawn state.
    Bunch b;b.chIndex=trainingPawnChannel_;b.chType=kChTypeActor;b.reliable=true;
    return queueBunch(b,[&](BitWriter&w){BitWriter data(64);data.writeBit(0);data.writeIntPacked(87);data.writeUInt32(active?((1u<<3)|(1u<<14)):(1u<<3));data.writeIntPacked(0);game::weapon::content(w,data,true);});
}

bool UeNetConnection::syncTrainingBoostProp(int skill,std::uint32_t pawn,int& channel){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(channel){
        Bunch retire;retire.chIndex=channel;retire.chType=kChTypeActor;
        retire.reliable=true;retire.close=true;
        if(!queueBunch(retire,[](BitWriter&){}))return false;
        trainingBoostPropChannels_.erase(channel);
        channel=0;
    }

    const auto* prop=game::training::replicatedBoostProp(skill);
    if(!prop)return true;
    if(!nativePlayer_||!pawn||closed_)return false;
    const auto next=allocateTrainingTransientChannel();
    if(!next){
        ogbg::log::warn("inventory","no actor channel for boost prop");
        return true;
    }
    const auto package=objectIds_.named(0,prop->package,false);
    const auto archetype=objectIds_.named(package,prop->archetype,false);
    const auto mesh=objectIds_.named(pawn,"CharacterMesh0",true);
    const auto actor=objectIds_.named(0,"BoostProp_"+std::to_string(++trainingBoostPropSerial_),true);
    if(!package||!archetype||!mesh||!actor)return false;

    Bunch exports;exports.chIndex=2;exports.chType=kChTypeActor;
    exports.reliable=true;exports.hasPackageMapExports=true;
    if(!queueBunch(exports,[&](BitWriter&w){
        w.writeBit(0);w.writeUInt32(2);
        w.writeIntPacked(archetype);w.writeUInt8(5);
        w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);
        w.writeString(prop->package);w.writeUInt32(0);
        w.writeString(prop->archetype);w.writeUInt32(0);
        w.writeIntPacked(mesh);w.writeUInt8(7);w.writeIntPacked(pawn);
        w.writeUInt8(6);w.writeString("CharacterMesh0");w.writeUInt32(3360587748u);
    }))return false;

    Bunch open;open.chIndex=next;open.chType=kChTypeActor;
    open.reliable=true;open.open=true;open.hasMustBeMappedGuids=true;
    if(!queueBunch(open,[&](BitWriter&w){
        game::inventory::u16(w,2);w.writeIntPacked(archetype);w.writeIntPacked(mesh);
        game::weapon::State state;state.actor=actor;state.archetype=archetype;state.pawn=pawn;
        game::weapon::initial(w,state);
        BitWriter attachment(256);
        game::weapon::attachment(attachment,mesh,pawn,"WeaponSocket",prop->pitch);
        game::weapon::content(w,attachment,true);
    }))return false;
    trainingBoostPropChannels_.insert(next);
    channel=next;
    if(pawn==playerObjects_.pawn)
        ogbg::log::info("inventory","boost prop attached; skill="+std::to_string(skill)+" channel="+std::to_string(next));
    return true;
}

bool UeNetConnection::sendTrainingSkillState(int index,int phase){
    const bool usingConsumable=phase==1&&trainingFirstAidPending_&&
        index==game::training::boostUseSkill(trainingHealingItemId_);
    if((usingConsumable||index<0)&&!syncTrainingBoostProp(
        usingConsumable?index:-1,playerObjects_.pawn,trainingBoostPropChannel_))return false;

    // The component is exported during native startup. These property handles
    // follow the Lite class schema and the UE4 replicated-struct layout.
    const auto skill=objectIds_.named(playerObjects_.pawn,"UAESkillManager",true);if(!skill)return false;
    Bunch b;b.chIndex=trainingPawnChannel_;b.chType=kChTypeActor;b.reliable=true;
    return queueBunch(b,[&](BitWriter&w){BitWriter data(96);data.writeBit(0);data.writeIntPacked(12);data.writeInt32(index);data.writeIntPacked(13);data.writeInt32(phase);data.writeIntPacked(0);w.writeBit(1);w.writeBit(0);w.writeIntPacked(skill);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(data.numBits()));w.serializeBits(data.data(),data.numBits());});
}

bool UeNetConnection::testTrainingStunBuff(const game::training::collision::ProjectileMotionState& motion,bool positionValid){
    if(!std::getenv("LITE_CPP_TEST_STUN_BUFF")||!positionValid||!trainingHasClientMove_||!trainingHasClientView_)return true;
    const auto& origin=motion.position;
    const float source[]={origin.x,origin.y,origin.z};
    const float eye[]={trainingClientLocation_[0],trainingClientLocation_[1],
                       trainingClientLocation_[2]+(std::max)(0.f,trainingTestCapsuleHalfHeight_-24.f)};
    const double dx=origin.x-eye[0],dy=origin.y-eye[1],dz=origin.z-eye[2];
    const float distance=static_cast<float>(std::sqrt(dx*dx+dy*dy+dz*dz));constexpr double angleScale=6.283185307179586/65536.0;
    const double pitch=(trainingClientView_&0xffffu)*angleScale,yaw=(trainingClientView_>>16)*angleScale;
    const bool facing=(dx*std::cos(pitch)*std::cos(yaw)+dy*std::cos(pitch)*std::sin(yaw)+dz*std::sin(pitch))>=0;
    if(!game::training::flashExposure(distance,facing))return true;
    const bool visible=ffaPointVisible(source,eye);
    const auto exposure=game::training::flashExposure(distance,facing,visible);
    const char* buffName=exposure->soundOnly?"buff_stun_only_sound":"buff_stun";
    if(!sendTrainingClientBuff(buffName,exposure->duration))return false;
    ogbg::log::info("test","experimental flash buff queued; distance="+std::to_string(distance)+" facing="+std::to_string(facing)+" duration="+std::to_string(exposure->duration)+" visible="+std::to_string(visible)+" sound_only="+std::to_string(exposure->soundOnly));return true;
}

bool UeNetConnection::sendTrainingClientBuff(const char* buffName,float duration){
    const auto component=objectIds_.named(playerObjects_.pawn,"AttrModifierComponent",true);if(!component)return false;
    Bunch exports;exports.chIndex=trainingPawnChannel_;exports.chType=kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;
    if(!queueBunch(exports,[&](BitWriter&w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(component);w.writeUInt8(7);w.writeIntPacked(playerObjects_.pawn);w.writeUInt8(6);w.writeString("AttrModifierComponent");w.writeUInt32(0);}))return false;
    Bunch event;event.chIndex=trainingPawnChannel_;event.chType=kChTypeActor;event.reliable=true;
    if(!queueBunch(event,[&](BitWriter&w){BitWriter args(256);args.writeBit(1);game::inventory::name(args,buffName);args.writeBit(1);args.writeIntPacked(playerObjects_.controller);args.writeBit(1);args.writeInt32(1);args.writeBit(1);args.writeFloat(duration);BitWriter rpc(320);rpc.writeIntWrapped(4,6);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());w.writeBit(0);w.writeBit(0);w.writeIntPacked(component);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));w.serializeBits(rpc.data(),rpc.numBits());}))return false;
    return flush();
}

std::vector<game::inventory::Item> UeNetConnection::observerInventory() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    using namespace game;
    std::vector<inventory::Item> items;
    if (closed_ || observerOnly_) return items;
    const auto make = [&](int id, std::uint64_t instance, int count) {
        const auto* definition = training::itemDefinition(id);
        if (definition && count > 0) items.push_back(inventory::trainingItem(*definition, instance, count));
    };
    for (const auto& [slot, weapon] : trainingWeapons_) {
        const auto previousSize = items.size();
        make(weapon.itemId, weapon.instance, 1);
        if (items.size() != previousSize) {items.back().equipped = true;items.back().id.avatar=weapon.avatarId;}
    }
    make(303001, 1002, trainingAmmoReserve_);
    for (const auto& [id, stack] : trainingExtraStacks_) make(id, 1003ULL + stack.index, stack.count);
    for (const auto& [index, id] : trainingUniqueItems_) {
        const auto before = items.size();
        make(id, 1003ULL + index, 1);
        if (items.size() == before) continue;
        auto& item = items.back();
        for (const auto& [slot, equipped] : trainingEquipmentSlots_) if (equipped == index) item.equipped = true;
        for (const auto& [slot, weapon] : trainingWeapons_)
            for (const auto& [socket, fitting] : weapon.attachments)
                if (fitting.instance == item.id.instance) item.equipped = true;
        if (const auto durability = trainingEquipmentDurability_.find(index); durability != trainingEquipmentDurability_.end())
            item.additionalData.push_back({"RemainingDuability", durability->second, {}});
    }
    return items;
}

std::optional<game::ffa::RemoteCombat> UeNetConnection::testRemoteCombat(bool includeShots)const{
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if(!nativePlayer_||closed_)return std::nullopt;
        game::ffa::RemoteCombat result;
        if(trainingHasClientView_)result.view=trainingClientView_;
        if (includeShots) {
            result.aimOffsets = remoteMotion_.aimOffsets;
            // SimulatedStates is applied alongside aim/fire. Preserve the owner's
            // locomotion state when those visual updates arrive between moves.
            const auto pose = remoteMotion_.pose();
            if (remoteMotion_.mode == 4) result.movementState = 1 << 22; // Swim
            else if (pose == 2 || pose == 5) result.movementState = 1 << 5; // Prone
            else if (pose == 1 || pose == 4) result.movementState = 1 << 4; // Crouch
            else if (trainingSprinting_) result.movementState = 1 << 1; // Sprint
            if (battleRoyaleVehicleSeat_ >= 0)
                result.movementState = battleRoyaleVehicleSeat_ == 0 ? (1 << 19) : (1 << 20);
        }
        result.reloadSequence=trainingRemoteReloadSequence_;
        result.fireSequence=trainingRemoteFireSequence_;
        if(trainingHealth_<=0.f||trainingWeaponHolstered_||trainingActiveGrenade_)return result;
        for(const auto& entry:trainingWeapons_)if(entry.second.actor==trainingWeaponGuid_){
            const auto* spec=game::training::rifle(entry.second.itemId);
            if(!spec||!spec->ammoId)return result;
            result.instance=entry.second.instance;result.item=entry.second.itemId;
            result.aimingDownSight=trainingAimingDownSight_;
            result.shoulderFiring=trainingShoulderFiring_;
            result.zoom=trainingWeaponZoom_;
            if (includeShots && result.instance == trainingRemoteShotInstance_) {
                result.shotSequence = trainingRemoteShotSequence_;
                result.shotView = trainingRemoteShotView_;
            }
            result.magazine=trainingMagazine_;result.capacity=trainingWeaponCapacity();
            result.fireMode=entry.second.fireMode;result.reloadMethod=trainingReloadMethod_;
            result.firing=trainingFiring_;result.reloading=trainingReloading_;
            result.ammoToReload=trainingRemoteReloadAmmo_;
            return result;
        }
        return result;
    }

bool UeNetConnection::shareProjectileEvents(int item) const {
    return std::getenv("LITE_CPP_TEST_PERIVERKA_FFA") ||
        (battleRoyaleThrowableSweep_ && item >= 602001 && item <= 602004);
}

bool UeNetConnection::receiveFfaProjectileEvent(const FfaProjectileEvent& event,unsigned sourceId){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(closed_||!event.sourceActor)return false;
    const auto key=std::make_pair(sourceId,event.sourceActor);
    auto found=ffaRemoteProjectiles_.find(key);
    if(event.stage==FfaProjectileEvent::Retire){
        if(found==ffaRemoteProjectiles_.end())return true;
        Bunch retire;retire.chIndex=found->second.channel;retire.chType=kChTypeActor;retire.reliable=true;retire.close=true;
        if(!queueBunch(retire,[](BitWriter&){})||!flush())return false;
        ffaRemoteProjectiles_.erase(found);return true;
    }
    if(!validItemPosition(event.position))return false;
    if(event.item<602001||event.item>602004)return false;
    if(event.stage==FfaProjectileEvent::Launch){
        if(found!=ffaRemoteProjectiles_.end())return true;
        const auto sourceGuid=ffaPawnGuid(sourceId);
        if(!sourceGuid)return false;
        for(float v:event.velocity)if(!std::isfinite(v)||std::abs(v)>10000.f)return false;
        const char* leaf=event.item==602001?"BP_Grenade_Stun":event.item==602002?"BP_Grenade_Smoke":event.item==602003?"BP_Grenade_Burn":"BP_Grenade_Shoulei";
        const std::string path=std::string("/Game/Arts_PlayerBluePrints/Weapon/Grenade/")+leaf;
        const std::string archetypeName=std::string("Default__")+leaf+"_C";
        const auto package=objectIds_.named(0,path,false),archetype=objectIds_.named(package,archetypeName,false);
        const auto actor=objectIds_.named(0,"Ffa_ObservedProjectile_"+std::to_string(++trainingGrenadeActorSerial_),true);
        const int channel=allocateTrainingTransientChannel();
        if(!package||!archetype||!actor||!channel)return false;
        Bunch exports;exports.chIndex=2;exports.chType=kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;
        if(!queueBunch(exports,[&](BitWriter&w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(archetype);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(path);w.writeUInt32(0);w.writeString(archetypeName);w.writeUInt32(0);}))return false;
        Bunch open;open.chIndex=channel;open.chType=kChTypeActor;open.reliable=true;open.open=true;open.hasMustBeMappedGuids=true;
        if(!queueBunch(open,[&](BitWriter&w){game::inventory::u16(w,1);w.writeIntPacked(archetype);game::training::pickupInitial(w,actor,archetype,event.position[0],event.position[1],event.position[2]);BitWriter data(64);data.writeBit(0);data.writeIntPacked(11);data.writeIntPacked(sourceGuid);data.writeIntPacked(12);data.writeIntPacked(sourceGuid);data.writeIntPacked(0);game::weapon::content(w,data,true);}))return false;
        ffaRemoteProjectiles_[key]={actor,channel,event.item};
        Bunch fly;fly.chIndex=channel;fly.chType=kChTypeActor;fly.reliable=true;
        if(!queueBunch(fly,[&](BitWriter&w){BitWriter args(128);args.writeBit(1);for(float v:event.velocity)args.writeFloat(v);args.writeBit(event.upper);BitWriter body(160);body.writeIntWrapped(14,16);body.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));body.serializeBits(args.data(),args.numBits());game::weapon::content(w,body,false);})||!flush())return false;
        ogbg::log::info("ffa-projectile","observer launch item="+std::to_string(event.item)+" source="+std::to_string(event.sourceActor)+" channel="+std::to_string(channel));return true;
    }
    if(found==ffaRemoteProjectiles_.end())return true;
    if(found->second.item!=event.item)return false;
    if(event.item==602003&&battleRoyaleThrowableSweep_){
        const auto& position=event.position;
        if(!placeBattleRoyaleMolotovImpact(found->second.channel,{position[0],position[1],position[2]}))return false;
    }else{
        BitWriter movement(256);if(!game::training::repMovementAtRest(movement,event.position,0,0,0,itemWorldLimit()))return false;
        Bunch update;update.chIndex=found->second.channel;update.chType=kChTypeActor;update.reliable=true;
        if(!queueBunch(update,[&](BitWriter&w){BitWriter body(512);body.writeBit(0);body.writeIntPacked(9);body.writeBit(1);body.writeIntPacked(14);body.serializeBits(movement.data(),movement.numBits());body.writeIntPacked(0);game::weapon::content(w,body,true);}))return false;
    }
    Bunch explosion;explosion.chIndex=found->second.channel;explosion.chType=kChTypeActor;explosion.reliable=true;
    if(!queueBunch(explosion,[&](BitWriter&w){BitWriter rpc(32);const bool smoke=event.item==602002;rpc.writeIntWrapped(smoke?16:15,smoke?18:16);rpc.writeIntPacked(0);game::weapon::content(w,rpc,false);})||!flush())return false;
    ogbg::log::info("ffa-projectile","observer explosion item="+std::to_string(event.item)+" source="+std::to_string(event.sourceActor));return true;
}

bool UeNetConnection::receiveFfaFlashExposure(const float (&position)[3]) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (closed_ || !nativePlayer_ || trainingHealth_ <= 0.f) return true;
    game::training::collision::ProjectileMotionState motion;
    motion.position = {position[0], position[1], position[2]};
    return testTrainingStunBuff(motion, true);
}

bool UeNetConnection::testSpawnTrainingFragProjectile(){
    if(!std::getenv("LITE_CPP_TEST_GRENADE_PROJECTILE")||!trainingHasClientMove_||
       !validItemPosition(trainingClientLocation_))return false;
    if(trainingFragProjectile_){
        PendingFragProjectile previous;
        previous.actor=trainingFragProjectile_; previous.channel=trainingFragProjectileChannel_; previous.itemId=trainingFragProjectileItem_; previous.retireAt=trainingFragRetireAt_;
        previous.fusePending=trainingFragFusePending_; previous.fuseEnd=trainingFragFuseEnd_;
        previous.firePositionValid=trainingFirePositionValid_;previous.fireOverlapping=trainingFireOverlapping_;trainingFirePositionValid_=false;trainingFireOverlapping_=false;
        previous.motion=trainingFragTestMotion_; previous.motionActive=trainingFragTestMotionActive_;
        previous.motionValid=trainingFragTestMotionValid_; previous.partialWorld=trainingFragTestPartialWorld_;
        previous.tick=trainingFragTestTick_; previous.nextLog=trainingFragTestNextLog_; previous.start=trainingFragTestStart_;
        pendingFragProjectiles_.push_back(previous);
        trainingFragProjectile_=0; trainingFragProjectileChannel_=0; trainingFragFusePending_=false; trainingFragRetireAt_={};
        trainingFragTestMotionActive_=trainingFragTestMotionValid_=false;
        ogbg::log::info("throw-trace","previous frag retained while another grenade is prepared");
    }

    const char* leaf=trainingActiveGrenade_==602001?"BP_Grenade_Stun":trainingActiveGrenade_==602002?"BP_Grenade_Smoke":trainingActiveGrenade_==602003?"BP_Grenade_Burn":"BP_Grenade_Shoulei";
    const std::string path=std::string("/Game/Arts_PlayerBluePrints/Weapon/Grenade/")+leaf;
    const std::string archetypeName=std::string("Default__")+leaf+"_C";
    const auto package=objectIds_.named(0,path,false),archetype=objectIds_.named(package,archetypeName,false);
    const auto cylinder=objectIds_.named(playerObjects_.pawn,"CollisionCylinder",true);
    const int channel=allocateTrainingTransientChannel();
    const auto actor=objectIds_.named(0,"Training_FragProjectile_"+std::to_string(++trainingGrenadeActorSerial_),true);
    if(!package||!archetype||!cylinder||!channel||!actor)return false;
    Bunch exports;exports.chIndex=2;exports.chType=kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;
    if(!queueBunch(exports,[&](BitWriter&w){w.writeBit(0);w.writeUInt32(2);w.writeIntPacked(archetype);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(path);w.writeUInt32(0);w.writeString(archetypeName);w.writeUInt32(0);w.writeIntPacked(cylinder);w.writeUInt8(7);w.writeIntPacked(playerObjects_.pawn);w.writeUInt8(6);w.writeString("CollisionCylinder");w.writeUInt32(0);}))return false;
    Bunch open;open.chIndex=channel;open.chType=kChTypeActor;open.reliable=true;open.open=true;open.hasMustBeMappedGuids=true;
    if(!queueBunch(open,[&](BitWriter&w){game::inventory::u16(w,1);w.writeIntPacked(archetype);game::training::pickupInitial(w,actor,archetype,trainingClientLocation_[0],trainingClientLocation_[1],trainingClientLocation_[2]);BitWriter data(64);data.writeBit(0);data.writeIntPacked(11);data.writeIntPacked(playerObjects_.pawn);data.writeIntPacked(12);data.writeIntPacked(playerObjects_.pawn);data.writeIntPacked(0);game::weapon::content(w,data,true);}))return false;
    Bunch attach;attach.chIndex=channel;attach.chType=kChTypeActor;attach.reliable=true;
    if(!queueBunch(attach,[&](BitWriter&w){BitWriter data(256);game::weapon::attachment(data,cylinder,playerObjects_.pawn,"None");game::weapon::content(w,data,true);}))return false;
    trainingFragProjectile_=actor;trainingFragProjectileChannel_=channel;trainingFragProjectileItem_=trainingActiveGrenade_;trainingFragRetireAt_={};
    if(std::getenv("LITE_CPP_TEST_GRENADE_EXPLODE")){
        const auto ms=trainingActiveGrenade_==602001?5000:trainingActiveGrenade_==602003?100000:static_cast<int>(std::round(game::training::kGrenadeLifeTimeAfterFuze*1000.f));
        trainingFragFuseEnd_=std::chrono::steady_clock::now()+std::chrono::milliseconds(ms);trainingFragFusePending_=trainingActiveGrenade_!=602002;
    }
    ogbg::log::info("throw-trace","experimental frag projectile actor queued; channel="+std::to_string(channel));
    return true;
}

bool UeNetConnection::sendTrainingDestroyWeaponRpc(const std::string& slot,int itemId,std::uint64_t instance){
    // A serialized FName and FItemDefineID need more than 256 bits. Check the
    // nested buffers before queueing so an incomplete RPC is never sent.
    BitWriter args(512);
    args.writeBit(1);game::inventory::name(args,slot);
    args.writeBit(1);args.writeInt32(weaponAvatar(itemId,instance));args.writeBit(1);args.writeBit(1);
    args.writeUInt32(static_cast<std::uint32_t>(instance&0xffffffffu));
    args.writeUInt32(static_cast<std::uint32_t>(instance>>32));
    args.writeInt32(1);args.writeInt32(itemId);
    args.writeBit(1); // Notify inventory listeners after removing the slot.
    if(args.isError())return false;
    BitWriter rpc(640);
    rpc.writeIntWrapped(175,268);
    rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));
    rpc.serializeBits(args.data(),args.numBits());
    if(rpc.isError())return false;
    Bunch pc;pc.chIndex=2;pc.chType=kChTypeActor;pc.reliable=true;
    return queueBunch(pc,[&](BitWriter&w){game::weapon::content(w,rpc,false);});
}

bool UeNetConnection::sendTrainingItemSound(int itemId,game::training::ItemSoundOperation operation){
    // PlayerController RPC_OwnerClient_ClientPlayItemOperationSound(FString BankName,FString SoundName,AActor* TargetActor);
    // function index 178 of 268 (between RPC_Client_SwapMainWeapon=177 and RPC_OwnerClient_HandleAIShootBulletHit=179).
    // Names come from Item.csv: PickUp/Equip/UnEquip/Drop Sound + Bank. Failure never closes the connection.
    if(!playerObjects_.controller||!playerObjects_.pawn)return false;
    const auto* entry=game::training::itemSounds(itemId);
    if(!entry)return false;
    const char* sound=nullptr;
    const char* bank=nullptr;
    using game::training::ItemSoundOperation;
    switch(operation){
    case ItemSoundOperation::Pickup: sound=entry->pickup;bank=entry->pickupBank;break;
    case ItemSoundOperation::Equip: sound=entry->equip;bank=entry->equipBank;break;
    case ItemSoundOperation::Unequip: sound=entry->unequip;bank=entry->unequipBank;break;
    case ItemSoundOperation::Drop: sound=entry->drop;bank=entry->dropBank;break;
    }
    if(!sound||!*sound)return false;
    if(!bank||!*bank)bank="WeaponPublic";
    if (!sendItemOperationSoundAt(bank,sound,playerObjects_.pawn)) return false;
    ogbg::log::info("inventory","item operation sound queued; item="+std::to_string(itemId)+" bank="+bank+" event="+sound);
    return true;
}

bool UeNetConnection::sendBattleRoyalePreparationShot(int itemId, unsigned botId) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto* sound = game::erangel::preparationShotSound(itemId);
    const auto actor = ffaPawnGuid(botId);
    return sound && botId && actor && sendItemOperationSoundAt("Weapons", sound, actor);
}

bool UeNetConnection::sendBattleRoyalePreparationImpact(int weaponChannel, std::uint32_t weaponActor,
                                                       unsigned victimId, const game::ffa::ReportedImpact& impact) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto victim = ffaPawnGuid(victimId);
    if (!victim || !weaponActor || weaponChannel <= 0 || weaponChannel >= kMaxChannels) return false;

    constexpr auto componentName = "TslBallisticsComp1";
    constexpr auto meshName = "CharacterMesh0";
    constexpr auto materialPath = "/Game/LitePC/PhysicalMaterials/PhysMat_Flesh";
    constexpr auto materialName = "PhysMat_Flesh";
    const auto component = objectIds_.named(weaponActor,componentName,true);
    const auto mesh = objectIds_.named(victim,meshName,true);
    const auto package = objectIds_.named(0,materialPath,false);
    const auto material = objectIds_.named(package,materialName,false);
    if (!component || !mesh || !package || !material) return false;

    game::ffa::DamageHit hit;
    hit.actor = victim;
    hit.component = mesh;
    hit.physicalMaterial = material;
    hit.bone = "spine_03";
    for (int axis = 0; axis < 3; ++axis) {
        hit.point[axis] = impact.point[axis];
        hit.normal[axis] = impact.normal[axis];
        hit.traceStart[axis] = impact.origin[axis];
    }
    BitWriter args(1024);
    args.writeBit(1); // Impact
    if (!game::ffa::hitResult(args,hit)) return false;

    Bunch event;
    event.chIndex = weaponChannel;
    event.chType = kChTypeActor;
    event.reliable = true;
    const bool needComponent = !battleRoyalePreparationImpactExports_.count(component);
    const bool needMesh = !battleRoyalePreparationImpactExports_.count(mesh);
    const bool needMaterial = !battleRoyalePreparationImpactExports_.count(material);
    if (needComponent || needMesh || needMaterial) {
        Bunch exports = event;
        exports.hasPackageMapExports = true;
        if (!queueBunch(exports,[&](BitWriter& w) {
            w.writeBit(0);
            w.writeUInt32(unsigned(needComponent) + unsigned(needMesh) + unsigned(needMaterial));
            auto writeSubobject = [&](std::uint32_t guid, std::uint32_t outer, const char* name, std::uint32_t checksum) {
                w.writeIntPacked(guid); w.writeUInt8(7);
                w.writeIntPacked(outer); w.writeUInt8(0);
                w.writeString(name); w.writeUInt32(checksum);
            };
            if (needComponent) writeSubobject(component,weaponActor,componentName,0xbf9c15c6u);
            if (needMesh) writeSubobject(mesh,victim,meshName,3360587748u);
            if (needMaterial) {
                w.writeIntPacked(material); w.writeUInt8(5);
                w.writeIntPacked(package); w.writeUInt8(5);
                w.writeIntPacked(0); w.writeString(materialPath); w.writeUInt32(0);
                w.writeString(materialName); w.writeUInt32(0);
            }
        })) return false;
        battleRoyalePreparationImpactExports_.insert({component,mesh,material});
    }

    BitWriter rpc(1152);
    rpc.writeIntWrapped(17,18); // TslBallisticsComp::SpawnImpactEffect_Reliable
    rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));
    rpc.serializeBits(args.data(),args.numBits());
    if (rpc.isError()) return false;
    return queueBunch(event,[&](BitWriter& w) {
        w.writeBit(0); w.writeBit(0); w.writeIntPacked(component); w.writeBit(1);
        w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));
        w.serializeBits(rpc.data(),rpc.numBits());
    });
}

bool UeNetConnection::sendItemOperationSoundAt(const char* bank, const char* sound, std::uint32_t actor) {
    if (!playerObjects_.controller || !actor) return false;
    BitWriter args(1024);
    args.writeBit(1);args.writeString(bank);
    args.writeBit(1);args.writeString(sound);
    args.writeBit(1);args.writeIntPacked(actor);
    if(args.isError())return false;
    BitWriter rpc(1280);
    rpc.writeIntWrapped(178,268);
    rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));
    rpc.serializeBits(args.data(),args.numBits());
    if(rpc.isError())return false;
    Bunch pc;pc.chIndex=2;pc.chType=kChTypeActor;pc.reliable=true;
    return queueBunch(pc,[&](BitWriter& w){game::weapon::content(w,rpc,false);});
}

bool UeNetConnection::sendTrainingWearableAvatar(int slot,int itemId,std::uint64_t instance,int type,bool remove) {
    Bunch avatar;
    avatar.chIndex = trainingPawnChannel_;
    avatar.chType = kChTypeActor;
    avatar.reliable = true;
    return queueBunch(avatar,[&](BitWriter& w){
        BitWriter data(512);
        game::training::equipmentAvatar(data,{slot,itemId,instance,avatarGender_,remove?1:0,type});
        w.writeBit(1);
        w.writeBit(0);
        w.writeIntPacked(playerObjects_.avatar);
        w.writeBit(1);
        w.writeIntPacked(static_cast<std::uint32_t>(data.numBits()));
        w.serializeBits(data.data(),data.numBits());
    });
}

bool UeNetConnection::equipTrainingWearableAvatar(int slot,int itemId,std::uint64_t instance,int type) {
    // Let the avatar apply the removal before replacing a mesh in that slot.
    const auto index = slot - kFirstEquipmentAvatarSlot;
    if (index >= 0 && index < static_cast<int>(equipmentAvatarStates_.size())) {
        auto& state = equipmentAvatarStates_[index];
        if (state.removalSequence || std::chrono::steady_clock::now() < state.readyAt) {
            state.pending = WearableAvatarUpdate{itemId,instance,type};
            return true;
        }
    }
    return sendTrainingWearableAvatar(slot,itemId,instance,type,false);
}

bool UeNetConnection::notifyTrainingWearableOperation(int itemType,int itemId,std::uint64_t instance,bool equip){
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
    const auto send=[&](int operation,int reason){
        return queueBunch(bag,[&](BitWriter& w){
            BitWriter args(224);
            args.writeBit(1);
            game::inventory::ItemId id;id.type=itemType;id.specific=itemId;id.instance=instance;
            for(int field=0;field<6;++field)game::inventory::idField(args,id,field);
            args.writeBit(operation!=0);
            if(operation!=0)args.writeIntWrapped(operation,4);
            args.writeBit(reason!=0);
            if(reason!=0)args.writeUInt8(static_cast<std::uint8_t>(reason));
            BitWriter rpc(256);
            // UBackpackComponent.ClientBroadcastItemOperationDelegate.
            rpc.writeIntWrapped(3,6);
            rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));
            rpc.serializeBits(args.data(),args.numBits());
            w.writeBit(0);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);
            w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));
            w.serializeBits(rpc.data(),rpc.numBits());
        });
    };
    // Notify the inventory portrait of Pickup and Use (AutoEquipAndDrop).
    // A manual drop sends Drop on the same component.
    return equip?send(0,0)&&send(2,2):send(1,0);
}

bool UeNetConnection::sendTrainingEquipAttachmentNotify(int propSlot,int itemId,std::uint64_t instance,bool equip){
    Bunch pc;pc.chIndex=2;pc.chType=kChTypeActor;pc.reliable=true;
    return queueBunch(pc,[&](BitWriter&w){
        BitWriter args(256);
        // ESurviveWeaponPropSlot has seven values on the stock client.
        args.writeBit(1);args.writeIntWrapped(propSlot,8);
        args.writeBit(1);args.writeInt32(0);args.writeBit(1);args.writeBit(1);
        args.writeUInt32(static_cast<std::uint32_t>(instance&0xffffffffu));
        args.writeUInt32(static_cast<std::uint32_t>(instance>>32));
        args.writeInt32(2);args.writeInt32(itemId);
        args.writeBit(equip?1:0);
        BitWriter rpc(320);rpc.writeIntWrapped(180,268);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());
        game::weapon::content(w,rpc,false);
    });
}

bool UeNetConnection::sendTrainingWeaponAttachments(TrainingWeapon& weapon,int socket,int itemId,std::uint64_t instance,bool removed){
    const auto* rifle=game::training::rifle(weapon.itemId);if(!rifle||!rifle->ammoId)return true;
    Bunch update;update.chIndex=weapon.channel;update.chType=kChTypeActor;update.reliable=true;
    return queueBunch(update,[&](BitWriter&w){
        auto current=game::weapon::factoryAttachments(weapon.itemId,weapon.instance);
        for(const auto& entry:weapon.attachments){game::inventory::ItemId id;id.type=2;id.specific=entry.second.itemId;id.instance=entry.second.instance;
            current.emplace(entry.first,id);}
        game::inventory::ItemId id;id.type=2;id.specific=itemId;id.instance=instance;
        game::weapon::attachments(w,current,socket,id,removed);
    });
}

bool UeNetConnection::equipTrainingAttachment(std::uint64_t instance,int itemId,std::uint32_t actor){
    if(!std::getenv("LITE_CPP_TEST_ATTACHMENT_USE")||instance<1003)return false;
    const auto index=instance-1003;if(index>=trainingInventoryLength_)return false;
    const auto owned=trainingUniqueItems_.find(static_cast<std::uint16_t>(index));const auto* definition=game::training::itemDefinition(itemId);
    const int socket=game::training::attachmentSocket(itemId);TrainingWeapon* weapon=nullptr;std::string weaponSlot;
    for(auto& entry:trainingWeapons_)if(entry.second.actor==(actor?actor:trainingWeaponGuid_)){weapon=&entry.second;weaponSlot=entry.first;break;}
    if(!weapon||!definition||socket<0||owned==trainingUniqueItems_.end()||owned->second!=itemId||!game::training::attachmentCompatible(itemId,weapon->itemId))return false;
    for(auto& entry:trainingWeapons_)for(const auto& fitting:entry.second.attachments)if(fitting.second.instance==instance){
        if(entry.second.actor==weapon->actor&&fitting.first==socket)return fitting.second.itemId==itemId;
        if(!removeTrainingAttachment(instance,itemId))return false;goto transferred;
    }
transferred:
    if(const auto previous=weapon->attachments.find(socket);previous!=weapon->attachments.end())if(!removeTrainingAttachment(previous->second.instance,previous->second.itemId))return false;
    weapon->attachments[socket]={instance,itemId};
    const int propSlot=weaponSlot=="MainSlot1"?1:weaponSlot=="MainSlot2"?2:weaponSlot=="SubSlot"?3:4;
    if(!sendTrainingWeaponAttachments(*weapon,socket,itemId,instance,false)||!sendTrainingWeaponAttachmentAssociation(*weapon)||!sendTrainingWeaponCombatState(*weapon)){close("attachment replication failed");return false;}
    auto item=game::inventory::trainingItem(*definition,instance,1);item.equipped=true;item.unique=true;
    game::inventory::ItemId parent;parent.instance=weapon->instance;parent.specific=weapon->itemId;parent.avatar=weapon->avatarId;parent.avatar=weapon->avatarId;item.associationCount=1;item.associations.push_back({0,"Parent",parent,0});
    BitWriter delta(2048);game::inventory::delta(delta,trainingInventoryLength_,{{static_cast<std::uint16_t>(index),item,6}});
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
    if(!queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());})){close("attachment inventory failed");return false;}
    if(!sendTrainingEquipAttachmentNotify(propSlot,itemId,instance,true)){close("attachment notification failed");return false;}
    sendTrainingItemSound(itemId,game::training::ItemSoundOperation::Equip);
    ogbg::log::info("inventory","attachment equipped; item="+std::to_string(itemId)+" weapon="+std::to_string(weapon->itemId)+" socket="+std::to_string(socket));return flush();
}

bool UeNetConnection::transferTrainingReplacementAttachments(
        const std::map<int,TrainingWeapon::Attachment>& previous,std::uint32_t targetActor){
    if(previous.empty())return true;
    auto target=std::find_if(trainingWeapons_.begin(),trainingWeapons_.end(),[&](const auto& entry){
        return entry.second.actor==targetActor;
    });
    if(target==trainingWeapons_.end())return false;
    int transferred=0,retained=0,dropped=0;
    // The normal weapon-drop path has already detached these exact owned
    // instances. Reuse the ordinary equip path so native associations, meshes,
    // magazine capacity and skin-aware ItemIds change together.
    for(const auto& [socket,fitting]:previous){
        if(game::training::attachmentCompatible(fitting.itemId,target->second.itemId)&&
            !target->second.attachments.count(socket)){
            if(!equipTrainingAttachment(fitting.instance,fitting.itemId,targetActor))return false;
            ++transferred;
        }else ++retained;
    }
    // Equipped fittings have no backpack weight. Check space only after every
    // compatible fitting is back on the replacement, and drop only the old
    // loose fittings that would exceed the remaining capacity.
    if(std::getenv("LITE_CPP_TEST_CAPACITY_ENFORCE")){
        float capacity=trainingBackpackCapacity_;
        if(const char* limit=std::getenv("LITE_CPP_TEST_CAPACITY_LIMIT")){
            char* end=nullptr;const float value=std::strtof(limit,&end);
            if(end&&!*end&&std::isfinite(value)&&value>=0.f&&value<=1000.f)capacity=value;
        }
        for(const auto& [socket,fitting]:previous){
            if(trainingCarriedWeight()<=capacity+0.01f)break;
            if(fitting.instance<1003||fitting.instance-1003>=trainingInventoryLength_)continue;
            const auto index=static_cast<std::uint16_t>(fitting.instance-1003);
            const auto owned=trainingUniqueItems_.find(index);
            if(owned==trainingUniqueItems_.end()||owned->second!=fitting.itemId||isAttachmentEquipped(index))continue;
            if(!spawnTrainingGroundItem(fitting.instance,fitting.itemId,1,true))return false;
            ++dropped;--retained;
        }
    }
    ogbg::log::info("inventory","replacement attachments transferred; weapon="+
        std::to_string(target->second.itemId)+" transferred="+std::to_string(transferred)+
        " retained="+std::to_string(retained)+" dropped="+std::to_string(dropped));
    return true;
}

bool UeNetConnection::removeTrainingAttachment(std::uint64_t instance,int itemId){
    if(instance<1003||instance-1003>=trainingInventoryLength_)return false;
    const auto index=static_cast<std::uint16_t>(instance-1003);const auto found=trainingUniqueItems_.find(index);const auto* definition=game::training::itemDefinition(itemId);
    if(found==trainingUniqueItems_.end()||found->second!=itemId||!definition)return false;
    for(auto& entry:trainingWeapons_){auto& weapon=entry.second;
        for(auto fitting=weapon.attachments.begin();fitting!=weapon.attachments.end();++fitting)if(fitting->second.instance==instance&&fitting->second.itemId==itemId){
            const int socket=fitting->first;weapon.attachments.erase(fitting);
            const int cap=trainingWeaponCapacity(weapon);
            if(weapon.magazine>cap){
                weapon.magazine=cap;
                if(weapon.actor==trainingWeaponGuid_){
                    trainingMagazine_=cap;
                    sendTrainingMagazine();
                }
            }
            const int propSlot=entry.first=="MainSlot1"?1:entry.first=="MainSlot2"?2:entry.first=="SubSlot"?3:4;
            if(!sendTrainingWeaponAttachments(weapon,socket,itemId,instance,true)||!sendTrainingWeaponAttachmentAssociation(weapon)||!sendTrainingWeaponCombatState(weapon)||!sendTrainingEquipAttachmentNotify(propSlot,itemId,instance,false)){close("attachment removal failed");return false;}
            auto item=game::inventory::trainingItem(*definition,instance,1);item.equipped=false;item.associationCount=0;
            BitWriter delta(2048);game::inventory::delta(delta,trainingInventoryLength_,{{index,item,6}});
            Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
            if(!queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());})){close("attachment removal inventory failed");return false;}
            sendTrainingItemSound(itemId,game::training::ItemSoundOperation::Unequip);
            ogbg::log::info("inventory","attachment removed; item="+std::to_string(itemId)+" weapon="+std::to_string(weapon.itemId));return flush();
        }
    }
    return false;
}

bool UeNetConnection::testTrainingOpticRemove(){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_ATTACHMENT_REMOVE"))return false;
    for(auto& entry:trainingWeapons_)if(entry.second.actor==trainingWeaponGuid_){const auto optic=entry.second.attachments.find(4);if(optic!=entry.second.attachments.end())return removeTrainingAttachment(optic->second.instance,optic->second.itemId);}
    return false;
}

bool UeNetConnection::testTrainingItemDrop(int itemId,int count){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND")||count<=0)return false;
    auto stack=trainingExtraStacks_.find(itemId);
    if(stack!=trainingExtraStacks_.end())return spawnTrainingGroundItem(1003+stack->second.index,itemId,count,true);
    for(const auto& entry:trainingUniqueItems_)if(entry.second==itemId)return spawnTrainingGroundItem(1003+entry.first,itemId,count,true);
    return false;
}
bool UeNetConnection::testTrainingAmmoDrop(int quantity){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND"))return false;
    return spawnTrainingGroundAmmo(1002,303001,quantity);
}
bool UeNetConnection::testTrainingAmmoPickup(int quantity){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND")||trainingDroppedAmmo_.size()!=1)return false;
    return restoreTrainingGroundAmmo(trainingDroppedAmmo_.begin()->first,quantity);
}
bool UeNetConnection::testTrainingWeaponDrop(){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND")||!trainingWeaponGuid_)return false;
    return spawnTrainingGroundWeapon(trainingWeaponInstance_,trainingWeaponItemId_);
}
bool UeNetConnection::testTrainingWeaponPickup(){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND")||trainingDroppedWeapons_.size()!=1)return false;
    return restoreTrainingGroundWeapon(trainingDroppedWeapons_.begin()->first,"");
}

bool UeNetConnection::testTrainingInventoryFixture(int itemId,int quantity){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND")||!trainingHasClientMove_||quantity<=0||quantity>30)return false;
    constexpr std::uint32_t target=0xffffffffu;
    if(trainingPickupItems_.count(target)||trainingPickupQuantities_.count(target))return false;
    const int fitting=trainingPickupFittingCount(itemId,quantity);
    if(fitting<=0||(!game::inventory::ammoDefinition(itemId)&&fitting!=quantity)){
        ogbg::log::info("test","inventory fixture item="+std::to_string(itemId)+" accepted=0 capacity");return false;
    }
    trainingPickupItems_[target]=itemId;trainingPickupQuantities_[target]=quantity;
    quantity=fitting;
    bool accepted=false;
    if(itemId>=602001&&itemId<=602004)accepted=grantTrainingGrenade(target,itemId,quantity,false);
    else if(itemId==303001)accepted=grantTrainingAmmo(target,quantity);
    else if(game::inventory::ammoDefinition(itemId))accepted=grantTrainingExtraAmmo(target,quantity);
    else if(game::training::rifle(itemId))accepted=grantTrainingWeapon(target);
    else if(const auto* item=game::training::itemDefinition(itemId);item&&(item->type==2||item->type==4||item->type==5||item->type==6))accepted=grantTrainingLooseItem(target,quantity);
    trainingPickupItems_.erase(target);trainingPickupQuantities_.erase(target);
    ogbg::log::info("test","inventory fixture item="+std::to_string(itemId)+" accepted="+std::to_string(accepted));
    return accepted;
}

bool UeNetConnection::testTrainingEquipmentPickup(int itemId){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND")||!std::getenv("LITE_CPP_TEST_EQUIPMENT_SWAP"))return false;
    for(const auto& pickup:trainingPickupItems_){
        if(pickup.second!=itemId||trainingDroppedItems_.count(pickup.first))continue;
        const auto count=trainingPickupQuantities_.find(pickup.first);
        if(count==trainingPickupQuantities_.end()||count->second<=0)continue;
        const bool granted=grantTrainingLooseItem(pickup.first,1);
        ogbg::log::info("test","equipment fixture requested; item="+std::to_string(itemId)+" accepted="+std::to_string(granted));
        return granted;
    }
    // Ground pickups are registered on first client interaction. Supply a
    // temporary test-only lookup when the fixture exercises the server path
    // without interacting with a particular world actor.
    const std::uint32_t fixtureTarget=0xffffffffu;
    if(trainingPickupItems_.count(fixtureTarget)||trainingPickupQuantities_.count(fixtureTarget))return false;
    trainingPickupItems_[fixtureTarget]=itemId;trainingPickupQuantities_[fixtureTarget]=1;
    const bool granted=grantTrainingLooseItem(fixtureTarget,1);
    trainingPickupItems_.erase(fixtureTarget);trainingPickupQuantities_.erase(fixtureTarget);
    ogbg::log::info("test","equipment fixture requested; item="+std::to_string(itemId)+" accepted="+std::to_string(granted));
    return granted;
}

bool UeNetConnection::testTrainingEquipmentRestore(int itemId){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND")||!std::getenv("LITE_CPP_TEST_EQUIPMENT_SWAP"))return false;
    for(const auto& entry:trainingDroppedItems_)if(entry.second.itemId==itemId&&(entry.second.type==5||entry.second.type==4)){
        const auto target=entry.first;const bool restored=restoreTrainingGroundItem(target,1);
        ogbg::log::info("test","equipment restore fixture requested; item="+std::to_string(itemId)+" accepted="+std::to_string(restored));return restored;
    }
    return false;
}

bool UeNetConnection::testTrainingAttachmentEquip(int itemId){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND")||!trainingWeaponGuid_)return false;
    const auto* spec=game::training::itemDefinition(itemId);
    if(!spec||spec->type!=2||!game::training::attachmentCompatible(itemId,trainingWeaponItemId_))return false;
    const std::uint32_t fixtureTarget=0xffffffffu;
    if(trainingPickupItems_.count(fixtureTarget)||trainingPickupQuantities_.count(fixtureTarget))return false;
    const auto index=trainingNextAmmoIndex_;
    trainingPickupItems_[fixtureTarget]=itemId;trainingPickupQuantities_[fixtureTarget]=1;
    const bool granted=grantTrainingLooseItem(fixtureTarget,1);
    trainingPickupItems_.erase(fixtureTarget);trainingPickupQuantities_.erase(fixtureTarget);
    const bool equipped=granted&&equipTrainingAttachment(1003+index,itemId,trainingWeaponGuid_);
    ogbg::log::info("test","attachment fixture requested; item="+std::to_string(itemId)+" equipped="+std::to_string(equipped));
    return equipped;
}

bool UeNetConnection::spawnTrainingGroundItem(std::uint64_t instance,int itemId,int count,bool consume,float replacementCapacity){
    const auto* definition=game::training::itemDefinition(itemId);
    if(!definition||instance<1003||!trainingHasClientMove_)return false;
    if(consume&&trainingFirstAidPending_&&itemId>=601001&&itemId<=601006&&itemId==trainingHealingItemId_){ogbg::log::info("inventory","drop rejected while item is in use");return false;}
    const bool enabled=consume?(std::getenv("LITE_CPP_TEST_DROP_ITEMS")!=nullptr||(definition->type==2&&std::getenv("LITE_CPP_TEST_DROP_OPTIC")!=nullptr)):std::getenv("LITE_CPP_TEST_DROP_WORLD_FIXTURE")!=nullptr;
    if(!enabled||(!consume&&trainingGroundDropFixtureSent_))return false;
    const auto index64=instance-1003;if(index64>=trainingInventoryLength_||index64>65535)return false;
    const auto index=static_cast<std::uint16_t>(index64);
    const auto bagSlot=trainingEquipmentSlots_.find(501);
    const bool equippedBag=consume&&definition->type==5&&definition->subtype==501&&
        bagSlot!=trainingEquipmentSlots_.end()&&bagSlot->second==index;
    const float bagCapacity=itemId==501001?150.f:itemId==501002?200.f:itemId==501003?250.f:0.f;
    if(equippedBag&&trainingCarriedWeight()>trainingBackpackCapacity_-bagCapacity+replacementCapacity){
        ogbg::log::info("inventory","backpack drop rejected: carried items exceed remaining capacity");return false;
    }
    float savedDurability=-1.0f;
    if(const auto stored=trainingEquipmentDurability_.find(index);stored!=trainingEquipmentDurability_.end())savedDurability=stored->second;
    int amount=1;TrainingExtraStack stack;bool isStack=false;
    if(definition->type==6){const auto it=trainingExtraStacks_.find(itemId);if(it==trainingExtraStacks_.end()||it->second.index!=index||it->second.count<=0)return false;stack=it->second;isStack=true;amount=count>0?(std::min)(count,stack.count):stack.count;}
    else{const auto it=trainingUniqueItems_.find(index);if(it==trainingUniqueItems_.end()||it->second!=itemId)return false;}
    if(!validItemPosition(trainingClientLocation_))return false;
    const char* packageName=game::training::itemPickupPackage(itemId);if(!packageName)return false;
    if(consume){bool equipped=false;for(const auto& entry:trainingWeapons_)for(const auto& fitting:entry.second.attachments)if(fitting.second.instance==instance&&fitting.second.itemId==itemId)equipped=true;
        if(equipped&&!removeTrainingAttachment(instance,itemId))return false;}
    const auto position=trainingDropLocation(true);
    const std::string packageStr=packageName;const auto leaf=packageStr.substr(packageStr.find_last_of('/')+1);const std::string archetypeName="Default__"+leaf+"_C";
    const auto package=objectIds_.named(0,packageStr,false),archetype=objectIds_.named(package,archetypeName,false);
    const int channel=allocateTrainingPickupChannel();
    if(!channel)return false;
    const auto actor=objectIds_.named(0,"TrainingDrop_"+std::to_string(++trainingPickupActorSerial_),true);
    if(!package||!archetype||!actor)return false;
    Bunch exports;exports.chIndex=2;exports.chType=kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;
    if(!queueBunch(exports,[=](BitWriter&w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(archetype);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(packageStr);w.writeUInt32(0);w.writeString(archetypeName);w.writeUInt32(0);}))return false;
    Bunch open;open.chIndex=channel;open.chType=kChTypeActor;open.reliable=true;open.open=true;open.hasMustBeMappedGuids=true;
    if(!queueBunch(open,[&](BitWriter&w){game::inventory::u16(w,1);w.writeIntPacked(archetype);game::training::pickupInitial(w,actor,archetype,position.x,position.y,position.z);}))return false;
    game::inventory::ItemId id;id.type=definition->type;id.specific=itemId;id.instance=instance;
    Bunch properties;properties.chIndex=channel;properties.chType=kChTypeActor;properties.reliable=true;
    if(!queueBunch(properties,[&](BitWriter&w){BitWriter body(2048);game::training::pickupProperties(body,id,amount,savedDurability);game::weapon::content(w,body,true);}))return false;
    trainingPickupItems_[actor]=itemId;trainingPickupQuantities_[actor]=amount;trainingPickupChannels_[actor]=channel;
    if(consume){
        game::inventory::Item removed;
        if(isStack&&stack.count-amount>0){
            removed=game::inventory::trainingItem(*definition,instance,stack.count-amount);
            if(itemId>=602001&&itemId<=602004){
                removed.equipped=(trainingSelectedGrenade_==itemId);
                game::inventory::ItemId parent;parent.instance=playerObjects_.inventoryInstance;parent.type=1073741825;parent.specific=1;
                removed.associationCount=1;removed.associations.push_back({0,"Parent",parent,0});
            }
        }else{removed.id={0,false,false,0,0,0};removed.count=0;removed.maxCount=0;}
        BitWriter delta(4096);game::inventory::delta(delta,trainingInventoryLength_,{{index,removed,0x7ffffe}});
        Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
        if(!queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());})){Bunch undo;undo.chIndex=channel;undo.chType=kChTypeActor;undo.reliable=true;undo.close=true;queueBunch(undo,[](BitWriter&){});trainingPickupChannels_.erase(actor);trainingPickupItems_.erase(actor);trainingPickupQuantities_.erase(actor);flush();return false;}
        if(isStack){if(stack.count-amount>0)trainingExtraStacks_[itemId]={index,stack.count-amount};else{trainingExtraStacks_.erase(itemId);
            if(itemId>=602001&&itemId<=602004){
                if(const auto gc=trainingGrenadeChannels_.find(itemId);gc!=trainingGrenadeChannels_.end()){Bunch closeG;closeG.chIndex=gc->second;closeG.chType=kChTypeActor;closeG.reliable=true;closeG.close=true;queueBunch(closeG,[](BitWriter&){});trainingGrenadeChannels_.erase(gc);}
                trainingGrenadeActors_.erase(itemId);
                if(trainingSelectedGrenade_==itemId&&!refreshTrainingGrenadeRoot())return false;
                if(trainingActiveGrenade_==itemId)switchBackFromGrenade();
            }
        }}
        else{trainingUniqueItems_.erase(index);
            const auto slot=trainingEquipmentSlots_.find(definition->subtype);
            if((definition->type==5||definition->type==4)&&slot!=trainingEquipmentSlots_.end()&&slot->second==index){
                trainingEquipmentSlots_.erase(slot);
                const int avatarSlot=definition->subtype==403?5:definition->subtype==501?8:definition->subtype==502?9:10;
                Bunch avatar;avatar.chIndex=trainingPawnChannel_;avatar.chType=kChTypeActor;avatar.reliable=true;
                if(definition->type==4){
                    const int defaultShirt=wardrobeTop_;
                    const std::uint64_t defaultInst=wardrobeTopInstance_;
                    const int defaultGender=avatarGender_;
                    if(!queueBunch(avatar,[&](BitWriter&w){BitWriter data(512);data.writeBit(0);data.writeIntPacked(15);game::training::avatarArray(data,{{avatarSlot,defaultShirt,defaultInst,defaultGender,0,4}});data.writeIntPacked(0);w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.avatar);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(data.numBits()));w.serializeBits(data.data(),data.numBits());}))return false;
                }else{
                    const auto equipmentIndex=avatarSlot-kFirstEquipmentAvatarSlot;
                    auto* state=equipmentIndex>=0&&equipmentIndex<static_cast<int>(equipmentAvatarStates_.size())
                        ?&equipmentAvatarStates_[equipmentIndex]:nullptr;
                    if (state) state->pending.reset();
                    if(!sendTrainingWearableAvatar(avatarSlot,itemId,instance,5,true))return false;
                    if (state) state->removalSequence = outReliable_[trainingPawnChannel_];
                    const float bonus=definition->subtype==503?50.f:itemId==501001?150.f:itemId==501002?200.f:itemId==501003?250.f:0.f;
                    trainingBackpackCapacity_-=bonus;Bunch cap;cap.chIndex=2;cap.chType=kChTypeActor;cap.reliable=true;
                    if(!queueBunch(cap,[&](BitWriter&w){BitWriter data(128);data.writeBit(0);data.writeIntPacked(3);data.writeFloat(trainingBackpackCapacity_);data.writeIntPacked(0);w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(data.numBits()));w.serializeBits(data.data(),data.numBits());}))return false;
                }
                if(!notifyTrainingWearableOperation(definition->type,itemId,instance,false))return false;
            }
        }
        if(savedDurability>=0.0f)trainingEquipmentDurability_.erase(index);
        trainingDroppedItems_[actor]={index,itemId,definition->type,amount,definition->subtype,instance,savedDurability};
        ogbg::log::info("inventory","item dropped; actor="+std::to_string(actor)+" item="+std::to_string(itemId)+" count="+std::to_string(amount));
    }else{trainingGroundDropFixtureSent_=true;ogbg::log::info("inventory","ground-drop fixture sent; actor="+std::to_string(actor));}
    if(!flush())return false;
    if(consume&&testFfaDropRegister_){
        const auto shared=testFfaDropRegister_(itemId,amount,position.x,position.y,position.z,savedDurability,-1,-1,0);
        if(!shared){ogbg::log::error("inventory","player item drop could not be registered in the shared match");return false;}
        testFfaItems_[*shared]={actor,1};if(savedDurability>=0.f)trainingPickupDurability_[actor]=savedDurability;
    }
    return true;
}

bool UeNetConnection::restoreTrainingGroundItem(std::uint32_t target,int count,std::uint64_t* restoredInstance){
    auto found=trainingDroppedItems_.find(target);if(found==trainingDroppedItems_.end())return false;
    auto drop=found->second;const auto* definition=game::training::itemDefinition(drop.itemId);if(!definition)return false;
    const int amount=drop.type==6?(count>0?(std::min)(count,drop.count):drop.count):1;
    if(amount<=0||amount>drop.count)return false;
    game::inventory::Item item;
    std::uint16_t targetIndex=drop.index;
    std::uint64_t targetInstance=drop.instance;
    if(drop.type==6){
        const auto it=trainingExtraStacks_.find(drop.itemId);
        const int held=it==trainingExtraStacks_.end()?0:it->second.count;
        if(held+amount>definition->maxCount)return false;
        if(it==trainingExtraStacks_.end()){
            if(trainingUniqueItems_.count(targetIndex)||targetIndex>=256){
                targetIndex=trainingNextAmmoIndex_++;
                targetInstance=1003+targetIndex;
            }
            item=game::inventory::trainingItem(*definition,targetInstance,amount);
            trainingExtraStacks_[drop.itemId]={targetIndex,amount};
        }
        else{
            targetIndex=it->second.index;
            targetInstance=1003+targetIndex;
            item=game::inventory::trainingItem(*definition,targetInstance,held+amount);
            it->second.count=held+amount;
        }
        if(drop.itemId>=602001&&drop.itemId<=602004){
            const bool selectNow=(!trainingSelectedGrenade_);
            item.equipped=selectNow||(trainingSelectedGrenade_==drop.itemId);
            game::inventory::ItemId parent;parent.instance=playerObjects_.inventoryInstance;parent.type=1073741825;parent.specific=1;
            item.associationCount=1;item.associations.push_back({0,"Parent",parent,0});
        }
    }else{
        if(trainingUniqueItems_.count(targetIndex)){
            targetIndex=trainingNextAmmoIndex_++;
            targetInstance=1003+targetIndex;
        }
        item=game::inventory::trainingItem(*definition,targetInstance,1);
        item.unique=true;
        trainingUniqueItems_[targetIndex]=drop.itemId;
        if(drop.type==5||drop.type==4){
            if(const auto existingSlot=trainingEquipmentSlots_.find(drop.equipmentSubtype);existingSlot!=trainingEquipmentSlots_.end()){
                const auto oldItem=trainingUniqueItems_.find(existingSlot->second);
                if(oldItem!=trainingUniqueItems_.end()){
                    const std::uint16_t oldIdx=existingSlot->second;
                    const int oldId=oldItem->second;
                    const float replacementCapacity=drop.itemId==501001?150.f:drop.itemId==501002?200.f:drop.itemId==501003?250.f:0.f;
                    if(!spawnTrainingGroundItem(1003+oldIdx,oldId,1,true,replacementCapacity)){
                        trainingUniqueItems_.erase(targetIndex);
                        ogbg::log::warn("inventory","equipment pickup rejected: old item could not be dropped");
                        return false;
                    }
                }
            }
            if(drop.durability>=0.0f)item.additionalData.push_back({"RemainingDuability",drop.durability,""});
            item.equipped=true;game::inventory::ItemId owner;owner.instance=playerObjects_.inventoryInstance;owner.type=1073741825;owner.specific=1;item.associationCount=1;item.associations.push_back({0,"Parent",owner,0});
            trainingEquipmentSlots_[drop.equipmentSubtype]=targetIndex;const int avatarSlot=drop.equipmentSubtype==403?5:drop.equipmentSubtype==501?8:drop.equipmentSubtype==502?9:10;
            const int avatarType=drop.type==4?4:5;
            if(!equipTrainingWearableAvatar(avatarSlot,drop.itemId,targetInstance,avatarType))return false;
            if(drop.type==5){
                const float bonus=drop.equipmentSubtype==503?50.f:drop.itemId==501001?150.f:drop.itemId==501002?200.f:drop.equipmentSubtype==501?250.f:0.f;
                if(bonus>0.f){trainingBackpackCapacity_+=bonus;Bunch cap;cap.chIndex=2;cap.chType=kChTypeActor;cap.reliable=true;
                    if(!queueBunch(cap,[&](BitWriter&w){BitWriter data(128);data.writeBit(0);data.writeIntPacked(3);data.writeFloat(trainingBackpackCapacity_);data.writeIntPacked(0);w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(data.numBits()));w.serializeBits(data.data(),data.numBits());}))return false;
                }
            }
        }
    }
    trainingInventoryLength_=(std::max)(trainingInventoryLength_,static_cast<std::uint16_t>(targetIndex+1));
    BitWriter delta(4096);game::inventory::delta(delta,trainingInventoryLength_,{{targetIndex,item,item.additionalData.empty()?0x7ffffeu:0x7fffffu}});
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
    if(!queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());}))return false;
    if((drop.type==4||drop.type==5)&&!notifyTrainingWearableOperation(drop.type,drop.itemId,targetInstance,true))return false;
    if(drop.type==5&&drop.durability>=0.0f)trainingEquipmentDurability_[targetIndex]=drop.durability;
    const int remaining=drop.count-amount;const auto channel=trainingPickupChannels_.find(target);if(channel==trainingPickupChannels_.end())return false;
    Bunch actor;actor.chIndex=channel->second;actor.chType=kChTypeActor;actor.reliable=true;
    if(remaining>0){drop.count=remaining;trainingDroppedItems_[target]=drop;trainingPickupQuantities_[target]=remaining;
        if(!queueBunch(actor,[&](BitWriter&w){BitWriter body(64);body.writeBit(0);body.writeIntPacked(22);body.writeInt32(remaining);body.writeIntPacked(0);game::weapon::content(w,body,true);}))return false;
    }else{actor.close=true;if(!queueBunch(actor,[](BitWriter&){}))return false;trainingPickupChannels_.erase(channel);trainingPickupItems_.erase(target);trainingPickupQuantities_.erase(target);trainingDroppedItems_.erase(target);}
    if(drop.itemId>=602001&&drop.itemId<=602004&&!trainingSelectedGrenade_){
        switchTrainingGrenade(drop.itemId,trainingActiveGrenade_!=0||trainingWeaponGuid_==0);
    }
    if(restoredInstance)*restoredInstance=targetInstance;
    ogbg::log::info("inventory","dropped item restored; item="+std::to_string(drop.itemId)+" count="+std::to_string(amount));return flush();
}

bool UeNetConnection::retireTrainingGroundItem(std::uint32_t target){
    const auto channel=trainingPickupChannels_.find(target);if(channel==trainingPickupChannels_.end())return false;
    Bunch close;close.chIndex=channel->second;close.chType=kChTypeActor;close.reliable=true;close.close=true;
    if(!queueBunch(close,[](BitWriter&){}))return false;
    trainingPickupChannels_.erase(channel);trainingPickupItems_.erase(target);trainingPickupQuantities_.erase(target);trainingDroppedItems_.erase(target);return flush();
}

bool UeNetConnection::spawnTrainingGroundWeapon(std::uint64_t instance,int itemId,bool switchAfterDrop){
    if(!std::getenv("LITE_CPP_TEST_DROP_WEAPONS")||!trainingHasClientMove_)return false;
    std::string slot;TrainingWeapon weapon;bool found=false;
    for(const auto& entry:trainingWeapons_)if(entry.second.instance==instance&&entry.second.itemId==itemId){slot=entry.first;weapon=entry.second;found=true;break;}
    if(!found)return false;
    // The active weapon's live magazine is cached separately until a weapon
    // switch. Preserve it when dropping the active weapon as well.
    if(trainingWeaponGuid_==weapon.actor){
        weapon.magazine=trainingMagazine_;weapon.clipId=trainingClipId_;
        if(testFfaDropRegister_)trainingWeapons_.at(slot)=weapon;
    }
    const auto* rifle=game::training::rifle(itemId);if(!rifle)return false;
    if(!validItemPosition(trainingClientLocation_))return false;
    if(trainingWeaponGuid_==weapon.actor){
        if(!queueTrainingStopFire()||!stopTrainingReload())return false;
    }
    const int loadedBeforeDetach=weapon.magazine;
    while(true){const auto it=trainingWeapons_.find(slot);if(it==trainingWeapons_.end()||it->second.attachments.empty())break;const auto fitting=it->second.attachments.begin()->second;if(!removeTrainingAttachment(fitting.instance,fitting.itemId))return false;}
    if(testFfaDropRegister_){
        // Detaching a magazine can reduce the capacity before the ground
        // weapon is published. Use the detached weapon's actual load.
        weapon=trainingWeapons_.at(slot);
        const int unloaded=loadedBeforeDetach-weapon.magazine;
        if(unloaded>0){
            const auto stack=trainingExtraStacks_.find(rifle->ammoId);
            const int reserve=rifle->ammoId==303001?trainingAmmoReserve_:
                stack==trainingExtraStacks_.end()?0:stack->second.count;
            const int fits=trainingPickupFittingCount(rifle->ammoId,unloaded);
            if(fits>0&&!setTrainingAmmoCount(rifle->ammoId,reserve+fits))return false;
            if(unloaded>fits&&!spawnTrainingGroundAmmo(0,rifle->ammoId,unloaded-fits,false))return false;
            ogbg::log::info("ammo","weapon drop unloaded excess rounds; inventory="+
                std::to_string(fits)+" ground="+std::to_string(unloaded-fits));
        }
    }else weapon.attachments.clear();
    const auto position=trainingDropLocation(true);
    std::uint16_t yaw=0;
    if(testFfaDropRegister_&&!std::getenv("LITE_CPP_MATCH_ERANGEL_BR")&&(slot=="MainSlot1"||slot=="MainSlot2")){
        const float feetZ=trainingClientLocation_[2]-trainingTestCapsuleHalfHeight_;
        for(const auto& [index,visible]:testFfaItems_){
            const auto& points=game::ffa::kPeriverkaRandomSpawners;
            if(index>=points.size())continue;
            const auto& point=points[index];
            if(!point.notify||(point.group!=5&&point.group!=6))continue;
            const auto item=trainingPickupItems_.find(visible.actor);
            if(item==trainingPickupItems_.end()||item->second!=(point.group==5?101005:101006))continue;
            const float dx=trainingClientLocation_[0]-point.x,dy=trainingClientLocation_[1]-point.y;
            if(dx*dx+dy*dy<=250.f*250.f&&std::abs(feetZ-point.z)<=200.f){
                yaw=49152; // -90 degrees from the normal ground mesh orientation.
                break;
            }
        }
    }
    const auto packageStr=game::training::weaponPickupPackage(*rifle);const auto leaf=packageStr.substr(packageStr.find_last_of('/')+1);const std::string archetypeName="Default__"+leaf+"_C";
    const auto package=objectIds_.named(0,packageStr,false),archetype=objectIds_.named(package,archetypeName,false);
    const int channel=allocateTrainingPickupChannel();
    if(!channel)return false;
    const auto actor=objectIds_.named(0,"TrainingWeaponDrop_"+std::to_string(++trainingPickupActorSerial_),true);
    if(!package||!archetype||!actor)return false;
    Bunch exports;exports.chIndex=2;exports.chType=kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;
    if(!queueBunch(exports,[=](BitWriter&w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(archetype);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(packageStr);w.writeUInt32(0);w.writeString(archetypeName);w.writeUInt32(0);}))return false;
    Bunch open;open.chIndex=channel;open.chType=kChTypeActor;open.reliable=true;open.open=true;open.hasMustBeMappedGuids=true;
    if(!queueBunch(open,[&](BitWriter&w){game::inventory::u16(w,1);w.writeIntPacked(archetype);game::training::pickupInitial(w,actor,archetype,position.x,position.y,position.z,yaw);}))return false;
    game::inventory::ItemId id;id.type=1;id.specific=itemId;id.instance=instance;id.avatar=weapon.avatarId;id.avatar=weapon.avatarId;
    Bunch properties;properties.chIndex=channel;properties.chType=kChTypeActor;properties.reliable=true;
    if(!queueBunch(properties,[&](BitWriter&w){BitWriter body(512);game::training::pickupProperties(body,id,1);game::weapon::content(w,body,true);}))return false;
    Bunch retired;retired.chIndex=weapon.channel;retired.chType=kChTypeActor;retired.reliable=true;retired.close=true;
    if(!queueBunch(retired,[](BitWriter&){}))return false;
    if(!sendTrainingDestroyWeaponRpc(slot,itemId,instance))return false;
    trainingWeapons_.erase(slot);
    game::inventory::Item removed;removed.id={0,false,false,0,0,0};removed.count=0;removed.maxCount=0;
    game::inventory::Item owner;buildTrainingRootItem(owner,slot,nullptr);
    BitWriter delta(4096);game::inventory::delta(delta,trainingInventoryLength_,{{0,owner,2},{weapon.index,removed,0x7ffffe}});
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
    if(!queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());}))return false;
    trainingPickupItems_[actor]=itemId;trainingPickupQuantities_[actor]=1;trainingPickupChannels_[actor]=channel;trainingDroppedWeapons_[actor]={slot,weapon};
    if(trainingWeaponGuid_==weapon.actor){trainingWeaponGuid_=0;trainingWeaponItemId_=0;trainingWeaponInstance_=0;trainingMagazine_=0;trainingClipId_=0;
        if(switchAfterDrop&&!trainingWeapons_.empty()){
            const auto nextIt=trainingWeapons_.begin();
            const unsigned nextSlot=nextIt->first=="MainSlot1"?1:nextIt->first=="MainSlot2"?2:nextIt->first=="SubSlot"?3:4;
            if(!selectTrainingWeapon(nextIt->second.actor)||!switchTrainingWeapon(nextSlot,true,true))return false;
        }else if(switchAfterDrop&&!switchTrainingWeapon(0,true,true))return false;
    }
    if(testFfaDropRegister_){
        const auto shared=testFfaDropRegister_(itemId,1,position.x,position.y,position.z,-1.f,weapon.magazine,weapon.fireMode,yaw);
        if(!shared){ogbg::log::error("inventory","weapon drop could not be registered in the shared match");return false;}
        testFfaItems_[*shared]={actor,1};ffaWeaponPickupState_[actor]={weapon.magazine,weapon.fireMode};
    }
    ogbg::log::info("inventory","weapon dropped; actor="+std::to_string(actor)+" item="+std::to_string(itemId)+" slot="+slot+" clip="+std::to_string(weapon.magazine)+" yaw="+std::to_string(yaw));return flush();
}

bool UeNetConnection::restoreTrainingGroundWeapon(std::uint32_t target,const std::string& requestedSlot){
    if(trainingRestoredAmmoActor_)return false;
    auto found=trainingDroppedWeapons_.find(target);if(found==trainingDroppedWeapons_.end())return false;
    auto drop=found->second;const auto* rifle=game::training::rifle(drop.weapon.itemId);const auto* definition=game::training::itemDefinition(drop.weapon.itemId);if(!rifle||!definition)return false;
    const char* fixed=definition->subtype==106?"SubSlot":definition->subtype==108?"MeleeSlot":nullptr;
    const auto slot=fixed ? std::string(fixed) : primaryPickupSlot(requestedSlot);
    if(!fixed&&slot!="MainSlot1"&&slot!="MainSlot2")return false;
    const auto previous=trainingWeapons_.find(slot);
    const auto replacementAttachments=previous==trainingWeapons_.end()
        ? std::map<int,TrainingWeapon::Attachment>{} : previous->second.attachments;
    const bool swapping=previous!=trainingWeapons_.end();
    if(fixed&&swapping)return false;
    const bool indexInUse=std::any_of(trainingWeapons_.begin(),trainingWeapons_.end(),[&](const auto& owned){
        return owned.second.index==drop.weapon.index;
    });
    if(swapping){
        drop.weapon.index=previous->second.index;
        if(!spawnTrainingGroundWeapon(previous->second.instance,previous->second.itemId,false))return false;
    }else if(indexInUse){
        if(trainingNextAmmoIndex_>=256)return false;
        drop.weapon.index=trainingNextAmmoIndex_++;
    }
    const bool equipNow = swapping || !trainingWeaponGuid_ || trainingWeaponHolstered_ ||
                          (!trainingReloading_ && !trainingFiring_);
    const auto package=objectIds_.named(0,rifle->package,false),archetype=objectIds_.named(package,rifle->archetype,false),mesh=objectIds_.named(playerObjects_.pawn,"CharacterMesh0",true);
    if(!package||!archetype||!mesh)return false;
    if(std::getenv("LITE_CPP_TEST_DROP_RESTORE_PACKET")){if(!flush())return false;trainingDropNextRestorePacketForTest_=true;}
    Bunch exp;exp.chIndex=2;exp.chType=kChTypeActor;exp.reliable=true;exp.hasPackageMapExports=true;
    if(!queueBunch(exp,[=](BitWriter&w){w.writeBit(0);w.writeUInt32(2);w.writeIntPacked(archetype);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(rifle->package);w.writeUInt32(0);w.writeString(rifle->archetype);w.writeUInt32(rifle->checksum);w.writeIntPacked(mesh);w.writeUInt8(7);w.writeIntPacked(playerObjects_.pawn);w.writeUInt8(6);w.writeString("CharacterMesh0");w.writeUInt32(3360587748u);}))return false;
    game::weapon::State state;state.actor=drop.weapon.actor;state.archetype=archetype;state.pawn=playerObjects_.pawn;state.mesh=mesh;
    auto gun=game::inventory::trainingItem(*definition,drop.weapon.instance,1);gun.id.avatar=drop.weapon.avatarId;gun.unique=true;gun.equipped=equipNow;state.id=gun.id;state.playerName="CppUnmodified";state.slot=slot;state.magazineCapacity=rifle->capacity;state.fireModes=rifle->fireModes>=0?rifle->fireModes:game::training::defaultFireModes(rifle->itemId);state.fireMode=drop.weapon.fireMode;state.shootWeapon=rifle->ammoId!=0;state.operation=++trainingWeaponOperation_;
    state.heldAttachment=equipNow;
    state.autoUse=equipNow;
    Bunch open;open.chIndex=drop.weapon.channel;open.chType=kChTypeActor;open.reliable=true;open.open=true;open.hasMustBeMappedGuids=true;
    if(!queueBunch(open,[&](BitWriter&w){game::inventory::u16(w,1);w.writeIntPacked(archetype);game::weapon::initial(w,state);}))return false;
    Bunch properties;properties.chIndex=drop.weapon.channel;properties.chType=kChTypeActor;properties.reliable=true;
    if(!queueBunch(properties,[&](BitWriter&w){BitWriter body(4096);game::weapon::properties(body,state);game::weapon::content(w,body,true);game::weapon::initialAttachments(w,state.id.specific,state.id.instance);}))return false;
    game::inventory::ItemId parent;parent.instance=playerObjects_.inventoryInstance;parent.type=1073741825;parent.specific=1;gun.associationCount=1;gun.associations.push_back({0,"Parent",parent,0});
    game::inventory::Item owner;buildTrainingRootItem(owner,slot,&gun.id);
    const auto length=(std::max)(trainingInventoryLength_,static_cast<std::uint16_t>(drop.weapon.index+1));
    BitWriter delta(4096);game::inventory::delta(delta,length,{{0,owner,2},{drop.weapon.index,gun,0x7ffffe}});
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;bag.hasMustBeMappedGuids=true;
    if(!queueBunch(bag,[&](BitWriter&w){game::inventory::u16(w,1);w.writeIntPacked(playerObjects_.backpackClass);w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(0);w.writeIntPacked(playerObjects_.backpackClass);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());}))return false;
    if(rifle->stateModulus&&!queueBunch(properties,[&](BitWriter&w){for(auto value:{1u,5u,2u})game::weapon::freshState(w,value,rifle->stateModulus);}))return false;
    drop.weapon.fireMode=state.fireMode;drop.weapon.attachments.clear();
    ++drop.weapon.clipId;
    trainingInventoryLength_=length;
    trainingWeapons_[slot]=drop.weapon;
    if(equipNow&&!selectTrainingWeapon(drop.weapon.actor))return false;
    if(!transferTrainingReplacementAttachments(replacementAttachments,drop.weapon.actor))return false;
    if(!queueTrainingMagazine(drop.weapon.channel,drop.weapon.magazine,drop.weapon.clipId))return false;
    const auto channel=trainingPickupChannels_.find(target);if(channel!=trainingPickupChannels_.end()){Bunch close;close.chIndex=channel->second;close.chType=kChTypeActor;close.reliable=true;close.close=true;if(!queueBunch(close,[](BitWriter&){}))return false;trainingPickupChannels_.erase(channel);}
    trainingPickupItems_.erase(target);trainingPickupQuantities_.erase(target);trainingDroppedWeapons_.erase(found);
    const unsigned switchSlot=equipNow ? (slot=="MainSlot1"?1:slot=="MainSlot2"?2:slot=="SubSlot"?3:4) : 0;
    const bool deferSwitch=std::getenv("LITE_CPP_TEST_RESTORE_SWITCH_ACK")&&rifle->ammoId;
    if((!deferSwitch&&switchSlot&&!switchTrainingWeapon(switchSlot,true,true))||!flush())return false;
    if(deferSwitch){
        if(!snapshotReliableBarrier(trainingRestoredAmmoBarrier_)){close("restored weapon acknowledgement barrier is empty");return false;}
        trainingRestoredAmmoActor_=drop.weapon.actor;trainingRestoredSwitchSlot_=switchSlot;
    }
    ogbg::log::info("inventory","dropped weapon restored; item="+std::to_string(drop.weapon.itemId)+" slot="+slot+" storedClip="+std::to_string(drop.weapon.magazine)+" activeClip="+std::to_string(trainingMagazine_));return true;
}

bool UeNetConnection::setTrainingAmmoCount(int itemId,int quantity){
    const auto* spec=game::inventory::ammoDefinition(itemId);if(!spec||quantity<0)return false;
    const bool normal556=itemId==303001;auto stack=trainingExtraStacks_.find(itemId);
    const bool fresh=!normal556&&stack==trainingExtraStacks_.end();
    if(fresh&&(!quantity||trainingNextAmmoIndex_>=256))return false;
    const auto index=normal556?trainingAmmoIndex_:fresh?trainingNextAmmoIndex_:stack->second.index;
    const auto length=(std::max)(trainingInventoryLength_,static_cast<std::uint16_t>(index+1));
    game::inventory::Item item;
    if(quantity>0)item=normal556?game::inventory::ammo556(1002,quantity):game::inventory::ammo(*spec,1003+index,quantity);
    else{item.id.validInstance=false;item.id.validItem=false;item.id.instance=0;item.id.type=0;item.id.specific=0;item.count=0;item.maxCount=0;}
    std::vector<game::inventory::Update> updates;
    if(fresh){game::inventory::Item root;buildTrainingRootItem(root);updates.push_back({0,root,2});}
    updates.push_back({index,item,0x7ffffe});
    BitWriter delta(kMaxBunchDataBits - 128);
    game::inventory::delta(delta,length,updates);
    if(delta.isError())return false;
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
    if(!queueBunch(bag,[&](BitWriter& w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());}))return false;
    if(normal556)trainingAmmoReserve_=quantity;
    else if(fresh){trainingExtraStacks_.emplace(itemId,TrainingExtraStack{index,quantity});++trainingNextAmmoIndex_;}
    else stack->second.count=quantity;
    trainingInventoryLength_=length;return true;
}

bool UeNetConnection::testApproachFfaItem(std::size_t spawner){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_FFA_WORLD_LOOT")||!std::getenv("LITE_CPP_TEST_REMOTE_FIXTURE")||
       !nativePlayer_||!trainingHasClientMove_||spawner>=game::ffa::kPeriverkaRandomSpawners.size())return false;
    if(!testFfaItems_.count(spawner))return false;
    const auto& point=game::ffa::kPeriverkaRandomSpawners[spawner];
    // Test positioning only. Pickup must still originate from client input.
    periverkaTestPosition_[0]=point.x-75.f;
    periverkaTestPosition_[1]=point.y;
    periverkaTestPosition_[2]=point.z+100.f;
    periverkaTestMovePending_=true;periverkaFightSpawnPending_=true;
    return true;
}

bool UeNetConnection::testFfaItemPickup(std::size_t spawner,int count){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!std::getenv("LITE_CPP_TEST_FFA_WORLD_LOOT")||!std::getenv("LITE_CPP_TEST_DROP_FIXTURE_COMMAND")||!testFfaItemClaim_)return false;
    const auto entry=testFfaItems_.find(spawner);if(entry==testFfaItems_.end())return false;
    const auto target=entry->second.actor;
    const auto id=trainingPickupItems_.find(target),quantity=trainingPickupQuantities_.find(target);
    if(id==trainingPickupItems_.end()||quantity==trainingPickupQuantities_.end()||count<=0||count>quantity->second)return false;
    if(trainingPickupFittingCount(id->second,count)!=count)return false;
    const auto actor=entry->second.actor;const auto generation=entry->second.generation;
    return testFfaItemClaim_(spawner,generation,count,[&]{return grantFfaWorldItem(actor,count);});
}

bool UeNetConnection::grantFfaWorldItem(std::uint32_t target,int requested,const std::string& requestedSlot){
    const auto entry=trainingPickupItems_.find(target);if(entry==trainingPickupItems_.end())return false;
    const int itemId=entry->second;
    if(game::inventory::ammoDefinition(itemId))return restoreTrainingGroundAmmo(target,requested);
    const auto* definition=game::training::itemDefinition(itemId);if(!definition)return false;
    if(definition->type==1){
        if(trainingDroppedWeapons_.count(target))return restoreTrainingGroundWeapon(target,requestedSlot);
        return grantTrainingWeapon(target,requestedSlot);
    }
    if(itemId>=602001&&itemId<=602004)return grantTrainingGrenade(target,itemId,requested,requestedSlot=="GrenadeSlot");
    return grantTrainingLooseItem(target,requested);
}

game::ffa::DeathBoxLoot UeNetConnection::ffaDeathBoxInventory() const{
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    game::ffa::DeathBoxLoot loot;
    for(const auto& entry:trainingWeapons_){
        const auto& weapon=entry.second;
        loot.items.push_back({weapon.itemId,1,-1.f,
            weapon.actor==trainingWeaponGuid_?trainingMagazine_:weapon.magazine,weapon.fireMode});
    }
    if(trainingAmmoReserve_>0)loot.items.push_back({303001,trainingAmmoReserve_});
    for(const auto& [item,stack]:trainingExtraStacks_)
        if(stack.count>0)loot.items.push_back({item,stack.count});
    for(const auto& [index,item]:trainingUniqueItems_){
        const auto durability=trainingEquipmentDurability_.find(index);
        if(durability!=trainingEquipmentDurability_.end()&&durability->second<=0.f)continue;
        loot.items.push_back({item,1,durability==trainingEquipmentDurability_.end()?-1.f:durability->second});
    }
    return loot;
}

bool UeNetConnection::updateFfaDeathBoxAutoPickup(const float* newLootPosition) {
    if ((!newLootPosition && !ffaDeathBoxAutoPickupBlocked_ && testFfaDeathBoxes_.empty()) ||
        closed_ || !trainingHasClientMove_ || !std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")) return true;

    // Enter beyond the crate's pickup range and use a larger exit radius so
    // small movements at the boundary don't flicker the stock pickup mode.
    const float radius = ffaDeathBoxAutoPickupBlocked_ ? 700.f : 600.f;
    const auto nearby = [&](const float* origin) {
        const float dx = origin[0] - trainingClientLocation_[0];
        const float dy = origin[1] - trainingClientLocation_[1];
        const float dz = origin[2] - trainingClientLocation_[2];
        return dx * dx + dy * dy + dz * dz <= radius * radius;
    };
    const bool block = (newLootPosition && nearby(newLootPosition)) ||
        std::any_of(testFfaDeathBoxes_.begin(), testFfaDeathBoxes_.end(), [&](const auto& entry) {
            return entry.second.hasLoot && nearby(entry.second.origin);
        });
    if (block == ffaDeathBoxAutoPickupBlocked_) return true;

    Bunch update;
    update.chIndex = 5; // the owning client's GameState
    update.chType = kChTypeActor;
    update.reliable = true;
    if (!queueBunch(update, [&](BitWriter& w) {
        BitWriter props(32);
        props.writeBit(0);
        props.writeIntPacked(32); // STExtraGameStateBase.bForbitAutoPick
        props.writeBit(block);
        props.writeIntPacked(0);
        game::weapon::content(w, props, true);
    })) return false;
    ffaDeathBoxAutoPickupBlocked_ = block;
    ffaDeathBoxAutoPickupSequence_ = block ? outReliable_[update.chIndex] : 0;
    return true;
}

bool UeNetConnection::testSyncFfaDeathBox(std::uint64_t id,const float (&position)[3],
                                         const game::ffa::DeathBoxLoot& loot){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!nativePlayer_||(!trainingHasClientMove_&&!observerOnly_)||closed_||!id)return false;
    auto found=testFfaDeathBoxes_.find(id);
    if(found!=testFfaDeathBoxes_.end()&&found->second.lootRevision==loot.revision)return true;
    std::vector<game::ffa::DeathBoxEntry> visible;
    for(std::size_t index=0;index<loot.items.size();++index)
        if(loot.items[index].count>0&&game::training::itemDefinition(loot.items[index].itemId))
            visible.push_back({static_cast<std::uint16_t>(index+1),&loot.items[index]});
    if(!visible.empty()&&!updateFfaDeathBoxAutoPickup(position))return false;

    const bool battleRoyale = std::getenv("LITE_CPP_MATCH_ERANGEL_BR") != nullptr;
    if(found==testFfaDeathBoxes_.end()){
        const int listChannel=allocateTrainingPickupChannel();
        const int boxChannel=listChannel?allocateTrainingPickupChannel(listChannel):0;
        if(!listChannel||!boxChannel)return false;
        if(!validItemPosition(position))return false;
        const char* boxPackage=loot.supplyDrop ? "/Game/BluePrints/PickUp/Special/AirDropInnerBox" :
            "/Game/BluePrints/PickUp/Special/PlayerDeadInventoryBox";
        const char* boxTemplate=loot.supplyDrop ? "Default__AirDropInnerBox_C" : "Default__PlayerDeadInventoryBox_C";
        constexpr const char* listPackage="/Script/ShadowTrackerExtra";
        constexpr const char* listTemplate="Default__PickUpListWrapperActor";

        const auto exportTemplate=[&](const char* packageName,const char* templateName){
            const auto package=objectIds_.named(0,packageName,false);
            const auto archetype=objectIds_.named(package,templateName,false);
            Bunch exports;exports.chIndex=2;exports.chType=kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;
            if(!package||!archetype||!queueBunch(exports,[&](BitWriter&w){
                w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(archetype);w.writeUInt8(5);
                w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(packageName);
                w.writeUInt32(0);w.writeString(templateName);w.writeUInt32(0);
            }))return 0u;
            return archetype;
        };

        const auto listType=exportTemplate(listPackage,listTemplate);
        const auto boxType=exportTemplate(boxPackage,boxTemplate);
        game::ffa::DeathBoxBase box;
        box.listChannel=listChannel;
        box.channel=boxChannel;
        box.listActor=objectIds_.named(0,"DeathBoxContents_"+std::to_string(id),true);
        box.actor=objectIds_.named(0,"FfaDeathBox_"+std::to_string(id),true);
        if(!listType||!boxType||!box.actor||!box.listActor)return false;
        for(int i=0;i<3;++i)box.origin[i]=std::round(position[i]*10.f)/10.f;
        box.component=objectIds_.named(box.actor,"Box",true);

        Bunch open;open.chIndex=box.listChannel;open.chType=kChTypeActor;
        open.open=true;open.reliable=true;open.hasMustBeMappedGuids=true;
        if(!queueBunch(open,[&](BitWriter&w){
            game::inventory::u16(w,1);w.writeIntPacked(listType);
            game::training::pickupInitial(w,box.listActor,listType,position[0],position[1],position[2]);
            BitWriter body(1024);body.writeBit(0);
            body.writeIntPacked(8);body.writeBit(false); // bHidden
            body.writeIntPacked(20);body.writeBit(battleRoyale); // bIsInBox
            if (battleRoyale) {
                body.writeIntPacked(22);body.writeInt32(static_cast<int>(visible.size())); // Count
                if (!loot.ownerName.empty()) {
                    body.writeIntPacked(30);game::inventory::name(body,loot.ownerName); // OwnerName
                }
            }
            body.writeIntPacked(0);game::weapon::content(w,body,true);
        }))return false;
        open.chIndex=box.channel;
        if(!queueBunch(open,[&](BitWriter&w){
            game::inventory::u16(w,1);w.writeIntPacked(boxType);
            game::training::pickupInitial(w,box.actor,boxType,position[0],position[1],position[2]);
            BitWriter body(1024);body.writeBit(0);
            // The native collision default keeps the tomb stationary and passable.
            body.writeIntPacked(21);body.writeIntPacked(box.listActor); // ListWrapperActor
            if (battleRoyale && !loot.ownerName.empty()) {
                body.writeIntPacked(23);game::inventory::name(body,loot.ownerName); // TombName
            }
            body.writeIntPacked(0);game::weapon::content(w,body,true);
        }))return false;
        found=testFfaDeathBoxes_.emplace(id,box).first;
    }

    auto& box=found->second;
    Bunch update;update.chIndex=box.listChannel;update.chType=kChTypeActor;update.reliable=true;
    constexpr std::size_t chunk=16;
    for(std::size_t first=0;;first+=chunk){
        const auto end=(std::min)(visible.size(),first+chunk);
        if(!queueBunch(update,[&](BitWriter&w){
            BitWriter body(kMaxBunchDataBits);game::ffa::writeDeathBoxLoot(body,box.listActor,visible,first,end);
            game::weapon::content(w,body,true);
        }))return false;
        if(end==visible.size())break;
    }
    if (battleRoyale) {
        // A large crate can still arrive via the chunked property updates above.
        // When the snapshot fits, also use the native inventory panel refresh.
        BitWriter args(kMaxBunchDataBits-64);
        game::ffa::writeDeathBoxSnapshot(args,box.listActor,visible);
        if (!args.isError() && !queueBunch(update,[&](BitWriter& writer) {
            BitWriter rpc(kMaxBunchDataBits-16);
            // PickUpListWrapperActor inherits 24 fields and has three own fields.
            rpc.writeIntWrapped(25,27); // RPC_Broadcast_ForceSyncAllData
            rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));
            rpc.serializeBits(args.data(),args.numBits());
            game::weapon::content(writer,rpc,false);
        })) return false;
    }
    box.lootRevision=loot.revision;
    box.hasLoot=!visible.empty();
    return flush();
}

bool UeNetConnection::grantFfaDeathBoxItem(const game::ffa::DeathBoxItem& item,int count,const std::string& slot){
    constexpr std::uint32_t target=0xfffffff4u;
    if(trainingPickupItems_.count(target)||trainingPickupQuantities_.count(target))return false;
    const auto* definition=game::training::itemDefinition(item.itemId);
    if(!definition||count<=0)return false;
    std::uint32_t attachmentActor=0;
    if(definition->type==2&&!slot.empty()){
        const auto weapon=trainingWeapons_.find(slot);
        if(weapon==trainingWeapons_.end()||!game::training::attachmentCompatible(item.itemId,weapon->second.itemId))return false;
        attachmentActor=weapon->second.actor;
    }
    if(!attachmentActor&&trainingPickupFittingCount(item.itemId,count)!=count&&definition->type!=1)return false;
    trainingPickupItems_[target]=item.itemId;
    trainingPickupQuantities_[target]=count;
    if(item.durability>=0.f)trainingPickupDurability_[target]=item.durability;
    if(item.magazine>=0)ffaWeaponPickupState_[target]={item.magazine,item.fireMode};
    const auto instance=1003+trainingNextAmmoIndex_;
    bool granted=false;
    if(game::inventory::ammoDefinition(item.itemId)){
        const auto stack=trainingExtraStacks_.find(item.itemId);
        const int reserve=item.itemId==303001?trainingAmmoReserve_:
            (stack==trainingExtraStacks_.end()?0:stack->second.count);
        if(count<=(std::numeric_limits<int>::max)()-reserve)
            granted=setTrainingAmmoCount(item.itemId,reserve+count);
    }else if (definition->type==1 && std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")) {
        granted=grantTrainingWeapon(target,slot,false,true);
    }else granted=grantFfaWorldItem(target,count,slot);
    trainingPickupItems_.erase(target);
    trainingPickupQuantities_.erase(target);
    trainingPickupDurability_.erase(target);
    ffaWeaponPickupState_.erase(target);
    if(granted){
        if(!attachmentActor||!equipTrainingAttachment(instance,item.itemId,attachmentActor))
            sendTrainingItemSound(item.itemId,game::training::ItemSoundOperation::Pickup);
        ogbg::log::info("inventory","death-box item collected; item="+std::to_string(item.itemId)+" count="+std::to_string(count));
    }
    return granted;
}

bool UeNetConnection::testRemoveFfaDeathBox(std::uint64_t id){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto it=testFfaDeathBoxes_.find(id);if(it==testFfaDeathBoxes_.end())return true;
    Bunch close;close.chIndex=it->second.channel;close.chType=kChTypeActor;close.reliable=true;close.close=true;
    if(!queueBunch(close,[](BitWriter&){}))return false;
    close.chIndex=it->second.listChannel;
    if(!queueBunch(close,[](BitWriter&){}))return false;
    testFfaDeathBoxes_.erase(it);return true;
}

bool UeNetConnection::testRemoveFfaItem(std::size_t spawner){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto entry=testFfaItems_.find(spawner);if(entry==testFfaItems_.end())return true;
    const auto actor=entry->second.actor;
    const auto channel=trainingPickupChannels_.find(actor);
    if(channel!=trainingPickupChannels_.end()){
        // Clear the interactive ground row before destroying the actor.
        const auto item=trainingPickupItems_.find(actor);
        const auto* definition=item==trainingPickupItems_.end()?nullptr:game::training::itemDefinition(item->second);
        if(definition&&definition->type==5&&!setTrainingStaticPickupQuantity(actor,0))return false;
        Bunch close;close.chIndex=channel->second;close.chType=kChTypeActor;close.reliable=true;close.close=true;
        if(!queueBunch(close,[](BitWriter&){}))return false;
        trainingPickupChannels_.erase(channel);
    }
    trainingDroppedAmmo_.erase(actor);trainingDroppedItems_.erase(actor);trainingPickupItems_.erase(actor);trainingPickupQuantities_.erase(actor);trainingPickupDurability_.erase(actor);testFfaItems_.erase(entry);ffaWeaponPickupState_.erase(actor);trainingDroppedWeapons_.erase(actor);
    return true;
}

bool UeNetConnection::testSyncFfaItem(std::size_t spawner,std::uint64_t generation,int itemId,int count,float x,float y,float z,float savedDurability,int magazine,int fireMode,std::uint16_t yaw){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if((!std::getenv("LITE_CPP_TEST_FFA_WORLD_LOOT")&&!std::getenv("LITE_CPP_MATCH_ERANGEL_BR"))||
       !nativePlayer_||(!trainingHasClientMove_&&!observerOnly_)||closed_||count<=0)return false;
    const auto* definition=game::training::itemDefinition(itemId);if(!definition)return false;
    const auto* ammoAsset=game::training::ammoPickupAsset(itemId);const auto* ammoSpec=game::inventory::ammoDefinition(itemId);
    const auto* weaponSpec=definition->type==1?game::training::rifle(itemId):nullptr;
    const std::string weaponPackage=weaponSpec?game::training::weaponPickupPackage(*weaponSpec):"";
    const char* itemPackage=weaponSpec?weaponPackage.c_str():game::training::itemPickupPackage(itemId);
    if(definition->type==1&&(count!=1||!game::training::resolveGroundWeaponState(weaponSpec,magazine,fireMode)))return false;
    if((ammoSpec?!ammoAsset:!itemPackage)||count>(ammoSpec?ammoSpec->stack:(std::max)(1,definition->maxCount))||
       !std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z))return false;
    const std::string packageName=ammoSpec?ammoAsset->package:itemPackage;
    const std::string archetypeName=ammoSpec?ammoAsset->archetype:"Default__"+packageName.substr(packageName.find_last_of('/')+1)+"_C";
    auto existing=testFfaItems_.find(spawner);
    if(existing!=testFfaItems_.end()&&existing->second.generation!=generation){
        if(!testRemoveFfaItem(spawner))return false;existing=testFfaItems_.end();
    }
    if(existing!=testFfaItems_.end()){
        const auto actor=existing->second.actor;const auto id=trainingPickupItems_.find(actor),quantity=trainingPickupQuantities_.find(actor);
        if(id==trainingPickupItems_.end()||quantity==trainingPickupQuantities_.end()){testFfaItems_.erase(existing);return false;}
        if(id->second!=itemId)return false;
        if(quantity->second==count)return true;
        const auto channel=trainingPickupChannels_.find(actor);if(channel==trainingPickupChannels_.end())return false;
        Bunch update;update.chIndex=channel->second;update.chType=kChTypeActor;update.reliable=true;
        if(!queueBunch(update,[&](BitWriter&w){BitWriter props(64);props.writeBit(0);props.writeIntPacked(22);props.writeInt32(count);props.writeIntPacked(0);game::weapon::content(w,props,true);}))return false;
        if(auto drop=trainingDroppedAmmo_.find(actor);drop!=trainingDroppedAmmo_.end())drop->second.count=count;
        if(auto drop=trainingDroppedItems_.find(actor);drop!=trainingDroppedItems_.end())drop->second.count=count;
        trainingPickupQuantities_[actor]=count;return true;
    }
    const int channel=allocateTrainingPickupChannel();
    if(!channel)return false;
    const auto package=objectIds_.named(0,packageName,false),archetype=objectIds_.named(package,archetypeName,false);
    const auto actor=objectIds_.named(0,"FfaItem_"+std::to_string(spawner)+"_"+std::to_string(generation),true);
    if(!package||!archetype||!actor)return false;
    Bunch exports;exports.chIndex=2;exports.chType=kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;
    if(!queueBunch(exports,[&](BitWriter&w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(archetype);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(packageName);w.writeUInt32(0);w.writeString(archetypeName);w.writeUInt32(0);}))return false;
    Bunch open;open.chIndex=channel;open.chType=kChTypeActor;open.reliable=true;open.open=true;open.hasMustBeMappedGuids=true;
    if(!queueBunch(open,[&](BitWriter&w){game::inventory::u16(w,1);w.writeIntPacked(archetype);game::training::pickupInitial(w,actor,archetype,x,y,z,yaw);}))return false;
    game::inventory::ItemId id;id.type=definition->type;id.specific=itemId;id.instance=(std::uint64_t(1)<<32)|actor;
    Bunch props;props.chIndex=channel;props.chType=kChTypeActor;props.reliable=true;
    const int maximumDurability=game::training::equipmentMaxDurability(itemId);
    const float durability=savedDurability>=0.f?savedDurability:(maximumDurability>0?static_cast<float>(maximumDurability):-1.f);
    if(!queueBunch(props,[&](BitWriter&w){BitWriter data(2048);game::training::pickupProperties(data,id,count,durability);game::weapon::content(w,data,true);}))return false;
    trainingPickupItems_[actor]=itemId;trainingPickupQuantities_[actor]=count;trainingPickupChannels_[actor]=channel;
    if(durability>=0.f)trainingPickupDurability_[actor]=durability;
    if(ammoSpec)trainingDroppedAmmo_[actor]={itemId,count};
    testFfaItems_[spawner]={actor,generation};
    if(weaponSpec)ffaWeaponPickupState_[actor]={magazine,fireMode};
    return true;
}

bool UeNetConnection::spawnTrainingGroundAmmo(std::uint64_t instance,int itemId,int quantity,bool consume){
    if(!std::getenv("LITE_CPP_TEST_DROP_AMMO")||!trainingHasClientMove_||quantity<=0)return false;
    const auto* rifle=game::training::rifle(trainingWeaponItemId_);
    if(consume&&trainingReloading_&&rifle&&rifle->ammoId==itemId)return false;
    const auto* asset=game::training::ammoPickupAsset(itemId);const auto* spec=game::inventory::ammoDefinition(itemId);
    if(!asset||!spec)return false;
    const auto stack=trainingExtraStacks_.find(itemId);const bool normal556=itemId==303001;
    const int held=normal556?trainingAmmoReserve_:stack==trainingExtraStacks_.end()?0:stack->second.count;
    if(consume){
        if(!normal556&&stack==trainingExtraStacks_.end())return false;
        const std::uint64_t expected=normal556?1002:1003+stack->second.index;
        if(instance!=expected||quantity>held)return false;
    }
    if(!validItemPosition(trainingClientLocation_))return false;
    // Rounds unloaded by a weapon drop go at the player's feet so they
    // cannot overlap and take pickup focus away from the weapon.
    const auto [x,y,z]=trainingDropLocation(consume);
    const auto package=objectIds_.named(0,asset->package,false),archetype=objectIds_.named(package,asset->archetype,false);
    const int channel=allocateTrainingPickupChannel();
    if(!channel)return false;
    const auto actor=objectIds_.named(0,"TrainingAmmoDrop_"+std::to_string(++trainingPickupActorSerial_),true);
    if(!package||!archetype||!actor)return false;
    Bunch exports;exports.chIndex=2;exports.chType=kChTypeActor;exports.reliable=true;exports.hasPackageMapExports=true;
    if(!queueBunch(exports,[=](BitWriter& w){w.writeBit(0);w.writeUInt32(1);w.writeIntPacked(archetype);w.writeUInt8(5);w.writeIntPacked(package);w.writeUInt8(5);w.writeIntPacked(0);w.writeString(asset->package);w.writeUInt32(0);w.writeString(asset->archetype);w.writeUInt32(0);}))return false;
    Bunch open;open.chIndex=channel;open.chType=kChTypeActor;open.reliable=true;open.open=true;open.hasMustBeMappedGuids=true;
    if(!queueBunch(open,[&](BitWriter& w){game::inventory::u16(w,1);w.writeIntPacked(archetype);game::training::pickupInitial(w,actor,archetype,x,y,z);}))return false;
    game::inventory::ItemId id;id.type=3;id.specific=itemId;id.instance=(std::uint64_t(1)<<32)|actor;
    Bunch properties;properties.chIndex=channel;properties.chType=kChTypeActor;properties.reliable=true;
    if(!queueBunch(properties,[&](BitWriter& w){BitWriter body(512);game::training::pickupProperties(body,id,quantity);game::weapon::content(w,body,true);}))return false;
    if(consume&&!setTrainingAmmoCount(itemId,held-quantity)){Bunch undo;undo.chIndex=channel;undo.chType=kChTypeActor;undo.reliable=true;undo.close=true;queueBunch(undo,[](BitWriter&){});flush();return false;}
    trainingPickupItems_[actor]=itemId;trainingPickupQuantities_[actor]=quantity;trainingPickupChannels_[actor]=channel;
    trainingDroppedAmmo_[actor]={itemId,quantity};
    if(!flush())return false;
    if(testFfaDropRegister_){
        const auto shared=testFfaDropRegister_(itemId,quantity,x,y,z,-1.f,-1,-1,0);
        if(!shared){ogbg::log::error("inventory","player drop could not be registered in the shared match");return false;}
        testFfaItems_[*shared]={actor,1};
    }
    ogbg::log::info("inventory","experimental ammunition drop sent; actor="+std::to_string(actor)+" item="+std::to_string(itemId)+" count="+std::to_string(quantity));return true;
}

bool UeNetConnection::restoreTrainingGroundAmmo(std::uint32_t target,int quantity){
    auto drop=trainingDroppedAmmo_.find(target);if(drop==trainingDroppedAmmo_.end())return false;
    const auto channel=trainingPickupChannels_.find(target);if(channel==trainingPickupChannels_.end())return false;
    const auto stack=trainingExtraStacks_.find(drop->second.itemId);const bool normal556=drop->second.itemId==303001;
    const int held=normal556?trainingAmmoReserve_:(stack==trainingExtraStacks_.end()?0:stack->second.count);
    const int amount=quantity>0?quantity:drop->second.count;if(amount<=0||amount>drop->second.count)return false;
    if(amount>(std::numeric_limits<int>::max)()-held)return false;
    // Player-dropped ammunition normally already has a stack. A map-spawned
    // FFA pickup can be the first stack of this calibre in the inventory.
    if(!normal556&&stack==trainingExtraStacks_.end()){
        const auto* spec=game::inventory::ammoDefinition(drop->second.itemId);
        if(!spec||amount>spec->stack)return false; // Do not consume more than the first-stack grant can add.
    }
    const bool added=(!normal556&&stack==trainingExtraStacks_.end())?grantTrainingExtraAmmo(target,amount):setTrainingAmmoCount(drop->second.itemId,held+amount);
    if(!added)return false;
    const int remaining=drop->second.count-amount;
    // Mark the amount consumed before queuing the actor update. If the network
    // fails at this point the stale actor must not grant the rounds twice.
    drop->second.count=remaining;trainingPickupQuantities_[target]=remaining;
    Bunch actor;actor.chIndex=channel->second;actor.chType=kChTypeActor;actor.reliable=true;
    if(remaining){
        if(!queueBunch(actor,[&](BitWriter& w){BitWriter body(64);body.writeBit(0);body.writeIntPacked(22);body.writeInt32(remaining);body.writeIntPacked(0);game::weapon::content(w,body,true);}))return false;
    }else{
        actor.close=true;if(!queueBunch(actor,[](BitWriter&){}))return false;
        trainingPickupChannels_.erase(channel);trainingPickupItems_.erase(target);trainingPickupQuantities_.erase(target);trainingDroppedAmmo_.erase(drop);
    }
    ogbg::log::info("inventory","experimental ammunition pickup restored; target="+std::to_string(target)+" count="+std::to_string(amount)+" remaining="+std::to_string(remaining));return flush();
}

bool UeNetConnection::finishTrainingFirstAid(){
    const auto* spec=game::training::itemDefinition(trainingHealingItemId_);auto item=trainingExtraStacks_.find(trainingHealingItemId_);
    if(!spec||item==trainingExtraStacks_.end()||item->second.count<=0)return false;
    const bool boost=trainingHealingItemId_>=601001&&trainingHealingItemId_<=601003;
    const float newHealth=trainingHealingItemId_==601006?100.0f:(trainingHealingItemId_==601004||boost?trainingHealth_:75.0f);
    const float amount=trainingHealingItemId_==601001?40.0f:trainingHealingItemId_==601003?60.0f:100.0f;
    const float newBoost=boost?(std::min)(100.0f,trainingBoost_+amount):trainingBoost_;
    const int remaining=item->second.count-1;
    game::inventory::Item updated;
    if(remaining>0)updated=game::inventory::trainingItem(*spec,1003+item->second.index,remaining);
    else{updated.id={0,false,false,0,0,0};updated.count=0;updated.maxCount=0;}
    BitWriter delta(4096);game::inventory::delta(delta,trainingInventoryLength_,{{item->second.index,updated,0x7ffffe}});
    Bunch bag;bag.chIndex=2;bag.chType=kChTypeActor;bag.reliable=true;
    if(!queueBunch(bag,[&](BitWriter&w){w.writeBit(1);w.writeBit(0);w.writeIntPacked(playerObjects_.backpack);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(delta.numBits()));w.serializeBits(delta.data(),delta.numBits());}))return false;
    Bunch pawn;pawn.chIndex=trainingPawnChannel_;pawn.chType=kChTypeActor;pawn.reliable=true;
    if(!queueBunch(pawn,[&](BitWriter&w){BitWriter properties(128);properties.writeBit(0);if(boost){properties.writeIntPacked(67);properties.writeFloat(newBoost);}else{properties.writeIntPacked(72);properties.writeFloat(newHealth);}properties.writeIntPacked(0);game::weapon::content(w,properties,true);}))return false;
    if(remaining>0)item->second.count=remaining;else trainingExtraStacks_.erase(item);
    const int previousBoostPhase=trainingBoostPhase(trainingBoost_);
    trainingHealth_=newHealth;trainingBoost_=newBoost;trainingFirstAidPending_=false;
    if(boost){
        const auto now=std::chrono::steady_clock::now();
        if(trainingBoostNextTick_.time_since_epoch().count()==0)trainingBoostNextTick_=now+std::chrono::seconds(3);
        const int phase=trainingBoostPhase(newBoost);
        if(phase!=previousBoostPhase||trainingBoostHealNextTick_.time_since_epoch().count()==0)trainingBoostHealNextTick_=now+trainingBoostHealInterval(phase);
        if((phase>=3||previousBoostPhase>=3)&&!sendTrainingBoostSpeed(phase))return false;
    }
    if(trainingHealingItemId_==601004){
        // A new bandage can finish while the previous recovery is still pending.
        if(trainingBandageTicks_==0)trainingBandageNextTick_=std::chrono::steady_clock::now()+std::chrono::seconds(1);
        trainingBandageTicks_+=4;
    }
    if(!sendTrainingSkillState(-1,-1))return false;
    if(!sendTrainingHealNotify(false,true))return false;
    ogbg::log::info("inventory","experimental healing completed; item="+std::to_string(trainingHealingItemId_)+" health="+std::to_string(newHealth)+" remaining="+std::to_string(remaining));return true;
}

bool UeNetConnection::startTrainingAutoBandage(){
    const auto stack=trainingExtraStacks_.find(601004);
    const float projectedHealth=(std::min)(75.0f,trainingHealth_+2.5f*trainingBandageTicks_);
    if(!trainingAutoBandage_||stack==trainingExtraStacks_.end()||stack->second.count<=0||projectedHealth>=75.0f){trainingAutoBandage_=false;return true;}
    trainingHealingItemId_=601004;trainingFirstAidPending_=true;
    trainingFirstAidEnd_=std::chrono::steady_clock::now()+std::chrono::seconds(4);
    trainingUseHasStartLocation_=trainingHasClientMove_;
    trainingUseVehicleChannel_ = battleRoyaleVehicleChannel_;
    for(int i=0;i<3;++i)trainingUseStartLocation_[i]=trainingClientLocation_[i];
    if(!sendTrainingHealNotify(true)||!flush()||!sendTrainingSkillState(10,1)||!flush())return false;
    ogbg::log::info("inventory","automatic bandage started; item=601004");return true;
}

bool UeNetConnection::grantTrainingAmmo(std::uint32_t target,int requested){
    if(!std::getenv("LITE_CPP_TEST_AMMO")||trainingPickupItems_[target]!=303001)return false;
    // Actual Training 5.56mm table wrappers contain thirty rounds.
    const int quantity=requested>0?(std::min)(requested,30):30;
    if(quantity>(std::numeric_limits<int>::max)()-trainingAmmoReserve_)return false;
    trainingAmmoReserve_+=quantity;
    if(!sendTrainingAmmoInventory()){trainingAmmoReserve_-=quantity;return false;}
    flush();
    ogbg::log::info("ammo","5.56mm pickup accepted; quantity="+std::to_string(quantity)+" reserve="+std::to_string(trainingAmmoReserve_));return true;
}

bool UeNetConnection::sendTrainingMagazine(){
    return queueTrainingMagazine(trainingWeaponChannel_,trainingMagazine_,trainingClipId_);
}

bool UeNetConnection::queueTrainingMagazine(int channel,int clip,std::uint32_t clipId){
    Bunch b;b.chIndex=channel;b.chType=kChTypeActor;b.reliable=true;
    return queueBunch(b,[&](BitWriter&w){game::weapon::ammunition(w,clip,clipId);game::weapon::freshState(w,2);});
}

bool UeNetConnection::stopTrainingReload(){
    if(trainingReloading_&&!sendTrainingReloadState(false))return false;
    trainingReloading_=false;
    if(trainingHasReloadGraph_)trainingEndedGraph_=(std::max)(trainingEndedGraph_,trainingReloadGraph_);
    trainingHasReloadGraph_=false;
    return true;
}

bool UeNetConnection::sendTrainingReloadState(bool active){
    Bunch b;b.chIndex=trainingPawnChannel_;b.chType=kChTypeActor;b.reliable=true;
    return queueBunch(b,[&](BitWriter&w){
        BitWriter props(64);props.writeBit(0);props.writeIntPacked(87);props.writeInt32(active?264:8);props.writeIntPacked(0);game::weapon::content(w,props,true);
        BitWriter args(64);args.writeBit(active);if(active)args.writeIntPacked(trainingWeaponGuid_);
        BitWriter rpc(96);rpc.writeIntWrapped(112,172);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());game::weapon::content(w,rpc,false);
    });
}

void UeNetConnection::tickTrainingWeapon(){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    tickWorldActors();
    updateFfaDeathBoxAutoPickup();
    if(!closed_&&!bodieTableWeapons_.empty()){
        const auto now=std::chrono::steady_clock::now();
        for(auto& [target,due]:bodieTableWeapons_){
            if(due==std::chrono::steady_clock::time_point{}||now<due)continue;
            if(!setTrainingStaticPickupQuantity(target,1)){
                due=now+std::chrono::seconds(1);
                continue;
            }
            due={};
            ogbg::log::info("inventory","Bodie table weapon respawned; target="+std::to_string(target));
        }
    }
    // The original client's detach callback usually restores the previous
    // weapon. Finish the same transition if that callback never arrives.
    if (!closed_ && trainingThrowReleaseDue_ != std::chrono::steady_clock::time_point{} &&
        std::chrono::steady_clock::now() >= trainingThrowReleaseDue_ && !switchBackFromGrenade()) {
        close("grenade release completion failed");
        return;
    }
    if(trainingDelayedGrenade_&&std::chrono::steady_clock::now()>=trainingDelayedGrenadeDue_){
        int id=trainingDelayedGrenade_;auto actor=trainingDelayedGrenadeActor_;trainingDelayedGrenade_=0;trainingDelayedGrenadeActor_=0;
        const auto found=trainingGrenadeChannels_.find(id);const auto instance=trainingGrenadeActors_.find(id);
        if(trainingActiveGrenade_==id&&found!=trainingGrenadeChannels_.end()&&instance!=trainingGrenadeActors_.end()&&instance->second==actor){
            Bunch b;b.chIndex=found->second;b.chType=kChTypeActor;b.reliable=true;
            if(!queueBunch(b,[&](BitWriter&w){BitWriter body(64);body.writeBit(0);body.writeIntPacked(16);body.writeBit(1);body.writeIntPacked(0);game::weapon::content(w,body,true);})||!flush()){close("grenade activation failed");return;}
        }
    }
    if(nativePlayer_&&trainingHasClientMove_&&!closed_){
        // BP_FreeForAllGameMode StartEquipment: helmet, vest and backpack,
        // each level 1. Grant once after the player inventory exists.
        if (!periverkaStartingEquipmentApplied_ && ffaReadyLoadout_ && std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")) {
            periverkaStartingEquipmentApplied_ = true;
            if (!restoreFfaReadyLoadout() || !testRestoreFfaRespawnEquipment() ||
                !testRestoreFfaRespawnWeapons()) {
                close("FFA rejoin equipment restore failed");
                return;
            }
            ogbg::log::info("inventory", "Periverka rejoin equipment restored");
        }
        if(!periverkaStartingEquipmentApplied_&&std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")&&std::getenv("LITE_CPP_TEST_FFA_START_EQUIPMENT")){
            periverkaStartingEquipmentApplied_=true;
            constexpr std::uint32_t temporaryTarget=0xfffffff0u;
            if(trainingPickupItems_.count(temporaryTarget)||trainingPickupQuantities_.count(temporaryTarget)){close("FFA starting equipment target conflict");return;}
            constexpr std::array periverkaEquipment{502001,503001,501001};
            const bool bodieMatch=game::bodie::enabled();
            for(const int itemId : bodieMatch?game::bodie::kStartingEquipment:periverkaEquipment){
                trainingPickupItems_[temporaryTarget]=itemId;trainingPickupQuantities_[temporaryTarget]=1;
                const bool granted=grantTrainingLooseItem(temporaryTarget,1);
                trainingPickupItems_.erase(temporaryTarget);trainingPickupQuantities_.erase(temporaryTarget);
                if(!granted){close("FFA starting equipment grant failed");return;}
            }
            if (bodieMatch) {
                trainingPickupItems_[temporaryTarget]=602004;
                trainingPickupQuantities_[temporaryTarget]=1;
                const bool granted=grantTrainingLooseItem(temporaryTarget,1);
                trainingPickupItems_.erase(temporaryTarget);
                trainingPickupQuantities_.erase(temporaryTarget);
                if(!granted){close("Bodie starting grenade grant failed");return;}
                ogbg::log::info("inventory","Bodie starting equipment granted");
            } else {
                ogbg::log::info("inventory","Periverka starting equipment granted: level 1 helmet, vest and backpack");
            }
            // The same loadout path runs for both initial and late arrivals.
            constexpr std::array pistols{106001,106002,106003,106004,106005};
            static thread_local std::mt19937 generator(std::random_device{}());
            const auto pick=std::uniform_int_distribution<std::size_t>(0,pistols.size()-1)(generator);
            const auto* pistol=game::training::rifle(pistols[pick]);
            const int modes=pistol->fireModes>=0?pistol->fireModes:game::training::defaultFireModes(pistol->itemId);
            trainingPickupItems_[temporaryTarget]=pistol->itemId;
            ffaWeaponPickupState_[temporaryTarget]={pistol->capacity,game::training::initialFireMode(modes)};
            const bool armed=grantTrainingWeapon(temporaryTarget,"SubSlot");
            ffaWeaponPickupState_.erase(temporaryTarget);
            trainingPickupItems_[temporaryTarget]=pistol->ammoId;
            const bool supplied=armed&&grantTrainingExtraAmmo(temporaryTarget,pistol->capacity);
            trainingPickupItems_.erase(temporaryTarget);
            if(!supplied){close("FFA starting sidearm grant failed");return;}
            ogbg::log::info("inventory",std::string(bodieMatch ? "Bodie starting sidearm granted: " :
                "Periverka starting sidearm granted: ")+
                pistol->label+" clip="+std::to_string(pistol->capacity)+" spare="+std::to_string(pistol->capacity));
        }
        const bool underwater=!battleRoyaleAirborne_&&!battleRoyaleVehicleChannel_&&
            (battleRoyaleGroundHeight_
                ? game::erangel::isUnderwater(trainingClientMoveMode_, trainingClientLocation_[2])
                : game::training::isUnderwater(trainingClientMoveMode_, trainingClientLocation_[2]));
        const auto now=std::chrono::steady_clock::now();
        if(trainingBreathNextTick_==std::chrono::steady_clock::time_point{})trainingBreathNextTick_=now+std::chrono::seconds(1);
        if(now>=trainingBreathNextTick_){
            trainingBreathNextTick_=now+std::chrono::seconds(1);
            const float before=trainingBreathAmount_;
            if(underwater){
                if(before>0.f)trainingBreathAmount_=(std::max)(0.f,before-6.f);
                else if (!battleRoyalePreparation_ && (!trainingHealthInitialized_ || trainingHealth_ > 0.f)) {
                    const int damageType = battleRoyaleGroundHeight_
                        ? game::ffa::damageType(game::ffa::FatalDamageType::Drowning) : 0;
                    if (!applyTrainingDamage(10.f, true, nullptr, damageType))
                        ogbg::log::warn("health", "drowning damage update failed");
                }
            }else trainingBreathAmount_=(std::min)(100.f,before+12.f);
            if(trainingBreathAmount_!=before){
                Bunch pawn;pawn.chIndex=trainingPawnChannel_;pawn.chType=kChTypeActor;pawn.reliable=true;
                if(!queueBunch(pawn,[&](BitWriter&w){BitWriter properties(64);properties.writeBit(0);properties.writeIntPacked(58);properties.writeFloat(trainingBreathAmount_);properties.writeIntPacked(0);game::weapon::content(w,properties,true);})||!flush()){
                    close("Training breath update failed");return;
                }
            }
        }
    }
    auto tickFire=[&](int item,const game::training::collision::ProjectileMotionState& motion,bool positionValid,std::chrono::steady_clock::time_point expires,bool& overlapping){
        if(shareProjectileEvents(item)){overlapping=false;return;} // The match host owns shared fire damage, including the thrower.
        if(!std::getenv("LITE_CPP_TEST_MOLOTOV_DAMAGE")||item!=602003||!positionValid||!trainingHasClientMove_||expires==std::chrono::steady_clock::time_point{}){overlapping=false;return;}
        const auto now=std::chrono::steady_clock::now();if(now>=expires){overlapping=false;return;}
        const auto& p=motion.position;const double dx=trainingClientLocation_[0]-p.x,dy=trainingClientLocation_[1]-p.y,dz=trainingClientLocation_[2]-p.z;
        const bool inside=dx*dx+dy*dy+dz*dz<=500.0*500.0;
        if(inside&&!overlapping){
            trainingBurn_.apply(now);
            if(!applyTrainingDamage(game::training::kMolotovBurnDamage))ogbg::log::warn("health","Molotov burn application failed");
            if(!sendTrainingClientBuff("buff_burn",game::training::kMolotovBurnDuration))ogbg::log::warn("health","Molotov client burn effect failed");
            ogbg::log::info("health","Molotov burn applied; duration="+std::to_string(game::training::kMolotovBurnDuration));
        }
        overlapping=inside;
    };
    const auto erangelFragBlocked=[&](game::training::collision::Vec3 start,game::training::collision::Vec3 end){
        if(battleRoyaleVisibilityCheck_)return !battleRoyaleVisibilityCheck_(start,end);
        if(battleRoyaleThrowableSweep_)return battleRoyaleThrowableSweep_(start,end,0.f).hit;
        return testTrainingSceneSweep(start,end,0,true).hit;
    };
    for(auto it=pendingFragProjectiles_.begin();it!=pendingFragProjectiles_.end();){
        auto& frag=*it;
    if(frag.motionActive&&!closed_){
        using namespace game::training::collision;
        const auto now=std::chrono::steady_clock::now();const float elapsed=std::chrono::duration<float>(now-frag.tick).count();frag.tick=now;
        const bool molotov=frag.itemId==602003;
        const ProjectileMotionConfig config{{0,0,-980},4,0.4f,0.7f,2.5f,0.01f,0.01f,50,molotov};
        const bool erangelThrowable=static_cast<bool>(battleRoyaleThrowableSweep_);
        const auto scene=[&](Vec3 a,Vec3 b,float radius){
            return erangelThrowable?battleRoyaleThrowableSweep_(a,b,radius):testTrainingSceneSweep(a,b,radius,false);
        };
        if(elapsed<0||elapsed>0.5f||!advanceProjectile(frag.motion,config,elapsed,scene)){
            frag.motionActive=frag.motionValid=false;ogbg::log::warn("throw-trace","experimental grenade sim stopped: unresolved collision or timing");
        }else if(now>=frag.nextLog||frag.motion.stopped){
            const auto& p=frag.motion.position;const auto& v=frag.motion.velocity;
            auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(now-frag.start).count();
            ogbg::log::info("throw-trace","experimental grenade sim elapsed_ms="+std::to_string(ms)+" tick_ms="+std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count())+" position="+std::to_string(p.x)+","+std::to_string(p.y)+","+std::to_string(p.z)+" velocity="+std::to_string(v.x)+","+std::to_string(v.y)+","+std::to_string(v.z)+" stopped="+std::to_string(frag.motion.stopped?1:0));
            frag.nextLog=now+std::chrono::milliseconds(250);
            if(frag.motion.stopped)frag.motionActive=false;
        }
        if(molotov&&frag.motionValid&&frag.motion.stopped&&frag.fusePending)frag.fuseEnd=now;
    }
    if(frag.fusePending&&!closed_&&std::chrono::steady_clock::now()>=frag.fuseEnd){
        if(frag.itemId==602003&&battleRoyaleThrowableSweep_&&frag.motionValid&&frag.motion.stopped&&
           !placeBattleRoyaleMolotovImpact(frag.channel,frag.motion.position)){close("Erangel Molotov contact update failed");return;}
        Bunch explosion;explosion.chIndex=frag.channel;explosion.chType=kChTypeActor;explosion.reliable=true;
        if(!queueBunch(explosion,[&](BitWriter&w){BitWriter rpc(32);const bool smoke=frag.itemId==602002;rpc.writeIntWrapped(smoke?16:15,smoke?18:16);rpc.writeIntPacked(0);game::weapon::content(w,rpc,false);})||!flush()){close("experimental grenade explosion event failed");return;}
        frag.fusePending=false;
        const bool fragWorldReady=frag.partialWorld||static_cast<bool>(battleRoyaleThrowableSweep_);
        if(shareProjectileEvents(frag.itemId)&&frag.motionValid){
            FfaProjectileEvent event;event.stage=FfaProjectileEvent::Explode;event.sourceActor=frag.actor;event.item=frag.itemId;
            const auto& p=frag.motion.position;event.position[0]=p.x;event.position[1]=p.y;event.position[2]=p.z;
            ffaProjectileEvents_.push_back(event);
        }
        if((std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")||battleRoyaleThrowableSweep_)&&frag.itemId==602004&&frag.motionValid&&fragWorldReady){
            const auto& p=frag.motion.position;ffaBlasts_.push_back({frag.actor,602004,p.x,p.y,p.z});
        }
        if(frag.itemId==602001&&!testTrainingStunBuff(frag.motion,frag.motionValid))ogbg::log::warn("test","experimental stun buff RPC failed");
        if(frag.itemId==602004&&std::getenv("LITE_CPP_TEST_GRENADE_DAMAGE")){
            if(!frag.motionValid||!fragWorldReady||!trainingHasClientMove_)ogbg::log::warn("throw-trace","experimental grenade damage skipped: incomplete observer or player position");
            else{
                using namespace game::training::collision;const Vec3 victim{trainingClientLocation_[0],trainingClientLocation_[1],trainingClientLocation_[2]},origin=frag.motion.position;
                const double x=double(victim.x)-origin.x,y=double(victim.y)-origin.y,z=double(victim.z)-origin.z;const float distance=static_cast<float>(std::sqrt(x*x+y*y+z*z));
                const auto amount=game::training::fragDamageAtDistance(distance);bool blocked=erangelFragBlocked(origin,victim);
                const bool sampleCapsule=battleRoyaleThrowableSweep_||std::getenv("LITE_CPP_TEST_GRENADE_CAPSULE_VISIBILITY")!=nullptr;
                const bool missingCapsule=sampleCapsule&&(trainingTestCapsuleRadius_<=0||trainingTestCapsuleHalfHeight_<trainingTestCapsuleRadius_);
                if(sampleCapsule&&!missingCapsule){
                    // Axis samples are a candidate, not the recovered engine algorithm.
                    blocked=!anyCapsuleAxisVisible(origin,victim,trainingTestCapsuleRadius_,trainingTestCapsuleHalfHeight_,erangelFragBlocked);
                }
                if(!amount)ogbg::log::warn("throw-trace","experimental grenade damage skipped: invalid distance");
                else if(missingCapsule)ogbg::log::warn("throw-trace","experimental grenade damage skipped: player capsule not measured");
                else if(blocked)ogbg::log::info("throw-trace","experimental grenade damage blocked by partial scene; distance="+std::to_string(distance));
                else if(*amount>0){const FfaBlast blast{0,602004,origin.x,origin.y,origin.z};if(!applyTrainingDamage(*amount,true,&blast))ogbg::log::warn("throw-trace","experimental grenade damage health update failed");}
                else ogbg::log::info("throw-trace","experimental grenade damage candidate distance="+std::to_string(distance)+" amount="+std::to_string(*amount)+"; armor and complete cover are unverified");
            }
        }
        ogbg::log::info("throw-trace","grenade explosion multicast sent; damage is evaluated separately");
        const int duration=frag.itemId==602002?50:frag.itemId==602003?static_cast<int>(game::training::kMolotovFireDuration):0;
        frag.retireAt=std::chrono::steady_clock::now()+std::chrono::seconds(duration);
        if(frag.itemId==602003){frag.firePositionValid=frag.motionValid;frag.fireOverlapping=false;}
        frag.motionActive=frag.motionValid=false;
    }
    tickFire(frag.itemId,frag.motion,frag.firePositionValid,frag.retireAt,frag.fireOverlapping);
    if(frag.actor&&!frag.fusePending&&frag.retireAt!=std::chrono::steady_clock::time_point{}&&std::chrono::steady_clock::now()>=frag.retireAt){
        Bunch retire;retire.chIndex=frag.channel;retire.chType=kChTypeActor;retire.reliable=true;retire.close=true;
        if(!queueBunch(retire,[](BitWriter&){})||!flush()){close("experimental grenade projectile retire failed");return;}
        if(shareProjectileEvents(frag.itemId)){FfaProjectileEvent event;event.stage=FfaProjectileEvent::Retire;event.sourceActor=frag.actor;event.item=frag.itemId;ffaProjectileEvents_.push_back(event);}
        frag.actor=0;frag.channel=0;frag.itemId=0;frag.retireAt={};
    }
        if(!frag.actor) it=pendingFragProjectiles_.erase(it); else ++it;
    }
    if(trainingFragTestMotionActive_&&!closed_){
        using namespace game::training::collision;
        const auto now=std::chrono::steady_clock::now();const float elapsed=std::chrono::duration<float>(now-trainingFragTestTick_).count();trainingFragTestTick_=now;
        const bool molotov=trainingFragProjectileItem_==602003;
        const ProjectileMotionConfig config{{0,0,-980},4,0.4f,0.7f,2.5f,0.01f,0.01f,50,molotov};
        const bool erangelThrowable=static_cast<bool>(battleRoyaleThrowableSweep_);
        const auto scene=[&](Vec3 a,Vec3 b,float radius){
            return erangelThrowable?battleRoyaleThrowableSweep_(a,b,radius):testTrainingSceneSweep(a,b,radius,false);
        };
        if(elapsed<0||elapsed>0.5f||!advanceProjectile(trainingFragTestMotion_,config,elapsed,scene)){
            trainingFragTestMotionActive_=trainingFragTestMotionValid_=false;ogbg::log::warn("throw-trace","experimental grenade sim stopped: unresolved collision or timing");
        }else if(now>=trainingFragTestNextLog_||trainingFragTestMotion_.stopped){
            const auto& p=trainingFragTestMotion_.position;const auto& v=trainingFragTestMotion_.velocity;
            auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(now-trainingFragTestStart_).count();
            ogbg::log::info("throw-trace","experimental grenade sim elapsed_ms="+std::to_string(ms)+" tick_ms="+std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count())+" position="+std::to_string(p.x)+","+std::to_string(p.y)+","+std::to_string(p.z)+" velocity="+std::to_string(v.x)+","+std::to_string(v.y)+","+std::to_string(v.z)+" stopped="+std::to_string(trainingFragTestMotion_.stopped?1:0));
            trainingFragTestNextLog_=now+std::chrono::milliseconds(250);
            if(trainingFragTestMotion_.stopped)trainingFragTestMotionActive_=false;
        }
        if(molotov&&trainingFragTestMotionValid_&&trainingFragTestMotion_.stopped&&trainingFragFusePending_)trainingFragFuseEnd_=now;
    }
    if(trainingFragFusePending_&&!closed_&&std::chrono::steady_clock::now()>=trainingFragFuseEnd_){
        const bool heldAtExpiry=trainingFragSkillPressed_&&trainingFragProjectileItem_&&trainingActiveGrenade_==trainingFragProjectileItem_;
        if(heldAtExpiry){
            // A held throwable has no launched trajectory. Its effect starts
            // at the player's current position when its fuse expires.
            if(trainingHasClientMove_){
                trainingFragTestMotion_.position={trainingClientLocation_[0],trainingClientLocation_[1],trainingClientLocation_[2]};
                trainingFragTestMotionValid_=true;
            }
            Bunch timeout;timeout.chIndex=trainingFragProjectileChannel_;timeout.chType=kChTypeActor;timeout.reliable=true;
            if(!queueBunch(timeout,[&](BitWriter&w){BitWriter rpc(32);rpc.writeIntWrapped(13,16);rpc.writeIntPacked(0);game::weapon::content(w,rpc,false);})||!flush()){close("grenade timeout event failed");return;}
            if(!sendTrainingGrenadeHoldingState(false)||!sendTrainingSkillState(trainingThrowSkillId_,trainingGrenadeThrowMode_?10:9)||!consumeTrainingGrenade(trainingFragProjectileItem_)){close("expired grenade state update failed");return;}
            trainingFragSkillPressed_=false;trainingIgnoreExpiredGrenadeDetach_=true;
            if(!switchBackFromGrenade()){close("expired grenade weapon switch failed");return;}
            ogbg::log::info("throw-trace","held grenade expired and was consumed");
        }
        if(trainingFragProjectileItem_==602003&&battleRoyaleThrowableSweep_&&trainingFragTestMotionValid_&&trainingFragTestMotion_.stopped&&
           !placeBattleRoyaleMolotovImpact(trainingFragProjectileChannel_,trainingFragTestMotion_.position)){close("Erangel Molotov contact update failed");return;}
        Bunch explosion;explosion.chIndex=trainingFragProjectileChannel_;explosion.chType=kChTypeActor;explosion.reliable=true;
        if(!queueBunch(explosion,[&](BitWriter&w){BitWriter rpc(32);const bool smoke=trainingFragProjectileItem_==602002;rpc.writeIntWrapped(smoke?16:15,smoke?18:16);rpc.writeIntPacked(0);game::weapon::content(w,rpc,false);})||!flush()){close("experimental grenade explosion event failed");return;}
        trainingFragFusePending_=false;
        const bool fragWorldReady=trainingFragTestPartialWorld_||static_cast<bool>(battleRoyaleThrowableSweep_);
        if(shareProjectileEvents(trainingFragProjectileItem_)&&trainingFragTestMotionValid_){
            FfaProjectileEvent event;event.stage=FfaProjectileEvent::Explode;event.sourceActor=trainingFragProjectile_;event.item=trainingFragProjectileItem_;
            const auto& p=trainingFragTestMotion_.position;event.position[0]=p.x;event.position[1]=p.y;event.position[2]=p.z;
            ffaProjectileEvents_.push_back(event);
        }
        if((std::getenv("LITE_CPP_TEST_PERIVERKA_FFA")||battleRoyaleThrowableSweep_)&&trainingFragProjectileItem_==602004&&trainingFragTestMotionValid_&&fragWorldReady){
            const auto& p=trainingFragTestMotion_.position;ffaBlasts_.push_back({trainingFragProjectile_,602004,p.x,p.y,p.z});
        }
        if(trainingFragProjectileItem_==602001&&!testTrainingStunBuff(trainingFragTestMotion_,trainingFragTestMotionValid_))ogbg::log::warn("test","experimental stun buff RPC failed");
        if(trainingFragProjectileItem_==602004&&std::getenv("LITE_CPP_TEST_GRENADE_DAMAGE")){
            if(heldAtExpiry&&trainingHasClientMove_){
                if(!applyTrainingDamage(game::training::kGrenadeHealthDamageInner,true,nullptr,17))ogbg::log::warn("health","held grenade damage update failed");
            }else if(!trainingFragTestMotionValid_||!fragWorldReady||!trainingHasClientMove_)ogbg::log::warn("throw-trace","experimental grenade damage skipped: incomplete observer or player position");
            else{
                using namespace game::training::collision;const Vec3 victim{trainingClientLocation_[0],trainingClientLocation_[1],trainingClientLocation_[2]},origin=trainingFragTestMotion_.position;
                const double x=double(victim.x)-origin.x,y=double(victim.y)-origin.y,z=double(victim.z)-origin.z;const float distance=static_cast<float>(std::sqrt(x*x+y*y+z*z));
                const auto amount=game::training::fragDamageAtDistance(distance);bool blocked=erangelFragBlocked(origin,victim);
                const bool sampleCapsule=battleRoyaleThrowableSweep_||std::getenv("LITE_CPP_TEST_GRENADE_CAPSULE_VISIBILITY")!=nullptr;
                const bool missingCapsule=sampleCapsule&&(trainingTestCapsuleRadius_<=0||trainingTestCapsuleHalfHeight_<trainingTestCapsuleRadius_);
                if(sampleCapsule&&!missingCapsule){
                    // Axis samples are a candidate, not the recovered engine algorithm.
                    blocked=!anyCapsuleAxisVisible(origin,victim,trainingTestCapsuleRadius_,trainingTestCapsuleHalfHeight_,erangelFragBlocked);
                }
                if(!amount)ogbg::log::warn("throw-trace","experimental grenade damage skipped: invalid distance");
                else if(missingCapsule)ogbg::log::warn("throw-trace","experimental grenade damage skipped: player capsule not measured");
                else if(blocked)ogbg::log::info("throw-trace","experimental grenade damage blocked by partial scene; distance="+std::to_string(distance));
                else if(*amount>0){const FfaBlast blast{0,602004,origin.x,origin.y,origin.z};if(!applyTrainingDamage(*amount,true,&blast))ogbg::log::warn("throw-trace","experimental grenade damage health update failed");}
                else ogbg::log::info("throw-trace","experimental grenade damage candidate distance="+std::to_string(distance)+" amount="+std::to_string(*amount)+"; armor and complete cover are unverified");
            }
        }
        ogbg::log::info("throw-trace","grenade explosion multicast sent; damage is evaluated separately");
        const int duration=trainingFragProjectileItem_==602002?50:trainingFragProjectileItem_==602003?static_cast<int>(game::training::kMolotovFireDuration):0;
        trainingFragRetireAt_=std::chrono::steady_clock::now()+std::chrono::seconds(duration);
        if(trainingFragProjectileItem_==602003){trainingFirePositionValid_=trainingFragTestMotionValid_;trainingFireOverlapping_=false;}
        trainingFragTestMotionActive_=trainingFragTestMotionValid_=false;
    }
    tickFire(trainingFragProjectileItem_,trainingFragTestMotion_,trainingFirePositionValid_,trainingFragRetireAt_,trainingFireOverlapping_);
    for(int due=trainingBurn_.takeDue(std::chrono::steady_clock::now());due>0;--due){
        if(!applyTrainingDamage(game::training::kMolotovBurnDamage))ogbg::log::warn("health","Molotov burn tick failed");
    }
    if(trainingFragProjectile_&&!trainingFragFusePending_&&trainingFragRetireAt_!=std::chrono::steady_clock::time_point{}&&std::chrono::steady_clock::now()>=trainingFragRetireAt_){
        Bunch retire;retire.chIndex=trainingFragProjectileChannel_;retire.chType=kChTypeActor;retire.reliable=true;retire.close=true;
        if(!queueBunch(retire,[](BitWriter&){})||!flush()){close("experimental grenade projectile retire failed");return;}
        if(shareProjectileEvents(trainingFragProjectileItem_)){FfaProjectileEvent event;event.stage=FfaProjectileEvent::Retire;event.sourceActor=trainingFragProjectile_;event.item=trainingFragProjectileItem_;ffaProjectileEvents_.push_back(event);}
        trainingFragProjectile_=0;trainingFragProjectileChannel_=0;trainingFragProjectileItem_=0;trainingFragRetireAt_={};
    }
    if(!closed_&&ffaEnvironmentDamageAllowed_){
        const auto next=ffaHealthRecovery_.tick(trainingHealth_,std::chrono::steady_clock::now());
        if(next){
            Bunch pawn;pawn.chIndex=trainingPawnChannel_;pawn.chType=kChTypeActor;pawn.reliable=true;
            if(!queueBunch(pawn,[&](BitWriter& w){
                BitWriter properties(128);properties.writeBit(0);
                properties.writeIntPacked(72);properties.writeFloat(*next);
                properties.writeIntPacked(0);game::weapon::content(w,properties,true);
            })||!flush()){
                close("FFA automatic health recovery replication failed");return;
            }
            ogbg::log::info("health","FFA automatic recovery "+std::to_string(trainingHealth_)+"->"+std::to_string(*next));
            trainingHealth_=*next;
        }
    }
    if(trainingBoost_>0.0f&&!closed_&&std::chrono::steady_clock::now()>=trainingBoostNextTick_){
        const float next=(std::max)(0.0f,trainingBoost_-1.0f);Bunch pawn;pawn.chIndex=trainingPawnChannel_;pawn.chType=kChTypeActor;pawn.reliable=true;
        if(!queueBunch(pawn,[&](BitWriter&w){BitWriter properties(128);properties.writeBit(0);properties.writeIntPacked(67);properties.writeFloat(next);properties.writeIntPacked(0);game::weapon::content(w,properties,true);})){close("boost decay replication failed");return;}
        const int previousPhase=trainingBoostPhase(trainingBoost_);trainingBoost_=next;
        const auto now=std::chrono::steady_clock::now();trainingBoostNextTick_=next>0?now+std::chrono::seconds(3):std::chrono::steady_clock::time_point{};
        const int phase=trainingBoostPhase(next);
        if(phase!=previousPhase){
            trainingBoostHealNextTick_=phase?now+trainingBoostHealInterval(phase):std::chrono::steady_clock::time_point{};
            if((phase>=3||previousPhase>=3)&&!sendTrainingBoostSpeed(phase)){close("boost movement replication failed");return;}
        }
        if(!flush()){close("boost decay flush failed");return;}
        if(std::getenv("LITE_CPP_TEST_BOOST_EFFECT_TRACE"))
            ogbg::log::info("boost","boost decreased to "+std::to_string(next));
    }
    if(trainingHealth_>0.0f&&trainingBoost_>0.0f&&!closed_&&trainingBoostHealNextTick_.time_since_epoch().count()!=0&&std::chrono::steady_clock::now()>=trainingBoostHealNextTick_){
        const int phase=trainingBoostPhase(trainingBoost_);const float next=(std::min)(100.0f,trainingHealth_+static_cast<float>(phase));
        if(next>trainingHealth_){
            Bunch pawn;pawn.chIndex=trainingPawnChannel_;pawn.chType=kChTypeActor;pawn.reliable=true;
            if(!queueBunch(pawn,[&](BitWriter&w){BitWriter properties(128);properties.writeBit(0);properties.writeIntPacked(72);properties.writeFloat(next);properties.writeIntPacked(0);game::weapon::content(w,properties,true);})){close("boost health replication failed");return;}
            trainingHealth_=next;
            if (!flush()) { close("boost health flush failed"); return; }
            ogbg::log::info("inventory","boost health tick; phase="+std::to_string(phase)+
                " health="+std::to_string(next)+" vehicle="+std::to_string(battleRoyaleVehicleChannel_));
        }
        trainingBoostHealNextTick_=std::chrono::steady_clock::now()+trainingBoostHealInterval(phase);
    }
    if(trainingBandageTicks_>0&&!closed_&&std::chrono::steady_clock::now()>=trainingBandageNextTick_){
        const float next=(std::max)(trainingHealth_,(std::min)(75.0f,trainingHealth_+2.5f));
        Bunch pawn;pawn.chIndex=trainingPawnChannel_;pawn.chType=kChTypeActor;pawn.reliable=true;
        if(!queueBunch(pawn,[&](BitWriter&w){BitWriter properties(128);properties.writeBit(0);properties.writeIntPacked(72);properties.writeFloat(next);properties.writeIntPacked(0);game::weapon::content(w,properties,true);})){close("bandage health replication failed");return;}
        trainingHealth_=next;--trainingBandageTicks_;trainingBandageNextTick_+=std::chrono::seconds(1);flush();
    }
    if(trainingFirstAidPending_&&!closed_){
        if(trainingUseHasStartLocation_&&trainingHasClientMove_){
            const float dx=trainingClientLocation_[0]-trainingUseStartLocation_[0],dy=trainingClientLocation_[1]-trainingUseStartLocation_[1],dz=trainingClientLocation_[2]-trainingUseStartLocation_[2];
            const float speed = std::hypot(remoteMotion_.velocity[0],remoteMotion_.velocity[1]);
            // Motion of the same vehicle is not player locomotion.
            const bool sameVehicle = trainingUseVehicleChannel_ != 0 &&
                trainingUseVehicleChannel_ == battleRoyaleVehicleChannel_;
            const bool changedVehicle = trainingUseVehicleChannel_ != battleRoyaleVehicleChannel_;
            if (changedVehicle || (!sameVehicle && game::training::cancelsConsumableWithMovement(
                std::getenv("LITE_CPP_MATCH_ERANGEL_BR") != nullptr,trainingClientMoveMode_,
                trainingSprinting_,dx,dy,dz,speed))) {
                trainingFirstAidPending_=false;trainingAutoBandage_=false;
                if(trainingHealingItemId_>=601001&&trainingHealingItemId_<=601006)sendTrainingSkillState(-1,-1);
                sendTrainingHealNotify(false);flush();
                if(trainingHealingRestoreWeaponSlot_>0){
                    const auto slotToRestore=trainingHealingRestoreWeaponSlot_;
                    trainingHealingRestoreWeaponSlot_=0;
                    const char* names[]={"","MainSlot1","MainSlot2","SubSlot","MeleeSlot"};
                    if(slotToRestore<=4&&trainingWeapons_.count(names[slotToRestore])){
                        if(!switchTrainingWeapon(slotToRestore,true,true)||!flush()){close("weapon restore failed");return;}
                    }
                }
                ogbg::log::info("inventory","healing canceled by movement; item="+std::to_string(trainingHealingItemId_));
            }
        }
        if(trainingFirstAidPending_&&std::chrono::steady_clock::now()>=trainingFirstAidEnd_){
            const bool autoBandage=trainingHealingItemId_==601004&&trainingAutoBandage_;
            if(!finishTrainingFirstAid()||!flush()){close("consumable completion replication failed");return;}
            if(autoBandage&&!startTrainingAutoBandage()){close("automatic bandage replication failed");return;}
            if(!trainingFirstAidPending_&&trainingHealingRestoreWeaponSlot_>0){
                const auto slotToRestore=trainingHealingRestoreWeaponSlot_;
                trainingHealingRestoreWeaponSlot_=0;
                const char* names[]={"","MainSlot1","MainSlot2","SubSlot","MeleeSlot"};
                if(slotToRestore<=4&&trainingWeapons_.count(names[slotToRestore])){
                    if(!switchTrainingWeapon(slotToRestore,true,true)||!flush()){close("weapon restore failed");return;}
                }
            }
        }
    }
    if(!trainingReloading_||closed_||std::chrono::steady_clock::now()<trainingReloadEnd_)return;
    const auto shellReload=game::training::shellReloadDurations(trainingWeaponItemId_,trainingReloadInitialClip_);
    if(shellReload.loop>0.f&&trainingMagazine_<trainingWeaponCapacity()&&trainingWeaponAmmoReserve()>0){
        if(!consumeTrainingWeaponAmmo(1)){close("Training shell reload inventory update failed");return;}
        ++trainingMagazine_;
        if(trainingMagazine_<trainingWeaponCapacity()&&trainingWeaponAmmoReserve()>0){
            Bunch shell;shell.chIndex=trainingWeaponChannel_;shell.chType=kChTypeActor;shell.reliable=true;
            if(!queueBunch(shell,[&](BitWriter&w){game::weapon::ammunition(w,trainingMagazine_,trainingClipId_);})||!flush()){
                close("Training shell reload replication failed");return;
            }
            trainingReloadEnd_+=std::chrono::milliseconds(static_cast<int>(std::lround(shellReload.loop*1000.f)));
            ogbg::log::info("ammo","shell reload progress; clip="+std::to_string(trainingMagazine_)+" reserve="+std::to_string(trainingWeaponAmmoReserve()));
            return;
        }
        ++trainingClipId_;trainingReloading_=false;
        if(!sendTrainingMagazine()||!sendTrainingReloadState(false)||!sendTrainingReloadConfirmation()){close("Training shell reload completion failed");return;}
        flush();ogbg::log::info("ammo","shell reload complete; clip="+std::to_string(trainingMagazine_)+" reserve="+std::to_string(trainingWeaponAmmoReserve()));return;
    }
    const int transferred=(std::min)(trainingWeaponCapacity()-trainingMagazine_,trainingWeaponAmmoReserve());
    if(transferred>0&&!consumeTrainingWeaponAmmo(transferred)){close("Training reload inventory update failed");return;}
    if(transferred>0){trainingMagazine_+=transferred;++trainingClipId_;}
    trainingReloading_=false;
    if(!sendTrainingMagazine()||!sendTrainingReloadState(false)||!sendTrainingReloadConfirmation()){close("Training reload replication failed");return;}
    flush();ogbg::log::info("ammo","reload complete; transferred="+std::to_string(transferred)+" clip="+std::to_string(trainingMagazine_)+" reserve="+std::to_string(trainingWeaponAmmoReserve())+" clipId="+std::to_string(trainingClipId_));
}

void UeNetConnection::startTrainingReload(int method){
    const int reserve=trainingWeaponAmmoReserve();
    trainingFiring_=false;trainingReloading_=true;
    trainingReloadMethod_=method;
    trainingRemoteReloadAmmo_=(std::min)(trainingWeaponCapacity()-trainingMagazine_,reserve);
    ++trainingRemoteReloadSequence_;
    trainingReloadInitialClip_=trainingMagazine_;
    trainingReloadDurationMs_=[&](){const auto shell=game::training::shellReloadDurations(trainingWeaponItemId_,trainingMagazine_);const float configured=shell.start>0.f?shell.start:game::training::weaponReloadDuration(trainingWeaponItemId_,method!=0);int ms=configured>0.0f?static_cast<int>(std::lround(configured*1000.0f)):(method?2500:3200);for(const auto& e:trainingWeapons_)if(e.second.actor==trainingWeaponGuid_){const auto m=e.second.attachments.find(2);if(m!=e.second.attachments.end()){const float rate=game::training::magazineReloadPlayRate(m->second.itemId);if(rate>0.0f)ms=static_cast<int>(std::lround(ms/rate));}}return ms;}();
    trainingReloadEnd_=std::chrono::steady_clock::now()+std::chrono::milliseconds(trainingReloadDurationMs_);
    if(!sendTrainingReloadState(true)){close("Training reload start failed");return;}
    Bunch reply;reply.chIndex=trainingWeaponChannel_;reply.chType=kChTypeActor;reply.reliable=true;
    queueBunch(reply,[&](BitWriter&w){BitWriter args(16);args.writeBit(method!=0);if(method)args.writeUInt8(static_cast<unsigned char>(method));game::weapon::rpc(w,33,args);game::weapon::freshState(w,7);
        BitWriter animation(64);animation.writeBit(1);animation.writeIntWrapped(method?0:1,4);animation.writeBit(1);animation.writeUInt32(static_cast<std::uint32_t>((std::min)(trainingWeaponCapacity()-trainingMagazine_,reserve)));game::weapon::rpc(w,35,animation);});
    flush();
    ogbg::log::info("ammo","R reload accepted; method="+std::to_string(method)+" clip="+std::to_string(trainingMagazine_)+" reserve="+std::to_string(reserve));
}

void UeNetConnection::maybeHandleTrainingEffect(const Bunch&bunch,BitReader&reader){
    const bool traceBoost=std::getenv("LITE_CPP_TEST_BOOST_EFFECT_TRACE")!=nullptr;
    if(!nativePlayer_||!std::getenv("LITE_CPP_TEST_AMMO")||(!trainingWeaponGuid_&&!traceBoost)||bunch.chIndex!=trainingPawnChannel_||bunch.hasPackageMapExports||bunch.partial)return;
    while(!reader.isError()&&reader.bitsLeft()>=10){
        const bool props=reader.readBit()!=0,actor=reader.readBit()!=0;ClientObjectReference component;
        if(!actor&&!readClientObjectReference(reader,component))return;
        const auto size=reader.readIntPacked();if(reader.isError()||size>reader.bitsLeft())return;const auto end=reader.posBits()+size;
        const bool effect=!actor&&(component.path=="NewEffectComponent"||(trainingEffectGuid_&&component.guid==trainingEffectGuid_));
        if(!props&&effect){
            // There are six NetFields, but the class cache's exclusive maximum
            // includes the sentinel. Modulus6 truncates index2 by one bit.
            const auto field=reader.readIntWrapped(7),bits=static_cast<std::int32_t>(reader.readIntPacked());
            if(reader.isError()||bits<0||reader.posBits()>end||static_cast<std::size_t>(bits)>end-reader.posBits())return;
            const auto finish=reader.posBits()+bits;BitReader p=reader;p.setNumBits(finish);
            if(traceBoost&&bits<=1024){BitReader sample=p;BitWriter data(bits+8);while(!sample.atEnd()&&!sample.isError())data.writeBit(sample.readBit());ogbg::log::info("effect-trace","field="+std::to_string(field)+" bits="+std::to_string(bits)+" data="+hex(data.data(),(bits+7)/8));}
            if(field==2){
                game::training::ReloadRequest request;
                if(game::training::readReloadRequest(p,request)&&request.source==playerObjects_.pawn&&
                   request.target==trainingWeaponGuid_&&!trainingWeaponHolstered_&&request.uid>trainingEndedGraph_&&
                   (!trainingHasReloadGraph_||request.uid>trainingReloadGraph_)&&
                   (trainingReloading_||(trainingWeaponAmmoReserve()>0&&trainingMagazine_<trainingWeaponCapacity()))){
                    const bool repeatedReload=trainingHasReloadGraph_;
                    const auto tid=request.graph,uid=request.uid,node=request.authorityNode,ownerNode=request.ownerNode;
                    if(component.guid==1)trainingEffectGuid_=resolveTrainingReference(component,bunch.chIndex);else trainingEffectGuid_=component.guid;
                    if(!trainingEffectGuid_)return;trainingReloadGraph_=uid;trainingReloadGraphTid_=tid;trainingReloadOwnerNode_=ownerNode;trainingHasReloadGraph_=true;
                    // A repeated R during a long reload restarts the client animation under a new
                    // owner effect; realign the completion timer so the confirmation matches it.
                    if(trainingReloading_){
                        if(repeatedReload&&trainingReloadDurationMs_>0){
                            trainingReloadEnd_=std::chrono::steady_clock::now()+std::chrono::milliseconds(trainingReloadDurationMs_);
                            ++trainingRemoteReloadSequence_;
                        }
                    }
                    // The client does not send the ServerSetReloadMethod controller RPC for a weapon
                    // held in MainSlot2, but it always replicates this owner reload effect first. Use
                    // it as the authoritative start for any weapon whose RPC never reached us.
                    else{
                        const int method=game::training::tacticalReloadGraph(tid)?1:0;
                        startTrainingReload(method);
                    }
                    ogbg::log::info("ammo","owner reload effect received; graph="+std::to_string(tid)+" uid="+std::to_string(uid)+" node="+std::to_string(node));
                }
            }
        }
        if(reader.posBits()>end)return;reader.skipBits(end-reader.posBits());
    }
}

bool UeNetConnection::sendTrainingReloadConfirmation(){
    if(!trainingHasReloadGraph_){ogbg::log::warn("ammo","reload completed without matching owner effect graph");return true;}
    Bunch b;b.chIndex=trainingPawnChannel_;b.chType=kChTypeActor;b.reliable=true;
    if(!queueBunch(b,[&](BitWriter&w){BitWriter args(256);
        // Confirm the specific empty/tactical graph that the owner started.
        for(auto value:{trainingReloadGraphTid_,trainingReloadGraph_,trainingReloadOwnerNode_}){args.writeBit(1);args.writeInt32(value);}
        args.writeBit(1);args.writeIntPacked(playerObjects_.pawn);args.writeBit(1);args.writeIntPacked(trainingWeaponGuid_);args.writeBit(0);
        BitWriter rpc(320);rpc.writeIntWrapped(4,7);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());w.writeBit(0);w.writeBit(0);w.writeIntPacked(trainingEffectGuid_);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));w.serializeBits(rpc.data(),rpc.numBits());}))return false;
    trainingEndedGraph_=trainingReloadGraph_;trainingHasReloadGraph_=false;ogbg::log::info("ammo","owner reload effect sent to client; uid="+std::to_string(trainingEndedGraph_));return true;
}

void UeNetConnection::maybeHandleNativeWeapon(const Bunch&bunch,BitReader&reader){
    const bool traceUse=std::getenv("LITE_CPP_TEST_USE_TRACE")!=nullptr;
    const bool testFirstAid=std::getenv("LITE_CPP_TEST_FIRSTAID_USE")&&std::getenv("LITE_CPP_TEST_CONSUMABLE_PICKUP");
    const bool testDrop=std::getenv("LITE_CPP_TEST_DROP_OPTIC")||std::getenv("LITE_CPP_TEST_DROP_ITEMS")||std::getenv("LITE_CPP_TEST_DROP_WEAPONS")||std::getenv("LITE_CPP_TEST_DROP_WORLD_FIXTURE")||std::getenv("LITE_CPP_TEST_DROP_AMMO");
    const bool vehicleItems=battleRoyaleVehicleSeat_>=0;
    if(!nativePlayer_||bunch.chIndex!=2||bunch.hasPackageMapExports||bunch.partial||
       (!vehicleItems&&(!std::getenv("LITE_CPP_TEST_AMMO")||
         (!trainingWeaponGuid_&&!traceUse&&!testFirstAid&&!testDrop))))return;
    while(!reader.isError()&&reader.bitsLeft()>=10){
        const bool props=reader.readBit()!=0,actor=reader.readBit()!=0;
        if(!actor){ClientObjectReference component;if(!readClientObjectReference(reader,component))return;}
        const auto size=reader.readIntPacked();if(reader.isError()||size>reader.bitsLeft())return;const auto end=reader.posBits()+size;
        if(!props&&actor)while(!reader.isError()&&reader.posBits()+16<=end){
            const auto field=reader.readIntWrapped(268);const auto bits=reader.readIntPacked();if(reader.isError()||reader.posBits()>end||bits>end-reader.posBits())return;
            const auto paramEnd=reader.posBits()+bits;BitReader p=reader;p.setNumBits(paramEnd);
            if(traceUse&&bits<=1024){BitReader sample=p;BitWriter capture(bits+8);while(!sample.atEnd()&&!sample.isError())capture.writeBit(sample.readBit());
                ogbg::log::info("use-trace","pc field="+std::to_string(field)+" bits="+std::to_string(bits)+" data="+hex(capture.data(),(bits+7)/8));}
            const auto object=[&](){ClientObjectReference ref;if(!p.readBit())return std::uint32_t(0);if(!readClientObjectReference(p,ref)||ref.guid==1)return std::uint32_t(0);return ref.guid;};
            game::training::SelfItemUse firstAidRequest;BitReader firstAidReader=p;
            const bool isSelfUse=field==241&&(testFirstAid||vehicleItems)&&
                game::training::readSelfItemUse(firstAidReader,firstAidRequest);
            game::training::SelfItemUse grenadeRequest;BitReader grenadeReader=p;
            const bool isGrenade=field==241&&std::getenv("LITE_CPP_TEST_THROWABLE_PICKUP")&&game::training::readGrenadeUse(grenadeReader,grenadeRequest);
            if(isGrenade){const auto owned=trainingExtraStacks_.find(grenadeRequest.id);if(owned!=trainingExtraStacks_.end()&&owned->second.count>0&&grenadeRequest.instance==1003+owned->second.index){ogbg::log::info("inventory","grenade use validated; id="+std::to_string(grenadeRequest.id));if(!switchTrainingGrenade(grenadeRequest.id))ogbg::log::warn("inventory","grenade switch failed");}}
            else if (vehicleItems&&isSelfUse&&firstAidRequest.type==6&&firstAidRequest.id==603001) {
                if (!refuelBattleRoyaleVehicle(firstAidRequest.instance)) {
                    close("Erangel refuel synchronization failed");
                    return;
                }
            }
            else if(isSelfUse&&testFirstAid){
                const auto& request=firstAidRequest;auto it=trainingExtraStacks_.find(request.id);
                if(!trainingHealthInitialized_){trainingHealth_=std::getenv("LITE_CPP_TEST_LOW_HEALTH")?40.0f:100.0f;trainingHealthInitialized_=true;}
                const bool medKit=request.id==601006&&std::getenv("LITE_CPP_TEST_MEDKIT_USE");
                const bool bandage=request.id==601004&&std::getenv("LITE_CPP_TEST_BANDAGE_USE");
                const bool drink=request.id==601001&&std::getenv("LITE_CPP_TEST_DRINK_USE");
                const bool painkiller=request.id==601003&&std::getenv("LITE_CPP_TEST_PAINKILLER_USE");
                const bool adrenaline=request.id==601002&&std::getenv("LITE_CPP_TEST_ADRENALINE_USE");
                if(trainingHealth_>0.f&&request.type==6&&(request.id==601005||medKit||bandage||drink||painkiller||adrenaline)&&it!=trainingExtraStacks_.end()&&it->second.count>0&&request.instance==1003+it->second.index&&((drink||painkiller||adrenaline)?trainingBoost_<100.0f:trainingHealth_<(medKit?100.0f:75.0f))&&!trainingFirstAidPending_&&((bandage||drink||painkiller||adrenaline)||trainingBandageTicks_==0)){
                    trainingAutoBandage_=bandage;trainingHealingItemId_=request.id;trainingFirstAidPending_=true;trainingFirstAidEnd_=std::chrono::steady_clock::now()+std::chrono::seconds(medKit?8:(bandage||drink?4:6));
                    trainingUseHasStartLocation_=trainingHasClientMove_;
                    trainingUseVehicleChannel_ = battleRoyaleVehicleChannel_;
                    for(int i=0;i<3;++i)trainingUseStartLocation_[i]=trainingClientLocation_[i];
                    const bool hadHeldGrenade=trainingActiveGrenade_!=0;
                    int activeSlot=hadHeldGrenade?trainingPreviousWeaponSlot_:0;
                    if(hadHeldGrenade){
                        // Clear the weapon manager's local grenade before
                        // holstering and starting the consumable montage.
                        Bunch pawn;pawn.chIndex=trainingPawnChannel_;pawn.chType=kChTypeActor;pawn.reliable=true;
                        if(!queueBunch(pawn,[](BitWriter&w){
                            BitWriter rpc(32);
                            rpc.writeIntWrapped(108,172); // RPC_Client_DestroyGrenadeAndSwitchBackToPreviousWeapon
                            rpc.writeIntPacked(0);
                            game::weapon::content(w,rpc,false);
                        })){close("grenade release before item use failed");return;}
                    }
                    if(!clearTrainingHeldGrenade()){close("grenade holster before item use failed");return;}
                    if(!trainingWeaponHolstered_&&trainingWeaponGuid_!=0){
                        for(const auto& entry:trainingWeapons_){
                            if(entry.second.actor==trainingWeaponGuid_){
                                if(entry.first=="MainSlot1")activeSlot=1;
                                else if(entry.first=="MainSlot2")activeSlot=2;
                                else if(entry.first=="SubSlot")activeSlot=3;
                                else if(entry.first=="MeleeSlot")activeSlot=4;
                                break;
                            }
                        }
                        if(activeSlot==0&&trainingPreviousWeaponSlot_>=1&&trainingPreviousWeaponSlot_<=4){
                            activeSlot=trainingPreviousWeaponSlot_;
                        }
                    }
                    trainingHealingRestoreWeaponSlot_=activeSlot;
                    if((activeSlot>0||hadHeldGrenade)&&!switchTrainingWeapon(0,false,true)){
                        close("weapon holster before item use failed");return;
                    }
                    if(!sendTrainingHealNotify(true)||!flush()){close("consumable start replication failed");return;}
                    // The skill indices and timings match this client's SkillEntryConfig.
                    // Phase 1 starts the client's native consumption animation and prompt.
                    const int skill=(drink||adrenaline||painkiller)?game::training::boostUseSkill(request.id):bandage?10:medKit?14:12;
                    if(!sendTrainingSkillState(skill,1)||!flush()){close("consumable skill replication failed");return;}
                    ogbg::log::info("inventory","experimental healing started; item="+std::to_string(request.id)+" holsteredSlot="+std::to_string(activeSlot));
                }else if(request.type==6&&request.id>=601001&&request.id<=601006&&!trainingFirstAidPending_){
                    // The client began a consumption for this request. A rejection without
                    // a heal end keeps its item-use state engaged and blocks every later item.
                    sendTrainingHealNotify(false);flush();
                    ogbg::log::info("inventory","healing request rejected; item="+std::to_string(request.id));
                }
            }else if(field==241&&std::getenv("LITE_CPP_TEST_ATTACHMENT_USE")){
                game::training::WeaponAttachmentUse request;
                if(game::training::readWeaponAttachmentUse(p,request)){
                    bool owned=false;
                    for(const auto& item:trainingUniqueItems_)
                        if(item.second==request.item.id&&request.item.instance==1003+item.first){owned=true;break;}
                    std::uint32_t targetActor=0;
                    for(const auto& entry:trainingWeapons_)if(entry.second.itemId==request.target.id&&entry.second.instance==request.target.instance){targetActor=entry.second.actor;break;}
                    if(owned&&targetActor&&!game::training::attachmentCompatible(request.item.id,request.target.id)){
                        ogbg::log::warn("inventory","attachment use request rejected: incompatible item="+std::to_string(request.item.id)+" weapon="+std::to_string(request.target.id));
                    }else if(owned&&targetActor){
                        ogbg::log::info("inventory","attachment use request validated; item="+std::to_string(request.item.id)+" instance="+std::to_string(request.item.instance)+" weapon="+std::to_string(request.target.id));
                        if(!equipTrainingAttachment(request.item.instance,request.item.id,targetActor))ogbg::log::warn("inventory","attachment equip request rejected or unavailable");
                    }else ogbg::log::warn("inventory","attachment use request rejected: item or target not owned");
                }
            }else if(field==188&&bits==0){
                if(!swapTrainingMainWeapons())ogbg::log::warn("inventory","main weapon slot swap failed");
            }else if(field==199&&testDrop){
                game::training::DropRequest request;
                const auto requestBits=p.bitsLeft();
                BitReader originalDrop=p;
                if(game::training::readDropRequest(p,request)){
                    if(request.type==1&&std::getenv("LITE_CPP_TEST_DROP_WEAPONS")){if(!spawnTrainingGroundWeapon(request.instance,request.id))ogbg::log::warn("inventory","weapon drop rejected");else sendTrainingItemSound(request.id,game::training::ItemSoundOperation::Drop);}
                    else if(request.type==3&&std::getenv("LITE_CPP_TEST_DROP_AMMO")){if(!spawnTrainingGroundAmmo(request.instance,request.id,request.count))ogbg::log::warn("inventory","ammunition drop rejected");else sendTrainingItemSound(request.id,game::training::ItemSoundOperation::Drop);}
                    else if(request.type==2||request.type==4||request.type==5||request.type==6){if(!spawnTrainingGroundItem(request.instance,request.id,request.count,true))ogbg::log::warn("inventory","item drop rejected");else sendTrainingItemSound(request.id,game::training::ItemSoundOperation::Drop);}
                }else if(std::getenv("LITE_CPP_TEST_THROWABLE_TRACE")){
                    const auto loggedBits=(std::min)(requestBits,std::size_t(512));std::vector<unsigned char> bytes((loggedBits+7)/8,0);originalDrop.serializeBits(bytes.data(),loggedBits);
                    ogbg::log::warn("inventory","unrecognized drop request; bits="+std::to_string(requestBits)+" data="+hex(bytes.data(),bytes.size()));
                }
            }else if(field==198&&std::getenv("LITE_CPP_TEST_ATTACHMENT_REMOVE")){
                game::training::SelfItemUse request;int disuseReason=0;BitReader gReader=p;
                if(game::training::readGrenadeDisuse(gReader,request,disuseReason)){
                    if(disuseReason==0)disuseTrainingGrenade(request.id);
                }else if(game::training::readAttachmentDisuse(p,request)){
                    if(!removeTrainingAttachment(request.instance,request.id))ogbg::log::warn("inventory","attachment removal rejected: item not equipped");
                }
            }else if(field==170){
                if(trainingFirstAidPending_){
                    trainingFirstAidPending_=false;trainingAutoBandage_=false;
                    if(trainingHealingItemId_>=601001&&trainingHealingItemId_<=601006)sendTrainingSkillState(-1,-1);
                    sendTrainingHealNotify(false);flush();
                    if(trainingHealingRestoreWeaponSlot_>0){
                        const auto slotToRestore=trainingHealingRestoreWeaponSlot_;
                        trainingHealingRestoreWeaponSlot_=0;
                        const char* names[]={"","MainSlot1","MainSlot2","SubSlot","MeleeSlot"};
                        if(slotToRestore<=4&&trainingWeapons_.count(names[slotToRestore])){
                            if(!switchTrainingWeapon(slotToRestore,true,true)||!flush()){close("weapon restore failed");return;}
                        }
                    }
                    ogbg::log::info("inventory","healing canceled by client; item="+std::to_string(trainingHealingItemId_));
                }
            }else if(field==240){
                const int id=p.readBit()?p.readInt32():0;
                if(!p.isError()&&id>=602001&&id<=602004){
                    if(std::getenv("LITE_CPP_TEST_THROWABLE_TRACE"))ogbg::log::info("throw-trace","grenade request source=controller240");
                    if(std::getenv("LITE_CPP_TEST_GRENADE_SELECTION_ONLY")){
                        const auto selected=trainingExtraStacks_.find(id);
                        if(selected!=trainingExtraStacks_.end()&&selected->second.count>0)trainingSelectedGrenade_=id;
                    }else switchTrainingGrenade(id,true);
                }
            }else if(field==225){
                const auto weapon=object();const auto mode=p.readBit()?static_cast<int>(p.readUInt8()):0;
                if(!p.isError()&&p.atEnd())for(auto& entry:trainingWeapons_)if(entry.second.actor==weapon){
                    auto& owned=entry.second;
                    const auto* rifle=game::training::rifle(owned.itemId);
                    if(!game::training::validFireMode(rifle,mode)){
                        ogbg::log::warn("weapon","unsupported fire mode rejected="+std::to_string(mode)+" weapon="+std::to_string(entry.second.itemId));
                        sendTrainingWeaponCombatState(owned);flush();break;
                    }
                    const bool initialMode=std::chrono::steady_clock::now()<owned.initialFireModeUntil;
                    owned.initialFireModeUntil={};
                    if(initialMode&&mode!=owned.fireMode&&mode==game::training::initialFireMode(
                        rifle->fireModes>=0?rifle->fireModes:game::training::defaultFireModes(rifle->itemId))){
                        if(!sendTrainingWeaponCombatState(owned)||!flush()){close("restored fire mode synchronization failed");return;}
                        ogbg::log::info("weapon","retained transferred fire mode="+std::to_string(owned.fireMode)+" weapon="+std::to_string(owned.itemId));break;
                    }
                    owned.fireMode=mode;sendTrainingWeaponCombatState(owned);flush();ogbg::log::info("weapon","fire mode set="+std::to_string(mode)+" weapon="+std::to_string(owned.itemId));break;
                }
            }else if(field==227){
                const auto pawn=object();const auto method=p.readBit()?p.readIntWrapped(2):0;
                const int reserve=trainingWeaponAmmoReserve();
                if(trainingWeaponGuid_&&!trainingWeaponHolstered_&&!p.isError()&&p.atEnd()&&pawn==playerObjects_.pawn&&reserve>0&&trainingMagazine_<trainingWeaponCapacity()&&!trainingReloading_){
                    startTrainingReload(method);
                }else if(traceUse){ogbg::log::info("ammo","reload request rejected; pawn="+std::to_string(pawn)+" expectedPawn="+std::to_string(playerObjects_.pawn)+" weapon="+std::to_string(trainingWeaponGuid_)+" holstered="+std::to_string(trainingWeaponHolstered_)+" reserve="+std::to_string(reserve)+" clip="+std::to_string(trainingMagazine_)+" capacity="+std::to_string(trainingWeaponCapacity())+" reloading="+std::to_string(trainingReloading_)+" parseError="+std::to_string(p.isError())+" atEnd="+std::to_string(p.atEnd()));}
            }else if(field==230){
                const auto pawn=object(),gun=object();const auto shootId=p.readBit()?p.readUInt32():0,clipId=p.readBit()?p.readUInt32():0;const auto clip=p.readBit()?p.readInt32():0;const auto mode=p.readBit()?p.readIntWrapped(4):0;
                const bool validFire=!p.isError()&&p.atEnd()&&pawn==playerObjects_.pawn&&!trainingWeaponHolstered_&&gun==trainingWeaponGuid_&&game::training::ammunitionEnabled(game::training::rifle(trainingWeaponItemId_))&&clipId==trainingClipId_&&trainingMagazine_>0&&trainingHealth_>0.f;
                if(validFire&&trainingReloading_&&game::training::shellReloadDurations(trainingWeaponItemId_,trainingReloadInitialClip_).loop>0.f){
                    if(!stopTrainingReload()){close("Training shell reload interruption failed");return;}
                    ogbg::log::info("ammo","shell reload interrupted by fire; clip="+std::to_string(trainingMagazine_));
                }
                if(validFire&&!trainingReloading_){trainingFiring_=true;++trainingRemoteFireSequence_;trainingFireStart_=std::chrono::steady_clock::now();trainingFireInitial_=trainingMagazine_;ogbg::log::info("ammo","fire accepted; shootId="+std::to_string(shootId)+" clipId="+std::to_string(clipId)+" clientClip="+std::to_string(clip)+" mode="+std::to_string(mode));}
                else ogbg::log::warn("ammo","fire request rejected; clipId="+std::to_string(clipId)+" expected="+std::to_string(trainingClipId_)+" bits="+std::to_string(bits));
            }else if(field==235){
                const auto pawn=object(),gun=object();const auto clipId=p.readBit()?p.readUInt32():0;const auto remaining=p.readBit()?p.readInt32():0;
                if(!p.isError()&&p.atEnd()&&pawn==playerObjects_.pawn&&gun==trainingWeaponGuid_&&clipId==trainingClipId_&&(trainingFiring_||trainingReloading_)&&remaining>=0&&remaining<=trainingFireInitial_){
                    const float seconds=std::chrono::duration<float>(std::chrono::steady_clock::now()-trainingFireStart_).count();
                    const auto used=trainingFireInitial_-remaining;const auto budget=game::training::weaponShotBudget(trainingWeaponItemId_,seconds);
                    if(used>0&&used<=budget){
                        trainingMagazine_=remaining;
                        if(!trainingFiring_&&!sendTrainingMagazine()){close("Training weapon ammo update failed");return;}
                    }
                    if(!queueTrainingStopFire()){close("Training weapon fire stop failed");return;}
                    ogbg::log::info("ammo","fire stopped; used="+std::to_string(used)+" clip="+std::to_string(trainingMagazine_));
                }
            }
            reader.skipBits(paramEnd-reader.posBits());
        }
        if(reader.posBits()>end)return;reader.skipBits(end-reader.posBits());
    }
}

void UeNetConnection::registerReplayActor(std::int32_t channel,const unsigned char* payload,std::size_t bits,unsigned flags){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const bool vehicle=channel==6||(channel>=11&&channel<=26);
    const bool target=channel==50||channel==51||(channel>=7&&channel<=10)||(channel>=31&&channel<=47);
    if(!vehicle&&!target)return;
    if(vehicle&&(flags&64)){
        BitReader er(payload,bits);
        const bool repExport=er.readBit()!=0;
        if(!repExport){
            const auto count=er.readUInt32();
            auto readExport=[&](auto&self,int depth)->std::pair<std::uint32_t,std::string>{
                if(depth>16||er.isError())return {0,""};
                const auto guid=er.readIntPacked();
                if(!guid)return {0,""};
                const auto eflags=er.readUInt8();
                std::uint32_t outer=0;std::string path;
                if(eflags&1){outer=self(self,depth+1).first;path=er.readString();}
                if(eflags&4)er.readUInt32();
                if(channel==12&&!path.empty())ogbg::log::info("vehicle","ch12 export guid="+std::to_string(guid)+" outer="+std::to_string(outer)+" path="+path);
                if(path.find("Seat")!=std::string::npos)replayVehicleSeats_[channel]=guid;
                return {guid,path};
            };
            for(std::uint32_t i=0;i<count&&i<64&&!er.isError();++i)readExport(readExport,0);
        }
        return;
    }
    if(replayChannelActors_.count(channel)||(flags&64))return;
    BitReader r(payload,bits);
    if(flags&128){unsigned count=0;for(int i=0;i<16;++i)count|=static_cast<unsigned>(r.readBit())<<i;for(unsigned i=0;i<count&&!r.isError();++i)r.readIntPacked();}
    const auto guid=r.readIntPacked();
    if(r.isError()||!guid)return;
    replayChannelActors_[channel]=guid;
    (vehicle?replayVehicles_:replayTargets_)[guid]=channel;
    if(vehicle){
        VehicleState vs;vs.ch=channel;
        const auto arch=r.readIntPacked();
        if(r.readBit()){
            const auto bit=r.readIntWrapped(24);const int bias=1<<(bit+1);const std::uint32_t max=1u<<(bit+2);
            vs.x=(static_cast<int>(r.readIntWrapped(max))-bias)/10.0f;
            vs.y=(static_cast<int>(r.readIntWrapped(max))-bias)/10.0f;
            vs.z=(static_cast<int>(r.readIntWrapped(max))-bias)/10.0f;
        }
        if(r.readBit()){
            vs.pitch=r.readBit()?r.readIntWrapped(65536)*360.0f/65536.0f:0.0f;
            vs.yaw=r.readBit()?r.readIntWrapped(65536)*360.0f/65536.0f:0.0f;
            vs.roll=r.readBit()?r.readIntWrapped(65536)*360.0f/65536.0f:0.0f;
        }
        if(!r.isError())vehicleStates_[guid]=vs;
        if(channel==12){
            r.readBit();r.readBit();
            while(!r.isError()&&r.bitsLeft()>=16){
                const bool props=r.readBit()!=0,actor=r.readBit()!=0;std::uint32_t comp=0,cls=0;
                if(!actor){comp=r.readIntPacked();if(!r.readBit())cls=r.readIntPacked();}
                const auto size=r.readIntPacked();if(r.isError()||size>r.bitsLeft())break;
                ogbg::log::info("vehicle","ch12 init block props="+std::to_string(props)+" actor="+std::to_string(actor)+" comp="+std::to_string(comp)+" cls="+std::to_string(cls)+" size="+std::to_string(size));
                if(comp==64||comp==72){BitReader d=r;d.setNumBits(r.posBits()+size);std::vector<std::uint8_t> raw((size+7)/8,0);for(std::size_t i=0;i<size;++i)if(d.readBit())raw[i/8]|=static_cast<std::uint8_t>(1u<<(i%8));ogbg::log::info("vehicle","ch12 comp="+std::to_string(comp)+" hex="+hex(raw.data(),raw.size()));}
                r.skipBits(size);
            }
        }
        ogbg::log::info("world","vehicle registered guid="+std::to_string(guid)+" ch="+std::to_string(channel)+" arch="+std::to_string(arch)+" pos="+std::to_string(vs.x)+","+std::to_string(vs.y)+","+std::to_string(vs.z)+" yaw="+std::to_string(vs.yaw));
        return;
    }
    ogbg::log::info("world","target registered guid="+std::to_string(guid)+" ch="+std::to_string(channel)+" flags="+std::to_string(flags));
}

void UeNetConnection::registerNativeTarget(std::uint32_t guid,std::int32_t channel){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    replayChannelActors_[channel]=guid;
    replayTargets_[guid]=channel;
    ogbg::log::info("world","native target registered guid="+std::to_string(guid)+" ch="+std::to_string(channel));
}

void UeNetConnection::sendTargetState(std::uint32_t guid,bool up){
    const auto it=replayTargets_.find(guid);if(it==replayTargets_.end())return;
    Bunch b;b.chIndex=it->second;b.chType=kChTypeActor;b.reliable=true;
    queueBunch(b,[&](BitWriter&w){
        BitWriter props(64);props.writeBit(0);props.writeIntPacked(17);props.writeBit(up);props.writeIntPacked(0);game::weapon::content(w,props,true);
        BitWriter args(8);args.writeBit(up);
        BitWriter rpc(32);rpc.writeIntWrapped(13,14);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());game::weapon::content(w,rpc,false);
        if(!up){BitWriter broken(8);BitWriter r2(32);r2.writeIntWrapped(12,14);r2.writeIntPacked(0);game::weapon::content(w,r2,false);}
    });
    flush();
}

void UeNetConnection::tickWorldActors(){
    const auto now=std::chrono::steady_clock::now();
    for(auto it=targetResets_.begin();it!=targetResets_.end();){
        if(now>=it->second){sendTargetState(it->first,true);it=targetResets_.erase(it);}else ++it;
    }
}

void UeNetConnection::enterVehicle(std::uint32_t vehicle,int seat){
    const auto v=replayVehicles_.find(vehicle);
    if(v==replayVehicles_.end()){ogbg::log::warn("vehicle","enter requested for unknown guid "+std::to_string(vehicle));return;}
    const auto ch=v->second;const auto pc=playerObjects_.controller,state=playerObjects_.state;
    if(drivenVehicle_)exitVehicle();
    Bunch cb1;cb1.chIndex=2;cb1.chType=kChTypeActor;cb1.reliable=true;
    queueBunch(cb1,[&](BitWriter&w){
        BitWriter vtArgs(32);vtArgs.writeBit(1);vtArgs.writeIntPacked(vehicle);
        BitWriter vtRpc(64);vtRpc.writeIntWrapped(39,268);vtRpc.writeIntPacked(static_cast<std::uint32_t>(vtArgs.numBits()));vtRpc.serializeBits(vtArgs.data(),vtArgs.numBits());
        game::weapon::content(w,vtRpc,false);
        BitWriter args(64);args.writeBit(1);args.writeIntPacked(vehicle);args.writeBit(1);if(seat){args.writeBit(1);args.writeInt32(seat);}else args.writeBit(0);
        BitWriter rpc(128);rpc.writeIntWrapped(15,18);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());
        w.writeBit(0);w.writeBit(0);w.writeIntPacked(playerObjects_.vehicleUser);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));w.serializeBits(rpc.data(),rpc.numBits());
    });
    Bunch vb;vb.chIndex=ch;vb.chType=kChTypeActor;vb.reliable=true;
    queueBunch(vb,[&](BitWriter&w){
        BitWriter p(256);p.writeBit(0);p.writeIntPacked(13);p.writeIntWrapped(2,4);p.writeIntPacked(16);p.writeIntPacked(pc);p.writeIntPacked(17);p.writeIntPacked(state);p.writeIntPacked(0);
        game::weapon::content(w,p,true);
        BitWriter mp(64);mp.writeBit(0);mp.writeIntPacked(5);mp.writeUInt32(0);mp.writeIntPacked(0);
        w.writeBit(1);w.writeBit(0);w.writeIntPacked(vehicle+10);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(mp.numBits()));w.serializeBits(mp.data(),mp.numBits());
    });
    Bunch cb2;cb2.chIndex=2;cb2.chType=kChTypeActor;cb2.reliable=true;
    queueBunch(cb2,[&](BitWriter&w){
        BitWriter pcProps(256);pcProps.writeBit(0);pcProps.writeIntPacked(16);pcProps.writeIntPacked(vehicle);
        const auto vs=vehicleStates_.find(vehicle);
        if(vs!=vehicleStates_.end()&&(vs->second.x!=0.0f||vs->second.y!=0.0f||vs->second.z!=0.0f)){
            pcProps.writeIntPacked(18);pcProps.writeFloat(vs->second.x);pcProps.writeFloat(vs->second.y);pcProps.writeFloat(vs->second.z);
        }
        pcProps.writeIntPacked(0);
        game::weapon::content(w,pcProps,true);
    });
    Bunch pb;pb.chIndex=trainingPawnChannel_;pb.chType=kChTypeActor;pb.reliable=true;
    queueBunch(pb,[&](BitWriter&w){BitWriter p(256);p.writeBit(0);p.writeIntPacked(13);p.writeIntWrapped(1,4);p.writeIntPacked(16);p.writeIntPacked(0);p.writeIntPacked(30);p.writeUInt8(0);p.writeIntPacked(87);p.writeUInt32(0x00080000u);p.writeIntPacked(0);game::weapon::content(w,p,true);});
    drivenVehicle_=vehicle;flush();
    ogbg::log::info("vehicle","entered vehicle guid="+std::to_string(vehicle)+" ch="+std::to_string(ch)+" seat="+std::to_string(seat));
}

void UeNetConnection::exitVehicle(){
    if(!drivenVehicle_)return;
    const auto vehicle=drivenVehicle_;
    const auto v=replayVehicles_.find(vehicle);drivenVehicle_=0;
    if(v!=replayVehicles_.end()){
        Bunch vb;vb.chIndex=v->second;vb.chType=kChTypeActor;vb.reliable=true;
        queueBunch(vb,[&](BitWriter&w){
            BitWriter p(128);p.writeBit(0);p.writeIntPacked(13);p.writeIntWrapped(1,4);p.writeIntPacked(16);p.writeIntPacked(0);p.writeIntPacked(17);p.writeIntPacked(0);p.writeIntPacked(0);
            game::weapon::content(w,p,true);
            BitWriter mp(128);mp.writeBit(0);mp.writeIntPacked(5);mp.writeUInt32(0x3f800000u);mp.writeIntPacked(6);mp.writeUInt32(0);mp.writeIntPacked(7);mp.writeUInt32(0);mp.writeIntPacked(0);
            w.writeBit(1);w.writeBit(0);w.writeIntPacked(vehicle+10);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(mp.numBits()));w.serializeBits(mp.data(),mp.numBits());
        });
    }
    Bunch pb;pb.chIndex=trainingPawnChannel_;pb.chType=kChTypeActor;pb.reliable=true;
    queueBunch(pb,[&](BitWriter&w){BitWriter p(256);p.writeBit(0);p.writeIntPacked(13);p.writeIntWrapped(2,4);p.writeIntPacked(16);p.writeIntPacked(playerObjects_.controller);p.writeIntPacked(30);p.writeUInt8(1);p.writeIntPacked(87);p.writeUInt32(8);p.writeIntPacked(0);game::weapon::content(w,p,true);});
    Bunch cb;cb.chIndex=2;cb.chType=kChTypeActor;cb.reliable=true;
    queueBunch(cb,[&](BitWriter&w){
        BitWriter pcProps(32);pcProps.writeBit(0);pcProps.writeIntPacked(16);pcProps.writeIntPacked(playerObjects_.pawn);pcProps.writeIntPacked(0);
        game::weapon::content(w,pcProps,true);
        BitWriter vtArgs(32);vtArgs.writeBit(1);vtArgs.writeIntPacked(playerObjects_.pawn);
        BitWriter vtRpc(64);vtRpc.writeIntWrapped(39,268);vtRpc.writeIntPacked(static_cast<std::uint32_t>(vtArgs.numBits()));vtRpc.serializeBits(vtArgs.data(),vtArgs.numBits());
        game::weapon::content(w,vtRpc,false);
        BitWriter args(128);args.writeBit(1);args.writeBit(0);
        const auto vs=vehicleStates_.find(vehicle);
        if(vs!=vehicleStates_.end()&&(vs->second.x!=0.0f||vs->second.y!=0.0f||vs->second.z!=0.0f)){
            args.writeBit(1);args.writeFloat(vs->second.x);args.writeFloat(vs->second.y-200.0f);args.writeFloat(vs->second.z+60.0f);
        }else args.writeBit(0);
        BitWriter rpc(160);rpc.writeIntWrapped(16,18);rpc.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));rpc.serializeBits(args.data(),args.numBits());
        w.writeBit(0);w.writeBit(0);w.writeIntPacked(playerObjects_.vehicleUser);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(rpc.numBits()));w.serializeBits(rpc.data(),rpc.numBits());
    });
    flush();ogbg::log::info("vehicle","exited vehicle");
}

void UeNetConnection::maybeHandleVehicleAndTargets(const Bunch& bunch,BitReader& reader){
    const auto dv=drivenVehicle_?replayVehicles_.find(drivenVehicle_):replayVehicles_.end();
    const bool onDriven=dv!=replayVehicles_.end()&&bunch.chIndex==dv->second;
    if(!nativePlayer_||(bunch.chIndex!=2&&bunch.chIndex<9000&&!onDriven)||bunch.hasPackageMapExports||bunch.partial)return;
    while(!reader.isError()&&reader.bitsLeft()>=10){
        const bool props=reader.readBit()!=0,actor=reader.readBit()!=0;ClientObjectReference comp;
        if(!actor&&!readClientObjectReference(reader,comp))return;
        const auto size=reader.readIntPacked();if(reader.isError()||size>reader.bitsLeft())return;const auto end=reader.posBits()+size;
        if(onDriven){
            if(!props&&!actor&&(comp.guid==drivenVehicle_+8||comp.guid==drivenVehicle_+10)){
                // Consume VehicleSyncComponent / MovementComp updates cleanly without sending handle 4.
            }else if(comp.guid!=drivenVehicle_+8&&comp.guid!=drivenVehicle_+10){
                BitReader dump=reader;dump.setNumBits(end);std::vector<std::uint8_t> raw((size+7)/8,0);for(std::size_t i=0;i<size&&i<2048;++i)if(dump.readBit())raw[i/8]|=static_cast<std::uint8_t>(1u<<(i%8));
                ogbg::log::info("vehicle","driven ch="+std::to_string(bunch.chIndex)+" props="+std::to_string(props)+" actor="+std::to_string(actor)+" comp="+comp.path+"("+std::to_string(comp.guid)+") size="+std::to_string(size)+" data="+hex(raw.data(),raw.size()));
            }
        }else if(bunch.chIndex>=9000){
            const bool ballisticsComponent=!props&&!actor&&comp.path.find("TslBallisticsComp")!=std::string::npos;
            const bool hitTrace=std::getenv("LITE_CPP_TEST_FFA_HIT_TRACE")!=nullptr;
            const bool damageEnabled=std::getenv("LITE_CPP_TEST_FFA_DAMAGE_PROBE")!=nullptr;
            if(ballisticsComponent&&(damageEnabled||hitTrace)){
                if(const auto fire=game::ffa::readBallisticsFireRpc(reader,size)){
                    const auto now=std::chrono::steady_clock::now();
                    periverkaObservedFires_.erase(std::remove_if(periverkaObservedFires_.begin(),periverkaObservedFires_.end(),[&](const auto& old){return now-old.when>std::chrono::seconds(5);}),periverkaObservedFires_.end());
                    if(periverkaObservedFires_.size()>=128)periverkaObservedFires_.erase(periverkaObservedFires_.begin());
                    const bool accepted=trainingFiring_&&!trainingWeaponHolstered_&&trainingWeaponGuid_&&trainingWeaponInstance_>0&&bunch.chIndex==trainingWeaponChannel_;
                    if (accepted && battleRoyaleThrowableSweep_ &&
                        std::none_of(periverkaObservedFires_.begin(), periverkaObservedFires_.end(), [&](const auto& old) {
                            return old.acceptedWhileFiring && old.id == fire->attackId &&
                                old.weaponInstance == trainingWeaponInstance_;
                        })) {
                        ++trainingRemoteShotSequence_;
                        trainingRemoteShotInstance_ = trainingWeaponInstance_;
                        trainingRemoteShotView_.reset();
                        if (trainingHasClientView_) {
                            trainingRemoteShotView_ = game::ffa::RemoteShotView{trainingClientView_, remoteMotion_.aimOffsets};
                        }
                        if (trainingRemoteShotView_ && std::getenv("LITE_CPP_OBSERVER_INPUT_TRACE"))
                            ogbg::log::info("observer", "Player shot sequence=" + std::to_string(trainingRemoteShotSequence_) +
                                " view=" + std::to_string(trainingRemoteShotView_->rotation));
                    }
                    watchLastFire_=now;
                    watch::Fields fireEvidence;fireEvidence.integer("id",watchPlayerId_).integer("attack",fire->attackId)
                        .integer("instance",trainingWeaponInstance_).num("weapon",trainingWeaponItemId_)
                        .integer("view",trainingClientView_).vec("position",trainingClientLocation_)
                        .boolean("context_accepted",accepted).str("source","client_rpc");
                    const auto watchFire=recordWeaponFire(fireEvidence,now);
                    const bool watchFireQueued=watch::emit("fire",fireEvidence);
                    if(watchFire&&!watchFireQueued)watchWeaponWindow_.noteExternalDrop();
                    std::optional<VehicleHitSource> vehicleSource;
                    if (accepted && battleRoyaleVehicleHitSource_ && now >= battleRoyaleVehicleHitSource_->when &&
                        now-battleRoyaleVehicleHitSource_->when <= std::chrono::milliseconds(250)) {
                        vehicleSource = battleRoyaleVehicleHitSource_;
                        vehicleSource->when = now; // Server receipt; never a client rewind timestamp.
                    }
                    periverkaObservedFires_.push_back({fire->attackId,now,trainingWeaponItemId_,trainingWeaponInstance_,bunch.chIndex,accepted,{},watchFire,watchFireQueued,vehicleSource});
                    if(hitTrace)ogbg::log::info("ffa-hit-trace","ballistics fire field="+std::to_string(fire->field)+" attackId="+std::to_string(fire->attackId));
                }
                else if(hitTrace&&periverkaFireTraceCount_<32){
                    BitReader probe=reader;probe.setNumBits(end);
                    const auto field=probe.readIntWrapped(18);const auto args=probe.readIntPacked();
                    if(!probe.isError()&&(field==8||field==9)){
                        ++periverkaFireTraceCount_;
                        const auto kept=(std::min)(probe.bitsLeft(),std::size_t(64));
                        std::vector<unsigned char> bytes((kept+7)/8,0);probe.serializeBits(bytes.data(),kept);
                        ogbg::log::info("ffa-hit-trace","unparsed ballistics fire field="+std::to_string(field)+" args="+std::to_string(args)+" data="+hex(bytes.data(),bytes.size()));
                    }
                }
            }
            // Hit processing also runs with diagnostic logging disabled.
            if(ballisticsComponent&&size>200&&(damageEnabled||hitTrace)){
                const bool logDetails=hitTrace&&periverkaHitTraceCount_<64;
                if(logDetails)++periverkaHitTraceCount_;
                const auto fallbackPawn=ffaProxyOwners_.size()==1?ffaProxyOwners_.begin()->first:0;
                const auto expectedMesh=fallbackPawn?objectIds_.named(fallbackPawn,"CharacterMesh0",true):0;
                const bool structured=std::getenv("LITE_CPP_TEST_FFA_STRUCTURED_HITS")!=nullptr;
                if(structured&&damageEnabled){
                    const auto reports=game::ffa::readReportedHitsRpc(reader,size,[&](std::uint32_t guid,const ClientObjectReference& mesh){
                        if(battleRoyaleVehicleAccess_&&mesh.guid==1&&mesh.outer&&mesh.outer->guid==guid&&
                           (mesh.path=="VehicleCollision"||mesh.path=="VehicleMesh"||
                            game::training::vehicleWheelIndex(mesh.path)>=0)&&battleRoyaleVehicleByActor(guid))return true;
                        if(!ffaProxyOwners_.count(guid))return false;
                        const auto mappedMesh=objectIds_.named(guid,"CharacterMesh0",true);
                        return game::ffa::matchesReportedMesh(guid,mesh,mappedMesh);
                    },battleRoyaleVehicleAccess_||battleRoyaleDoorHit_?game::ffa::ReportedBoneNames::InlineOrNone:
                                               game::ffa::ReportedBoneNames::InlineOnly, bool(battleRoyaleDoorHit_));
                    if(reports){
                        const auto now=std::chrono::steady_clock::now();
                        for(const auto& hit:*reports){
                            const auto fire=std::find_if(periverkaObservedFires_.rbegin(),periverkaObservedFires_.rend(),[&](const auto& f){return f.id==hit.attackId&&f.channel==bunch.chIndex&&now-f.when<=std::chrono::seconds(5);});
                            watch::ShotLink watchLink;
                            if(fire!=periverkaObservedFires_.rend())watchLink={fire->watchFireId,watch::writer().relativeMs(fire->when),watch::writer().relativeMs(now),fire->watchFireQueued};
                            else watchLink.hitReceivedMs=watch::writer().relativeMs(now);
                            watch::Fields evidence;evidence.integer("id",watchPlayerId_).integer("attack",hit.attackId)
                                .integer("pellet",hit.ammoId).integer("target_actor",hit.reported.actorGuid)
                                .str("bone",hit.reported.bone).str("source","client_rpc");
                            if(auto owner=ffaProxyOwners_.find(hit.reported.actorGuid);owner!=ffaProxyOwners_.end())evidence.integer("target",owner->second);
                            if(hit.reported.impact){const auto& impact=*hit.reported.impact;evidence.vec("point",impact.point).vec("origin",impact.origin).vec("direction",impact.direction).num("distance",impact.distance);}
                            evidence.link(watchLink).str("decision","client_claim_only")
                                .boolean("fire_context_accepted",fire!=periverkaObservedFires_.rend()&&fire->acceptedWhileFiring);
                            watch::emit("hit_report",evidence);
                            const auto disposition=[&](const char* decision,const char* reason){
                                if(weaponBehaviorEnabled())watch::emit("hit_disposition",watch::Fields().integer("id",watchPlayerId_)
                                    .integer("attack",hit.attackId).integer("pellet",hit.ammoId).integer("target_actor",hit.reported.actorGuid)
                                    .link(watchLink).str("decision",decision).str("reason",reason));
                            };
                            if(fire==periverkaObservedFires_.rend()||!fire->acceptedWhileFiring){disposition("rejected","missing_or_unaccepted_firing_context");continue;}
                            // Cosmetic water only: preserve the native actor-hit
                            // veto without changing telemetry/damage decisions.
                            cancelWaterImpact(hit.attackId);
                            const auto* weapon=game::training::rifle(fire->weaponId);if(!weapon){disposition("rejected","unknown_weapon_definition");continue;}
                            const auto door=hit.worldActor.guid && hit.reported.impact
                                ? battleRoyaleDoorKey(hit.worldActor) : std::nullopt;
                            bool extraDoor = false;
                            if(hit.worldActor.guid) {
                                if(!door)continue;
                                if(hit.worldMesh.guid) {
                                    std::vector<std::string> path;
                                    if(!clientObjectHierarchy(hit.worldMesh,path) || path.size()<2 ||
                                        path[1]!=door->second)continue;
                                    extraDoor=path.front()=="DoorMeshEx";
                                }
                            }
                            const bool shotgun=weapon->ammoId==304001;
                            if(shotgun&&(fire->weaponId<104001||fire->weaponId>104003))continue;
                            const unsigned maximum=shotgun?9u:1u; // measured S686/S1897/S12K BulletNumSingleShot
                            if(fire->hitAmmoIds.count(hit.ammoId)||fire->hitAmmoIds.size()>=maximum||periverkaHitProbes_.size()>=64){disposition("rejected","duplicate_pellet_or_probe_budget");continue;}
                            fire->hitAmmoIds.insert(hit.ammoId);
                            if(door) {
                                disposition("world_hit","door");
                                battleRoyaleDoorHit_(*door,extraDoor,fire->weaponId,*hit.reported.impact);
                                continue;
                            }
                            if(battleRoyaleVehicleAccess_&&battleRoyaleVehicleByActor(hit.reported.actorGuid)){
                                if (!hit.reported.impact || !fire->vehicleSource) {
                                    disposition("rejected","vehicle_hit_missing_impact_or_accepted_fire_pose");
                                    continue;
                                }
                                const auto reason = applyBattleRoyaleVehicleHit(hit.reported.actorGuid,
                                    hit.reported.bone,*hit.reported.impact,*fire->vehicleSource,now);
                                disposition(reason ? "rejected" : "world_hit",
                                    reason ? reason : "vehicle_pose_and_static_geometry_validated");
                                continue;
                            }
                            periverkaHitProbes_.push_back({hit.attackId,fire->weaponInstance,fire->weaponId,hit.reported.bone,hit.reported.impact,shotgun?hit.ammoId:std::uint16_t(0),ffaProxyOwners_.at(hit.reported.actorGuid),now,game::erangel::BotHitHistory::window(watchRttMs_),watchLink});
                            disposition("queued","server_pose_and_geometry_validation_pending");
                            if(logDetails)ogbg::log::info("ffa-hit-trace","decoded hit attack="+std::to_string(hit.attackId)+" ammo="+std::to_string(hit.ammoId)+" bone="+hit.reported.bone);
                        }
                    }else if(logDetails)ogbg::log::warn("ffa-hit-trace","structured hit list rejected");
                }
                if(!structured&&fallbackPawn)if(const auto hit=game::ffa::findSingleReportedHitRpc(reader,size,fallbackPawn,expectedMesh)){
                    if(logDetails)ogbg::log::info("ffa-hit-trace","reported player hit guid="+std::to_string(hit->actorGuid)+" bone="+hit->bone);
                    const auto now=std::chrono::steady_clock::now();std::vector<std::uint32_t> recent;
                    for(const auto& fire:periverkaObservedFires_)if(now-fire.when<=std::chrono::seconds(5))recent.push_back(fire.id);
                    if(const auto linked=game::ffa::correlateReportedHit(reader,size,fallbackPawn,recent,expectedMesh)){
                        if(logDetails)ogbg::log::info("ffa-hit-trace","diagnostic fire-hit correlation attackId="+std::to_string(linked->attackId));
                        if(damageEnabled&&periverkaHitProbes_.size()<64){
                            const auto observed=std::find_if(periverkaObservedFires_.rbegin(),periverkaObservedFires_.rend(),[&](const auto& f){return f.id==linked->attackId&&f.channel==bunch.chIndex&&now-f.when<=std::chrono::seconds(5);});
                            const auto* firingWeapon=observed==periverkaObservedFires_.rend()?nullptr:game::training::rifle(observed->weaponId);
                            if(observed!=periverkaObservedFires_.rend()&&firingWeapon&&firingWeapon->ammoId!=304001&&observed->acceptedWhileFiring)
                                periverkaHitProbes_.push_back({linked->attackId,observed->weaponInstance,observed->weaponId,linked->reported.bone,linked->reported.impact,0,ffaProxyOwners_.at(fallbackPawn),now,game::erangel::BotHitHistory::window(watchRttMs_),
                                    {observed->watchFireId,watch::writer().relativeMs(observed->when),watch::writer().relativeMs(now),observed->watchFireQueued}});
                        }
                    }
                }
                if(logDetails){
                    const auto kept=(std::min)(static_cast<std::size_t>(size),static_cast<std::size_t>(4096));
                    BitReader copy=reader;copy.setNumBits(end);std::vector<unsigned char> bytes((kept+7)/8,0);
                    for(std::size_t i=0;i<kept;++i)if(copy.readBit())bytes[i/8]|=static_cast<unsigned char>(1u<<(i%8));
                    ogbg::log::info("ffa-hit-trace","channel="+std::to_string(bunch.chIndex)+" component="+comp.path+" bits="+std::to_string(size)+" data="+hex(bytes.data(),bytes.size()));
                }
            }
            if(ballisticsComponent&&size>200&&!replayTargets_.empty()){
                for(std::uint32_t o=0;o+16<=size;++o){
                    BitReader q=reader;q.setNumBits(end);q.skipBits(o);
                    ClientObjectReference actorRef,compRef;
                    if(readClientObjectReference(q,actorRef)&&replayTargets_.count(actorRef.guid)&&
                       readClientObjectReference(q,compRef)&&compRef.guid==1&&compRef.outer&&compRef.outer->guid==actorRef.guid&&!compRef.path.empty()){
                        ogbg::log::info("target","hit target guid="+std::to_string(actorRef.guid)+" ch="+std::to_string(replayTargets_[actorRef.guid])+" comp="+compRef.path);
                        if(!targetResets_.count(actorRef.guid)){
                            sendTargetState(actorRef.guid,false);
                            targetResets_[actorRef.guid]=std::chrono::steady_clock::now()+std::chrono::seconds(3);
                        }
                        break;
                    }
                }
            }
        }else if(!battleRoyaleVehicleAccess_&&!props&&!actor&&(comp.guid==playerObjects_.vehicleUser||comp.path=="BP_VehicleUser")){
            const auto field=reader.readIntWrapped(18);const auto bits=reader.readIntPacked();
            if(reader.isError()||reader.posBits()>end||bits>end-reader.posBits())return;
            BitReader p=reader;p.setNumBits(reader.posBits()+bits);
            ogbg::log::info("vehicle","VehicleUser rpc field="+std::to_string(field)+" bits="+std::to_string(bits));
            if(field==7){
                std::uint32_t guid=0;ClientObjectReference ref;
                if(p.readBit()&&readClientObjectReference(p,ref))guid=ref.guid;
                const int seat=p.readBit()?p.readInt32():0;
                if(drivenVehicle_&&(!guid||guid==drivenVehicle_))exitVehicle();
                else if(guid&&!p.isError())enterVehicle(guid,seat);
            }else if(field==9||field==6){
                if(field==9)exitVehicle();
            }
        }
        if(reader.posBits()>end)return;reader.skipBits(end-reader.posBits());
    }
}

#include "ErangelVehicleReplication.inl"

void UeNetConnection::handleBattleRoyaleDoor(BitReader& arguments) {
    ClientObjectReference reference;
    if (!arguments.readBit() || !readClientObjectReference(arguments, reference)) return;
    const bool extraDoor = arguments.readBit() != 0;
    if (arguments.isError() || !arguments.atEnd()) return;
    if (const auto key = battleRoyaleDoorKey(reference)) battleRoyaleDoorRequest_(*key, extraDoor);
}

bool UeNetConnection::clientObjectHierarchy(const ClientObjectReference& reference, std::vector<std::string>& path) const {
    for (auto* part = &reference; part && part->guid; part = part->outer.get()) {
        if (part->guid == 1) {
            path.push_back(part->path);
        } else {
            std::vector<std::string> known;
            if (!objectIds_.hierarchy(part->guid, known)) return false;
            path.insert(path.end(), known.begin(), known.end());
            break;
        }
    }
    return !path.empty();
}

std::optional<game::erangel::DoorKey> UeNetConnection::battleRoyaleDoorKey(const ClientObjectReference& reference) const {
    std::vector<std::string> path;
    constexpr const char* mapPath = "/Game/Maps/PUBG_Forest/PUBG_Forest/";
    if (!clientObjectHierarchy(reference,path) || path.size() != 4 ||
        path[1] != "PersistentLevel" || path[3] != mapPath + path[2] ||
        path[0].find("_BP_Door")==std::string::npos) return {};
    std::string tile = path[2];
    std::transform(tile.begin(), tile.end(), tile.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return game::erangel::DoorKey{tile, path.front()};
}

bool UeNetConnection::syncBattleRoyaleDoor(const game::erangel::DoorKey& key, const game::erangel::Door& door) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!nativePlayer_ || closed_) return false;
    Bunch bunch;
    bunch.chType = kChTypeActor;
    bunch.reliable = true;
    const auto existing = battleRoyaleDoorChannels_.find(key);
    if (existing != battleRoyaleDoorChannels_.end()) {
        bunch.chIndex = existing->second;
    } else {
        if (battleRoyaleNextDoorChannel_ == 6000) battleRoyaleNextDoorChannel_ = 8000;
        if (battleRoyaleNextDoorChannel_ >= 8999) return false;
        const std::string tile = "PUBG_Forest_x" + key.first.substr(13);
        const std::array<std::string, 4> paths{
            "/Game/Maps/PUBG_Forest/PUBG_Forest/" + tile, tile, "PersistentLevel", key.second};
        std::array<std::uint32_t, 4> guids{};
        std::uint32_t outer = 0;
        for (std::size_t i = 0; i < paths.size(); ++i) {
            guids[i] = objectIds_.named(outer, paths[i], false);
            if (!guids[i]) return false;
            outer = guids[i];
        }
        bunch.chIndex = battleRoyaleNextDoorChannel_++;
        bunch.open = true;
        bunch.partial = true;
        bunch.partialInitial = true;
        bunch.hasPackageMapExports = true;
        if (!queueBunch(bunch, [&](BitWriter& writer) {
            writer.writeBit(0);
            writer.writeUInt32(static_cast<std::uint32_t>(paths.size()));
            for (std::size_t i = 0; i < paths.size(); ++i) {
                writer.writeIntPacked(guids[i]);
                writer.writeUInt8(1);
                writer.writeIntPacked(i ? guids[i - 1] : 0);
                if (i) writer.writeUInt8(0);
                writer.writeString(paths[i]);
            }
        })) return false;
        bunch.open = false;
        bunch.partialInitial = false;
        bunch.partialFinal = true;
        bunch.hasPackageMapExports = false;
        bunch.hasMustBeMappedGuids = true;
        if (!queueBunch(bunch, [&](BitWriter& writer) {
            game::inventory::u16(writer, 1);
            writer.writeIntPacked(guids.back());
            writer.writeIntPacked(guids.back());
        })) return false;
        battleRoyaleDoorChannels_.emplace(key, bunch.chIndex);
        bunch.partial = false;
        bunch.partialFinal = false;
        bunch.hasMustBeMappedGuids = false;
    }
    return queueBunch(bunch, [&](BitWriter& writer) {
        BitWriter state(128);
        state.writeBit(0);
        if (door.broken(false)) { state.writeIntPacked(16); state.writeBit(1); }
        if (door.broken(true)) { state.writeIntPacked(17); state.writeBit(1); }
        state.writeIntPacked(18); state.writeInt32(door.open[0]);
        state.writeIntPacked(19); state.writeInt32(door.open[1]);
        state.writeIntPacked(0);
        game::weapon::content(writer, state, true);
    });
}


void UeNetConnection::bindPlayerWatch(unsigned id,const std::string& name,const std::string& account,bool observer,bool battleRoyale){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!watch::writer().enabled())return;
    const auto match=watch::writer().match();
    if(watchPlayerId_==id&&watchName_==name&&watchAccount_==account&&watchMatch_==match&&watchObserver_==observer&&watchBattleRoyale_==battleRoyale)return;
    if(watchMatch_!=match){
        if(watchWeaponWindow_.active())watch::emit("weapon_quality",watch::Fields().integer("id",id)
            .str("previous_match",watchMatch_).str("reason","previous_match_window_interrupted_by_match_boundary"));
        watchWeaponWindow_={};watchWeaponMetadata_.clear();watchWeaponMetadataSequence_=0;watchPreviousSampleMs_=-1;
        watchAcceptedKnown_=false;watchPhase_=-1;
    }
    watchPlayerId_=id;watchName_=name;watchAccount_=account;watchObserver_=observer;watchBattleRoyale_=battleRoyale;
    watchMatch_=match;watchInventory_.clear();
    watch::emit("player",watch::Fields().integer("id",id).str("name",name).str("login_identity",account)
        .str("identity_source","native_login; not independent account authentication").str("endpoint",address_).boolean("observer",observer).boolean("bot",false));
}

bool UeNetConnection::weaponBehaviorEnabled()const{
    return watchPlayerId_&&watchMatch_==watch::writer().match()&&watch::weaponBehaviorEligible(watchBattleRoyale_,nativePlayer_,watchObserver_||observerOnly_,watch::writer().enabled())&&!closed_;
}
watch::Fields UeNetConnection::weaponBehaviorState(std::chrono::steady_clock::time_point now)const{
    watch::Fields fields;const auto ms=watch::writer().relativeMs(now);
    const auto receive=[&](const char* key,std::chrono::steady_clock::time_point at){
        if(at==std::chrono::steady_clock::time_point{})fields.raw(key,"null");else fields.signedInteger(key,watch::writer().relativeMs(at));
    };
    fields.raw("client_move_time",trainingHasClientMove_?watch::number(trainingClientTime_):"null")
        .boolean("move_resolved",remoteMotion_.valid).boolean("control_view_known",trainingHasClientView_)
        .raw("control_view",trainingHasClientView_?std::to_string(trainingClientView_):"null")
        .raw("ads",watchAdsKnown_?(trainingAimingDownSight_?"true":"false"):"null")
        .raw("shoulder",watchShoulderKnown_?(trainingShoulderFiring_?"true":"false"):"null")
        .raw("zoom",watchZoomKnown_?std::to_string(trainingWeaponZoom_):"null")
        .num("move_mode",remoteMotion_.mode).num("pose",remoteMotion_.pose()).num("lean",remoteMotion_.peek)
        .boolean("sprint",trainingSprinting_).num("vehicle",battleRoyaleVehicleChannel_).num("seat",battleRoyaleVehicleSeat_)
        .boolean("holstered",trainingWeaponHolstered_).num("held_actor",heldWeaponActor())
        .num("magazine",trainingMagazine_).num("reserve",trainingWeaponAmmoReserve())
        .boolean("firing",trainingFiring_).boolean("reloading",trainingReloading_)
        .integer("reload_sequence",trainingRemoteReloadSequence_).integer("fire_sequence",trainingRemoteFireSequence_)
        .num("capacity",trainingWeaponCapacity()).num("reload_method",trainingReloadMethod_)
        .num("reload_ammo",trainingRemoteReloadAmmo_).num("reload_duration_ms",trainingReloadDurationMs_)
        .signedInteger("reload_remaining_ms",trainingReloading_?(std::max)(std::int64_t(0),std::chrono::duration_cast<std::chrono::milliseconds>(trainingReloadEnd_-now).count()):0)
        .raw("client_weapon_cooldown_ms","null")
        .raw("rtt_ms",watchRttMs_?watch::number(*watchRttMs_):"null").integer("naks",watchNaks_)
        .raw("phase",watchPhase_>=0?std::to_string(watchPhase_):"null");
    if(trainingHasClientMove_)fields.vec("reported_position",trainingClientLocation_);else fields.raw("reported_position","null");
    fields.vec("reported_derived_velocity",remoteMotion_.velocity);
    if(watchAcceptedKnown_)fields.vec("accepted_position",watchAcceptedPosition_).signedInteger("accepted_position_age_ms",std::chrono::duration_cast<std::chrono::milliseconds>(now-watchAcceptedAt_).count());
    else fields.raw("accepted_position","null").raw("accepted_position_age_ms","null");
    if(remoteMotion_.aimOffsets){const auto& a=*remoteMotion_.aimOffsets;fields.raw("aim_offsets","["+std::to_string(a[0])+","+std::to_string(a[1])+","+std::to_string(a[2])+"]");}
    else fields.raw("aim_offsets","null");
    receive("movement_received_ms",remoteMotionReceived_);receive("view_received_ms",watchViewReceived_);
    receive("aim_offsets_received_ms",watchAimReceived_);receive("ads_received_ms",watchAdsReceived_);
    receive("shoulder_received_ms",watchShoulderReceived_);receive("zoom_received_ms",watchZoomReceived_);
    if(watchPreviousSampleMs_>=0)fields.signedInteger("sample_gap_ms",ms-watchPreviousSampleMs_);else fields.raw("sample_gap_ms","null");
    return fields;
}
void UeNetConnection::emitWeaponMetadata(std::chrono::steady_clock::time_point now){
    watch::Fields fields;fields.num("held_actor",heldWeaponActor()).boolean("holstered",trainingWeaponHolstered_);
    bool found=false;
    for(const auto& entry:trainingWeapons_)if(entry.second.actor==heldWeaponActor()){
        const auto& gun=entry.second;found=true;
        fields.num("weapon",gun.itemId).integer("instance",gun.instance).str("slot",entry.first)
            .num("capacity",trainingWeaponCapacity(gun)).num("fire_mode",gun.fireMode)
            .num("native_shot_interval_ms",game::training::weaponShotInterval(gun.itemId)*1000.f);
        std::string attachments;int scope=0;
        for(const auto& fitting:gun.attachments){if(!attachments.empty())attachments+=',';
            attachments+="["+std::to_string(fitting.first)+","+std::to_string(fitting.second.itemId)+","+std::to_string(fitting.second.instance)+"]";
            if(fitting.first==4)scope=fitting.second.itemId;
        }
        fields.raw("attachments","["+attachments+"]").num("scope_item",scope);break;
    }
    if(!found)fields.raw("weapon","null").raw("instance","null").raw("capacity","null")
        .raw("fire_mode","null").raw("attachments","null").raw("scope_item","null");
    if(fields.text==watchWeaponMetadata_)return;
    auto evidence=fields;evidence.integer("id",watchPlayerId_).integer("metadata_seq",watchWeaponMetadataSequence_+1)
        .signedInteger("state_server_ms",watch::writer().relativeMs(now)).str("source","held server weapon state; attachment socket,item,instance");
    // Only cache metadata after it has entered the recorder queue. A failed enqueue retries later.
    if(watch::emit("weapon_state",evidence)){watchWeaponMetadata_=fields.text;++watchWeaponMetadataSequence_;}
}
void UeNetConnection::recordWeaponBehavior(const float* accepted,int phase) noexcept{
    try{
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if(!weaponBehaviorEnabled())return;
        const auto now=std::chrono::steady_clock::now();const auto ms=watch::writer().relativeMs(now);
        if(accepted){std::copy_n(accepted,3,watchAcceptedPosition_);watchAcceptedKnown_=true;watchAcceptedAt_=now;watchPhase_=phase;}
        auto sink=[&](const char* type,const watch::Fields& value){auto fields=value;fields.integer("id",watchPlayerId_);return watch::emit(type,fields);};
        emitWeaponMetadata(now);
        auto fields=weaponBehaviorState(now);fields.integer("metadata_seq",watchWeaponMetadataSequence_);
        if(watchWeaponWindow_.sample(ms,fields.text,sink))watchPreviousSampleMs_=ms;
        watchWeaponWindow_.quality(ms,watch::writer().dropped(),watch::writer().ioErrors(),watch::writer().limited(),sink);
    }catch(...){}
}
std::uint64_t UeNetConnection::recordWeaponFire(watch::Fields& evidence,std::chrono::steady_clock::time_point now) noexcept{
    try{
        if(!weaponBehaviorEnabled())return 0;
        recordWeaponBehavior();emitWeaponMetadata(now);
        const auto event=watch::writer().nextFireId();const auto ms=watch::writer().relativeMs(now);
        auto sink=[&](const char* type,const watch::Fields& value){auto fields=value;fields.integer("id",watchPlayerId_);return watch::emit(type,fields);};
        const auto window=watchWeaponWindow_.fire(ms,event,sink);
        auto state=weaponBehaviorState(now);
        // Existing fire already contains id, weapon, instance, view and position.
        evidence.integer("fire_event_id",event).integer("window_id",window.window).integer("metadata_seq",watchWeaponMetadataSequence_)
            .signedInteger("server_received_ms",ms).str("weapon_behavior_extension","v1");
        if(!state.text.empty())evidence.text+=','+state.text;
        return event;
    }catch(...){return 0;}
}
void UeNetConnection::finishWeaponBehavior(const char* reason) noexcept{
    try{
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if(!watchWeaponWindow_.active())return;
        auto sink=[&](const char* type,const watch::Fields& value){auto fields=value;fields.integer("id",watchPlayerId_);return watch::emit(type,fields);};
        watchWeaponWindow_.finish(watch::writer().relativeMs(),reason,true,sink);
    }catch(...){}
}

bool UeNetConnection::playerWatchFast()const{
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return trainingFiring_||std::chrono::steady_clock::now()-watchLastFire_<std::chrono::seconds(3);
}
std::string UeNetConnection::playerWatchRow(unsigned id,const float* accepted,int phase){
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if(!nativePlayer_||closed_||!trainingHasClientMove_||watchObserver_)return {};
    const auto* p=accepted?accepted:trainingClientLocation_;
    const auto n=[](double v){return watch::number(v);};
    std::string row="["+std::to_string(id);
    for(int i=0;i<3;++i)row+=','+n(p[i]);
    for(int i=0;i<3;++i)row+=','+n(trainingClientLocation_[i]);
    for(float v:remoteMotion_.velocity)row+=','+n(v);
    const auto mode=remoteMotion_.mode;const int pose=remoteMotion_.pose(),peek=remoteMotion_.peek;
    const int vehicle=battleRoyaleVehicleChannel_,seat=battleRoyaleVehicleSeat_;
    row+=','+std::to_string(trainingClientView_)+','+n(trainingHealth_)+','+n(trainingBoost_)+','+std::to_string(trainingWeaponItemId_)+','+std::to_string(trainingMagazine_)+','+std::to_string(trainingAmmoReserve_);
    row+=','+std::to_string(mode)+','+std::to_string(pose)+','+std::to_string(peek)+','+(trainingSprinting_?"1":"0");
    row+=','+std::to_string(vehicle)+','+std::to_string(seat)+','+(watchRttMs_?n(*watchRttMs_):"null")+','+std::to_string(watchNaks_)+','+std::to_string(phase);
    row+=','+std::to_string((trainingFiring_?1:0)|(trainingReloading_?2:0));
    std::string inventory="[";bool first=true;
    const auto addItem=[&](const std::string& item){if(!first)inventory+=',';first=false;inventory+=item;};
    for(const auto& stack:trainingExtraStacks_)addItem("["+std::to_string(stack.first)+","+std::to_string(stack.second.count)+",0,0]");
    for(const auto& item:trainingUniqueItems_){int slot=0;for(const auto& equipped:trainingEquipmentSlots_)if(equipped.second==item.first)slot=equipped.first;
        const auto durability=trainingEquipmentDurability_.find(item.first);
        addItem("["+std::to_string(item.second)+",1,"+std::to_string(slot)+","+(durability==trainingEquipmentDurability_.end()?"null":n(durability->second))+"]");}
    for(const auto& weapon:trainingWeapons_){addItem("["+std::to_string(weapon.second.itemId)+",1,"+watch::quote(weapon.first)+","+std::to_string(weapon.second.magazine)+"]");
        for(const auto& attachment:weapon.second.attachments)addItem("["+std::to_string(attachment.second.itemId)+",1,"+watch::quote("attachment:"+weapon.first+":"+std::to_string(attachment.first))+",null]");}
    inventory+=']';
    if(inventory!=watchInventory_){watchInventory_=inventory;watch::emit("inventory",watch::Fields().integer("id",id).raw("items",inventory).num("active_reserve",trainingAmmoReserve_));}
    return row+']';
}

std::uint32_t UeNetConnection::impactSourcePawn(unsigned sourceId) const {
    return ffaPawnGuid(sourceId);
}

#include "BulletImpactReplication.inl"

}  // namespace ogbg::net


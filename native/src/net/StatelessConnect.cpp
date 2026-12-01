#include "net/StatelessConnect.h"

#include <bcrypt.h>
#include <ws2tcpip.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/Log.h"
#include "net/UeBitStream.h"

#pragma comment(lib, "bcrypt.lib")

namespace ogbg::net {
namespace {

// stateless_418.cpp: SECRET_UPDATE_TIME / SECRET_UPDATE_TIME_VARIANCE / MAX_COOKIE_LIFETIME
constexpr float kSecretUpdateSeconds = 15.f;
constexpr float kSecretUpdateVariance = 5.f;
constexpr float kMaxCookieLifetime = (kSecretUpdateSeconds + kSecretUpdateVariance) * 2.f;

// The initial connect packet carries Timestamp == 0.f, and the client treats a non-positive
// timestamp as an ack, so the server clock must never hand out 0.
constexpr float kClockBase = 1.f;

bool randomBytes(void* buffer, std::size_t size) {
    return ::BCryptGenRandom(nullptr, static_cast<PUCHAR>(buffer), static_cast<ULONG>(size),
                             BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

// stateless_418.cpp:599-602 reads the two packet sequences straight out of the verified cookie:
// int16* CurSequence = (int16*)Cookie; ServerSequence = CurSequence[0] & (MAX_PACKETID-1),
// ClientSequence = CurSequence[1] & (MAX_PACKETID-1).
// The cookie's first four bytes are the two int16 sequences the engine seeds the connection
// with (stateless_418.cpp:599-602). They are handed out raw: the 14-bit packet ids mask them,
// while the per-datagram connection tag keeps the sign bits.
void sequencesFromCookie(const StatelessConnect::Cookie& cookie, int& serverSequence,
                         int& clientSequence) {
    std::int16_t first = 0;
    std::int16_t second = 0;
    std::memcpy(&first, cookie.data(), sizeof(first));
    std::memcpy(&second, cookie.data() + sizeof(first), sizeof(second));
    serverSequence = first;
    clientSequence = second;
}

std::string hex(const unsigned char* data, std::size_t size) {
    std::string text;
    text.reserve(size * 2);
    for (std::size_t i = 0; i < size; ++i) {
        char byte[4];
        std::snprintf(byte, sizeof(byte), "%02x", data[i]);
        text += byte;
    }
    return text;
}

// FSHA1::HMACBuffer with a 64 byte key - the key is exactly one SHA1 block, so CNG's HMAC
// consumes it without the engine's pad/shorten path.
bool hmacSha1(const unsigned char* key, std::size_t keyLength, const unsigned char* message,
              std::size_t messageLength, unsigned char* output) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = ::BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA1_ALGORITHM, nullptr,
                                            BCRYPT_ALG_HANDLE_HMAC_FLAG) == 0;
    if (ok) {
        ok = ::BCryptCreateHash(algorithm, &hash, nullptr, 0, const_cast<PUCHAR>(key),
                                static_cast<ULONG>(keyLength), 0) == 0;
    }
    if (ok) {
        ok = ::BCryptHashData(hash, const_cast<PUCHAR>(message), static_cast<ULONG>(messageLength),
                              0) == 0;
    }
    if (ok) {
        ok = ::BCryptFinishHash(hash, output,
                                static_cast<ULONG>(StatelessConnect::kCookieBytes), 0) == 0;
    }
    if (hash != nullptr) {
        ::BCryptDestroyHash(hash);
    }
    if (algorithm != nullptr) {
        ::BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    return ok;
}

}  // namespace

StatelessConnect::StatelessConnect(RawSend send)
    : send_(std::move(send)), epoch_(std::chrono::steady_clock::now()),
      random_(std::random_device{}()) {
    secretVariance_ = std::uniform_real_distribution<float>(0.f, kSecretUpdateVariance)(random_);
}

void StatelessConnect::start() {
    epoch_ = std::chrono::steady_clock::now();
    lastSecretUpdate_ = timeNow();
    activeSecret_ = 0;
    secretVariance_ = std::uniform_real_distribution<float>(0.f, kSecretUpdateVariance)(random_);
    established_.clear();
    if (!randomBytes(secret_[0].data(), secret_[0].size()) ||
        !randomBytes(secret_[1].data(), secret_[1].size())) {
        ogbg::log::error("handshake", "BCryptGenRandom failed; handshake secrets are not random");
    }
}

float StatelessConnect::timeNow() const {
    const std::chrono::duration<float> elapsed = std::chrono::steady_clock::now() - epoch_;
    return kClockBase + elapsed.count();
}

void StatelessConnect::rotateSecretIfDue() {
    if ((timeNow() - lastSecretUpdate_) - (kSecretUpdateSeconds + secretVariance_) <= 0.f) {
        return;
    }
    secretVariance_ = std::uniform_real_distribution<float>(0.f, kSecretUpdateVariance)(random_);
    activeSecret_ = activeSecret_ == 0 ? 1u : 0u;
    if (!randomBytes(secret_[activeSecret_].data(), secret_[activeSecret_].size())) {
        ogbg::log::error("handshake", "BCryptGenRandom failed while rotating the handshake secret");
    }
    lastSecretUpdate_ = timeNow();
}

std::string StatelessConnect::addressOf(const sockaddr_in& peer) {
    char ip[INET_ADDRSTRLEN] = {0};
    ::inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip));
    return std::string(ip) + ":" + std::to_string(ntohs(peer.sin_port));
}

void StatelessConnect::generateCookie(const std::string& address, unsigned secretId, float timestamp,
                                     Cookie& output) const {
    // FMemoryWriter stream of `CookieArc << Timestamp; CookieArc << ClientAddress;` - a little
    // endian float, then an FString: int32 character count including the terminator, the ANSI
    // bytes and the terminating zero.
    std::vector<unsigned char> message;
    message.reserve(sizeof(float) + sizeof(int32_t) + address.size() + 1);
    const unsigned char* asBytes = reinterpret_cast<const unsigned char*>(&timestamp);
    message.insert(message.end(), asBytes, asBytes + sizeof(float));

    const int32_t characterCount = static_cast<int32_t>(address.size()) + 1;
    const unsigned char* lengthBytes = reinterpret_cast<const unsigned char*>(&characterCount);
    message.insert(message.end(), lengthBytes, lengthBytes + sizeof(int32_t));

    message.insert(message.end(), address.begin(), address.end());
    message.push_back(0);

    if (!hmacSha1(secret_[secretId == 0 ? 0 : 1].data(), secret_[0].size(), message.data(),
                  message.size(), output.data())) {
        ogbg::log::error("handshake", "HMAC-SHA1 failed while generating a cookie");
        output.fill(0);
    }
}

bool StatelessConnect::sendChallenge(const std::string& address, const sockaddr_in& peer) {
    const float timestamp = timeNow();
    Cookie cookie{};
    generateCookie(address, activeSecret_, timestamp, cookie);

    BitWriter packet(kHandshakePacketBits + 1 /* termination bit */);
    packet.writeBit(1);               // handshake bit
    packet.writeBit(activeSecret_);   // which secret the cookie came from
    packet.writeFloat(timestamp);
    packet.serialize(cookie.data(), cookie.size());
    packet.writeBit(1);               // CapHandshakePacket

    if (packet.isError() || !send_(packet.data(), packet.numBytes(), peer)) {
        ogbg::log::warn("handshake", "could not send the connect challenge to " + address);
        return false;
    }
    ogbg::log::debug("handshake",
                     "challenge -> " + address + " secret=" + std::to_string(activeSecret_) +
                         " time=" + std::to_string(timestamp) +
                         " cookie=" + hex(cookie.data(), cookie.size()));
    return true;
}

bool StatelessConnect::sendAck(const std::string& address, const sockaddr_in& peer,
                               const Cookie& cookie) {
    const float timestamp = -1.f;

    BitWriter packet(kHandshakePacketBits + 1);
    packet.writeBit(1);
    packet.writeBit(1);  // stateless_418.cpp:271 writes the handshake bit into the SecretId slot
    packet.writeFloat(timestamp);
    packet.serialize(cookie.data(), cookie.size());
    packet.writeBit(1);

    if (packet.isError() || !send_(packet.data(), packet.numBytes(), peer)) {
        ogbg::log::warn("handshake", "could not send the challenge ack to " + address);
        return false;
    }
    ogbg::log::debug("handshake", "ack -> " + address);
    return true;
}

StatelessConnect::Result StatelessConnect::incoming(const std::vector<unsigned char>& datagram,
                                                    const sockaddr_in& peer) {
    rotateSecretIfDue();

    Result result;
    result.address = addressOf(peer);
    if (datagram.empty()) {
        return result;
    }

    // PacketHandler::Incoming_Internal (packethandler_418.cpp:327): the last byte must carry the
    // termination bit, and every bit after its highest set bit is alignment padding.
    std::size_t bitCount = datagram.size() * 8;
    unsigned char lastByte = datagram.back();
    if (lastByte == 0) {
        return result;
    }
    --bitCount;
    while ((lastByte & 0x80) == 0) {
        lastByte = static_cast<unsigned char>(lastByte << 1);
        --bitCount;
    }

    BitReader packet(datagram.data(), bitCount);
    if (packet.readBit() == 0) {
        result.kind = Result::Kind::GameTraffic;
        return result;
    }

    // StatelessConnectHandlerComponent::ParseHandshakePacket demands the exact handshake size.
    if (packet.bitsLeft() != kHandshakePacketBits - 1) {
        return result;
    }
    const unsigned secretId = packet.readBit();
    const float timestamp = packet.readFloat();
    Cookie cookie{};
    packet.serialize(cookie.data(), cookie.size());
    if (packet.isError()) {
        return result;
    }

    if (timestamp == 0.f) {
        result.kind =
            sendChallenge(result.address, peer) ? Result::Kind::ChallengeSent : Result::Kind::Dropped;
        return result;
    }

    const float cookieDelta = timeNow() - timestamp;
    const float secretDelta = timestamp - lastSecretUpdate_;
    const bool validLifetime = cookieDelta > 0.f && (kMaxCookieLifetime - cookieDelta) > 0.f;
    const bool validSecretId =
        (secretId == activeSecret_) ? (secretDelta >= 0.f) : (secretDelta <= 0.f);

    if (validLifetime && validSecretId) {
        Cookie expected{};
        generateCookie(result.address, secretId, timestamp, expected);
        if (expected == cookie) {
            // The packet ids of this session's first bunches are already known here, because the
            // engine seeds them from the cookie itself.
            sequencesFromCookie(cookie, result.serverSequence, result.clientSequence);

            established_[result.address] = cookie;
            result.kind =
                sendAck(result.address, peer, cookie) ? Result::Kind::Passed : Result::Kind::Dropped;
            return result;
        }
    }

    // A handshake packet from a peer that is already through is a lost-ack retry; anything else is
    // a stale or forged response and gets dropped like the engine does.
    const auto established = established_.find(result.address);
    if (established != established_.end()) {
        result.kind = sendAck(result.address, peer, established->second) ? Result::Kind::AckResent
                                                                        : Result::Kind::Dropped;
    }
    return result;
}

bool StatelessConnect::sequencesOf(const std::string& address, int& serverSequence,
                                   int& clientSequence) const {
    const auto established = established_.find(address);
    if (established == established_.end()) {
        return false;
    }
    sequencesFromCookie(established->second, serverSequence, clientSequence);
    return true;
}

}  // namespace ogbg::net

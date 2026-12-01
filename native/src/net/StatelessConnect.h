#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>

namespace ogbg::net {

// Server half of the UE 4.18 stateless connect handshake, ported from
// research/stateless_418.cpp + research/packethandler_418.cpp.
//
// The Lite client (Basic.UAENetDriver, packet handlers StatelessConnect + AES) will not send a
// single game packet until this handshake completes, so this is the gate in front of NMT_Hello.
// Cookie = HMAC-SHA1(secret, float Timestamp + FString "ip:port"), which the server can regenerate
// from the peer address alone - no connection state is allocated before the client proves it owns
// the address, which is why the component is called stateless.
class StatelessConnect {
public:
    static constexpr std::size_t kHandshakePacketBits = 194;  // HANDSHAKE_PACKET_SIZE_BITS
    static constexpr std::size_t kCookieBytes = 20;           // COOKIE_BYTE_SIZE
    static constexpr std::size_t kSecretBytes = 64;           // SECRET_BYTE_SIZE (SHA1 block)
    static constexpr int kMaxPacketId = 16384;                // MAX_PACKETID

    using Cookie = std::array<unsigned char, kCookieBytes>;

    // Raw datagram send, i.e. PacketHandler::SetRawSend(true) + LowLevelSend in the engine.
    using RawSend = std::function<bool(const void* data, std::size_t size, const sockaddr_in& peer)>;

    struct Result {
        enum class Kind {
            Dropped,        // malformed, expired, or wrong cookie - engine just ignores these
            GameTraffic,    // handshake bit clear: real packet stream, belongs to the net driver
            ChallengeSent,  // answered an initial connect, waiting for the cookie echo
            Passed,         // cookie verified, ack sent - the peer may now log in
            AckResent,
        };
        Kind kind = Kind::Dropped;
        std::string address;      // "ip:port", exactly the string the cookie is keyed on
        int serverSequence = 0;   // engine LastServerSequence, our outgoing packet id
        int clientSequence = 0;   // engine LastClientSequence, the peer's first packet id
    };

    explicit StatelessConnect(RawSend send);

    // New secrets and a fresh clock; call before the socket starts receiving.
    void start();

    Result incoming(const std::vector<unsigned char>& datagram, const sockaddr_in& peer);

    bool passed(const std::string& address) const { return established_.count(address) != 0; }

    // Both sequences are encoded in the cookie the peer proved, so a connection can be seeded - or
    // re-seeded after the game host rebuilt it - without keeping any extra per-peer state.
    bool sequencesOf(const std::string& address, int& serverSequence, int& clientSequence) const;

    void forget(const std::string& address) { established_.erase(address); }

    std::size_t peerCount() const { return established_.size(); }

private:
    float timeNow() const;
    void updateSecret();
    void rotateSecretIfDue();
    void generateCookie(const std::string& address, unsigned secretId, float timestamp,
                        Cookie& output) const;
    bool sendChallenge(const std::string& address, const sockaddr_in& peer);
    bool sendAck(const std::string& address, const sockaddr_in& peer, const Cookie& cookie);
    static std::string addressOf(const sockaddr_in& peer);

    RawSend send_;
    std::chrono::steady_clock::time_point epoch_;
    std::mt19937 random_;
    std::array<unsigned char, kSecretBytes> secret_[2]{};
    unsigned activeSecret_ = 0;
    float lastSecretUpdate_ = 0.f;
    float secretVariance_ = 0.f;
    std::map<std::string, Cookie> established_;
};

}  // namespace ogbg::net

#pragma once

// Cross-platform seam over the Windows APIs this server grew up on. Everything the rest of
// the tree needs from winsock / bcrypt now flows through boost, so one source builds on
// Windows (MSVC) and POSIX (GCC/Clang on Linux and macOS):
//
//   boost.asio    - UDP socket layer; on Windows it performs WSAStartup itself, and
//                   ip::udp::endpoint converts to and from the raw sockaddr_in the rest of
//                   the tree keeps using, without reordering any byte
//   boost.uuid    - detail::sha1 (the cookie digest) and the platform CSPRNG behind
//                   random_generator (BCryptGenRandom on Windows, getrandom elsewhere)
//   boost.endian  - host <-> network byte order instead of the htons/ntohs macros
//   boost.predef  - platform selection for the few helpers without a boost equivalent
//
// Header-only boost is enough for all of it: asio's synchronous socket calls, uuid's sha1
// and the endian converters need no compiled boost library, only a threading runtime
// (-pthread). SHA-256 for the signed entry tickets is in Digest.h (header-only boost
// carries no SHA-256 before 1.84); the remaining process helpers are in PlatformProcess.h.

#include <cstdio>
#include <cstring>
#include <cstdint>

#include <boost/asio.hpp>
#include <boost/endian/conversion.hpp>
#include <boost/uuid/detail/sha1.hpp>
#include <boost/uuid/random_generator.hpp>
#include <boost/uuid/uuid_generators.hpp>
#include <boost/uuid/uuid.hpp>

#include "net/Digest.h"
#include "net/PlatformProcess.h"

namespace ogbg::net {

// htons/ntohs/htonl/ntohl: the winsock macros become boost.endian conversions. The codebase
// stores IPv4 addresses as host order uint32 and ports in sockaddr_in as network order, so
// the names below spell out each direction once instead of leaving bare macro calls at the
// call sites.
inline std::uint16_t hostToNetwork16(std::uint16_t value) {
    return static_cast<std::uint16_t>(boost::endian::native_to_big(value));
}

inline std::uint16_t networkToHost16(std::uint16_t value) {
    return static_cast<std::uint16_t>(boost::endian::big_to_native(value));
}

inline std::uint32_t hostToNetwork32(std::uint32_t value) {
    return boost::endian::native_to_big(value);
}

inline std::uint32_t networkToHost32(std::uint32_t value) {
    return boost::endian::big_to_native(value);
}

inline sockaddr_in makeAddress(const boost::asio::ip::address_v4& address, std::uint16_t port) {
    sockaddr_in out{};
    out.sin_family = AF_INET;
    out.sin_port = hostToNetwork16(port);
    out.sin_addr.s_addr = hostToNetwork32(address.to_uint());
    return out;
}

inline boost::asio::ip::udp::endpoint toEndpoint(const sockaddr_in& address) {
    return boost::asio::ip::udp::endpoint(
        boost::asio::ip::make_address_v4(networkToHost32(address.sin_addr.s_addr)),
        networkToHost16(address.sin_port));
}

inline sockaddr_in toSockaddr(const boost::asio::ip::udp::endpoint& endpoint) {
    return makeAddress(endpoint.address().to_v4(),
                       static_cast<std::uint16_t>(endpoint.port()));
}

// "ip:port" for logs, cookies and peer maps - replaces inet_ntop + ntohs at every call site.
inline std::string addressOf(const sockaddr_in& peer) {
    char text[64] = {0};
    const std::uint32_t host = networkToHost32(peer.sin_addr.s_addr);
    std::snprintf(text, sizeof(text), "%u.%u.%u.%u:%u", (host >> 24) & 0xffu, (host >> 16) & 0xffu,
                  (host >> 8) & 0xffu, host & 0xffu, networkToHost16(peer.sin_port));
    return text;
}

// inet_pton replacement for the two places that parse a configured bind or target address;
// returns false for anything that is not four plain dotted-quad octets.
inline bool parseAddress(const char* text, sockaddr_in& out) {
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (std::sscanf(text, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) return false;
    if (a > 255 || b > 255 || c > 255 || d > 255) return false;
    out = makeAddress(boost::asio::ip::make_address_v4((a << 24) | (b << 16) | (c << 8) | d), 0);
    return true;
}

}  // namespace ogbg::net

namespace ogbg::crypto {

// SHA-1 digest over boost.uuid's implementation - the same primitive the stateless connect
// cookie has always used, reached through the shared HMAC template in Digest.h.
class Sha1 {
public:
    static constexpr std::size_t kDigestBytes = 20;
    static constexpr std::size_t kBlockBytes = 64;

    void process(const void* data, std::size_t length) { hash_.process_bytes(data, length); }

    void finish(unsigned char output[kDigestBytes]) {
        boost::uuids::detail::sha1::digest_type digest;
        hash_.get_digest(digest);
        store(digest, output);
    }

private:
    // Boost 1.86 changed digest_type from five host-order words to twenty big-endian bytes.
    static void store(const unsigned int (&digest)[5], unsigned char* output) {
        for (unsigned i = 0; i < kDigestBytes; ++i)
            output[i] = static_cast<unsigned char>(digest[i / 4] >> (24 - 8 * (i % 4)));
    }
    static void store(const unsigned char (&digest)[kDigestBytes], unsigned char* output) {
        std::memcpy(output, digest, kDigestBytes);
    }

    boost::uuids::detail::sha1 hash_;
};

using HmacSha1 = Hmac<Sha1>;
using HmacSha256 = Hmac<Sha256>;

// FSHA1::HMACBuffer over a 64 byte key: exactly the CNG call chain StatelessConnect used
// (BCryptOpenAlgorithmProvider/BCryptCreateHash/BCryptHashData/BCryptFinishHash).
inline bool hmacSha1(const unsigned char* key, std::size_t keyLength, const unsigned char* message,
                    std::size_t messageLength, unsigned char* output) {
    HmacSha1 mac(key, keyLength);
    mac.message(message, messageLength);
    mac.finish(output);
    return true;
}

// CSPRNG for handshake secrets and match ids: boost.uuid's random_generator reaches the
// platform provider (BCryptGenRandom on Windows, getrandom(2)/arc4random elsewhere), which
// is the drop-in for the BCryptGenRandom call in StatelessConnect::start().
inline bool randomBytes(void* buffer, std::size_t size) {
    if (!size) return true;
    try {
        boost::uuids::random_generator generator;
        auto* out = static_cast<unsigned char*>(buffer);
        while (size >= 16) {
            const boost::uuids::uuid id = generator();
            std::memcpy(out, id.data, 16);
            out += 16;
            size -= 16;
        }
        if (size) {
            const boost::uuids::uuid id = generator();
            std::memcpy(out, id.data, size);
        }
        return true;
    } catch (...) {
        return false;
    }
}

}  // namespace ogbg::crypto

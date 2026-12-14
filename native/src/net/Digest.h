#pragma once

// Portable SHA-256 + HMAC-SHA256. The Windows build computed these through CNG
// (bcrypt.h: BCryptCreateHash with BCRYPT_ALG_HANDLE_HMAC_FLAG); header-only boost
// up to and including 1.83 carries only SHA-1 (boost/uuid/detail/sha1.hpp) and MD5,
// so the ticket path gets this self-contained FIPS 180-4 implementation instead.
// It compiles identically on MSVC, GCC and Clang and has no platform dependency;
// boost.uuid's sha1 stays the cookie path, which keeps the diff to bcrypt minimal.
//
// Verified against the FIPS 180-4 test vectors and the RFC 4231 HMAC test vectors.

#include <array>
#include <cstring>
#include <cstdint>

namespace ogbg::crypto {

class Sha256 {
public:
    static constexpr std::size_t kDigestBytes = 32;
    static constexpr std::size_t kBlockBytes = 64;

    Sha256() { reset(); }

    void reset() {
        state_[0] = 0x6a09e667u; state_[1] = 0xbb67ae85u; state_[2] = 0x3c6ef372u; state_[3] = 0xa54ff53au;
        state_[4] = 0x510e527fu; state_[5] = 0x9b05688cu; state_[6] = 0x1f83d9abu; state_[7] = 0x5be0cd19u;
        bufferBytes_ = 0;
        totalBytes_ = 0;
    }

    void process(const void* data, std::size_t length) {
        const unsigned char* bytes = static_cast<const unsigned char*>(data);
        totalBytes_ += length;
        while (length) {
            buffer_[bufferBytes_++] = *bytes++;
            --length;
            if (bufferBytes_ == kBlockBytes) {
                absorb(buffer_.data());
                bufferBytes_ = 0;
            }
        }
    }

    void finish(unsigned char output[kDigestBytes]) {
        const std::uint64_t bits = totalBytes_ * 8;
        unsigned char padding = 0x80;
        process(&padding, 1);
        padding = 0;
        while (bufferBytes_ != 56) process(&padding, 1);
        unsigned char size[8];
        for (unsigned i = 0; i < 8; ++i) size[i] = static_cast<unsigned char>(bits >> (8 * (7 - i)));
        process(size, 8);
        for (unsigned i = 0; i < 8; ++i) {
            output[4 * i] = static_cast<unsigned char>(state_[i] >> 24);
            output[4 * i + 1] = static_cast<unsigned char>(state_[i] >> 16);
            output[4 * i + 2] = static_cast<unsigned char>(state_[i] >> 8);
            output[4 * i + 3] = static_cast<unsigned char>(state_[i]);
        }
        reset();
    }

private:
    static std::uint32_t rotateRight(std::uint32_t value, unsigned count) {
        return (value >> count) | (value << (32 - count));
    }

    void absorb(const unsigned char* block) {
        static constexpr std::uint32_t k[64] = {
            0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
            0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
            0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
            0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
            0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
        std::uint32_t w[64];
        for (unsigned i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(block[4 * i]) << 24) |
                   (static_cast<std::uint32_t>(block[4 * i + 1]) << 16) |
                   (static_cast<std::uint32_t>(block[4 * i + 2]) << 8) |
                   static_cast<std::uint32_t>(block[4 * i + 3]);
        }
        for (unsigned i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotateRight(w[i - 15], 7) ^ rotateRight(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotateRight(w[i - 2], 17) ^ rotateRight(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
        std::uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
        for (unsigned i = 0; i < 64; ++i) {
            const std::uint32_t s1 = rotateRight(e, 6) ^ rotateRight(e, 11) ^ rotateRight(e, 25);
            const std::uint32_t ch = (e & f) ^ (~e & g);
            const std::uint32_t t1 = h + s1 + ch + k[i] + w[i];
            const std::uint32_t s0 = rotateRight(a, 2) ^ rotateRight(a, 13) ^ rotateRight(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = s0 + maj;
            h = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d;
        state_[4] += e; state_[5] += f; state_[6] += g; state_[7] += h;
    }

    std::array<std::uint32_t, 8> state_{};
    std::array<unsigned char, kBlockBytes> buffer_{};
    std::size_t bufferBytes_ = 0;
    std::uint64_t totalBytes_ = 0;
};

// Generic HMAC over any 64-byte-block digest. Both ticket keys and cookie secrets are
// exactly one block, but the >block and <block paths are kept for correctness.
template <typename Hash>
class Hmac {
public:
    static constexpr std::size_t kDigestBytes = Hash::kDigestBytes;
    static constexpr std::size_t kBlockBytes = Hash::kBlockBytes;

    Hmac(const unsigned char* key, std::size_t keyLength) {
        unsigned char normalized[kBlockBytes] = {0};
        if (keyLength > kBlockBytes) {
            Hash hash;
            hash.process(key, keyLength);
            hash.finish(normalized);
        } else if (keyLength) {
            std::memcpy(normalized, key, keyLength);
        }
        unsigned char pad[kBlockBytes];
        for (std::size_t i = 0; i < kBlockBytes; ++i) pad[i] = static_cast<unsigned char>(normalized[i] ^ 0x36u);
        inner_.process(pad, kBlockBytes);
        for (std::size_t i = 0; i < kBlockBytes; ++i) pad[i] = static_cast<unsigned char>(normalized[i] ^ 0x5cu);
        outer_.process(pad, kBlockBytes);
    }

    void message(const void* data, std::size_t length) { inner_.process(data, length); }

    void finish(unsigned char output[kDigestBytes]) {
        unsigned char inner[kDigestBytes];
        inner_.finish(inner);
        outer_.process(inner, kDigestBytes);
        outer_.finish(output);
    }

private:
    Hash inner_, outer_;
};

using HmacSha256 = Hmac<Sha256>;

// HMAC-SHA256 as a single call: the drop-in for the CNG BCrypt chain ErangelEntryTicket.h
// used on Windows. Returns false only on a null key, mirroring the old failure mode.
inline bool hmacSha256(const unsigned char* key, std::size_t keyLength, const unsigned char* message,
                       std::size_t messageLength, unsigned char* output) {
    if (!key) return false;
    HmacSha256 mac(key, keyLength);
    mac.message(message, messageLength);
    mac.finish(output);
    return true;
}

}  // namespace ogbg::crypto

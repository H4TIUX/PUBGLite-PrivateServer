#pragma once

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace ogbg::game::erangel {

namespace detail {
inline std::optional<std::string> signedEntryAccount(std::string_view ticket, std::string_view key,
                                                     const std::string& domain, std::int64_t now) {
    if (key.size()<32 || ticket.size()>170) return {};
    const auto first = ticket.find('.');
    const auto second = first == ticket.npos ? ticket.npos : ticket.find('.',first+1);
    if (first == ticket.npos || second == ticket.npos || ticket.size()-second != 65) return {};
    const auto account = ticket.substr(0,first);
    if (account.empty() || account.size()>64 || !std::all_of(account.begin(),account.end(),[](char c) {
        return (c>='a' && c<='z') || (c>='0' && c<='9') || c=='-' || c=='_';
    })) return {};
    std::int64_t expiry = 0;
    const auto parsed = std::from_chars(ticket.data()+first+1,ticket.data()+second,expiry);
    if (parsed.ec != std::errc{} || parsed.ptr != ticket.data()+second || expiry<now || expiry-now>120) return {};

    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    const auto payload = domain + ":" + std::string(ticket.substr(0,second));
    std::array<unsigned char,32> digest{};
    const auto bytes = [](std::string_view text){ return reinterpret_cast<PUCHAR>(const_cast<char*>(text.data())); };
    const bool valid = BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,BCRYPT_ALG_HANDLE_HMAC_FLAG)==0 &&
        BCryptCreateHash(algorithm,&hash,nullptr,0,bytes(key),static_cast<ULONG>(key.size()),0)==0 &&
        BCryptHashData(hash,bytes(payload),static_cast<ULONG>(payload.size()),0)==0 &&
        BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)==0;
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm,0);
    if (!valid) return {};

    constexpr char hex[] = "0123456789abcdef";
    const auto signature = ticket.substr(second+1);
    unsigned mismatch = 0;
    for (std::size_t i=0; i<digest.size(); ++i) {
        mismatch |= static_cast<unsigned char>(signature[2*i] ^ hex[digest[i]>>4]);
        mismatch |= static_cast<unsigned char>(signature[2*i+1] ^ hex[digest[i]&15u]);
    }
    if (mismatch) return {};
    return std::string(account);
}
} // namespace detail

inline std::optional<std::string> entryAccount(std::string_view ticket, std::string_view key,
                                               unsigned port, std::int64_t now) {
    return detail::signedEntryAccount(ticket, key, "erangel:" + std::to_string(port), now);
}

inline std::optional<std::string> observerAccount(std::string_view ticket, std::string_view key,
                                                  unsigned port, std::string_view matchId, std::int64_t now) {
    if (port == 0 || port > 65535 || matchId.size() != 23 || matchId.substr(0,7) != "Battle-" ||
        !std::all_of(matchId.begin()+7, matchId.end(), [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F');
        })) return {};
    const auto domain = "erangel-observer:" + std::to_string(port) + ":" + std::string(matchId);
    auto account = detail::signedEntryAccount(ticket, key, domain, now);
    if (!account || account->size() != 36) return {};
    for (std::size_t i = 0; i < account->size(); ++i) {
        const char c = (*account)[i];
        const bool separator = i == 8 || i == 13 || i == 18 || i == 23;
        if (separator ? c != '-' : !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return {};
    }
    return account;
}

}

#pragma once

#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ogbg::udp {

// LAN-only build by default: private IPv4 addresses on an explicitly
// configured local subnet, plus loopback. Public, multicast, unspecified and
// VPN CGNAT space cannot be enabled through ordinary configuration. The single
// opt-out is the "0.0.0.0/0" sentinel subnet, which switches the policy to
// public mode (any IPv4 peer) for hosts deliberately run on the open internet,
// where match entry stays gated by the signed entry tickets. Values use host
// byte order.
class LanNetworkPolicy {
    struct Subnet { std::uint32_t network, mask; };
    std::vector<Subnet> subnets_;
    bool public_ = false;
public:
    static bool privateAddress(std::uint32_t ip) {
        return (ip >> 24) == 10 || (ip >> 20) == 0xAC1 ||
               (ip >> 16) == 0xC0A8 || (ip >> 16) == 0xA9FE;
    }
    static bool parseAddress(std::string_view text, std::uint32_t& result) {
        result = 0;
        for (int i = 0; i < 4; ++i) {
            const auto dot = text.find('.');
            if ((i < 3) != (dot != text.npos)) return false;
            const auto part = text.substr(0, dot);
            unsigned n = 0;
            const auto p = std::from_chars(part.data(), part.data() + part.size(), n);
            if (part.empty() || (part.size() > 1 && part.front() == '0') ||
                p.ec != std::errc{} || p.ptr != part.data() + part.size() || n > 255) return false;
            result = (result << 8) | n;
            if (dot != text.npos) text.remove_prefix(dot + 1);
        }
        return true;
    }
    bool configure(std::string_view text) {
        subnets_.clear();
        public_ = false;
        subnets_.push_back({0x7F000001u, 0xFFFFFFFFu});
        if (text.empty()) return true; // Standalone default is this computer only.
        while (!text.empty()) {
            const auto separator = text.find(';');
            const auto item = text.substr(0, separator);
            const auto slash = item.find('/');
            if (slash == item.npos) return false;
            if (item == "0.0.0.0/0") {
                // Public-server opt-in: accept peers from any IPv4 address.
                // Match entry is still gated by the signed entry tickets.
                public_ = true;
            } else {
                std::uint32_t ip = 0;
                unsigned prefix = 0;
                const auto digits = item.substr(slash + 1);
                const auto p = std::from_chars(digits.data(), digits.data() + digits.size(), prefix);
                if (!parseAddress(item.substr(0, slash), ip) || digits.empty() || p.ec != std::errc{} ||
                    p.ptr != digits.data() + digits.size() || prefix == 0 || prefix > 32) return false;
                const std::uint32_t mask = 0xFFFFFFFFu << (32 - prefix), network = ip & mask;
                if (network != ip) return false;
                const auto last = network | ~mask;
                if (ip == 0x7F000001u && prefix == 32) { /* default loopback already present */ }
                else if (privateAddress(network) && privateAddress(last) &&
                         ((network >> 24) == 10 ? (last >> 24) == 10 :
                          (network >> 20) == 0xAC1 ? (last >> 20) == 0xAC1 :
                          (network >> 16) == (last >> 16))) subnets_.push_back({network, mask});
                else return false;
            }
            if (separator == text.npos) break;
            text.remove_prefix(separator + 1);
            if (text.empty()) return false;
        }
        return true;
    }
    bool allows(std::uint32_t ip) const {
        if (ip == 0x7F000001u) return true;
        if (public_) return ip != 0; // Public mode: any real IPv4 peer.
        if (!privateAddress(ip)) return false;
        for (const auto& subnet : subnets_) {
            if ((ip & subnet.mask) != subnet.network) continue;
            // A network/broadcast address is not a usable peer on ordinary LANs.
            const auto host = ip & ~subnet.mask;
            if (subnet.mask != 0xFFFFFFFFu && (host == 0 || host == ~subnet.mask)) continue;
            return true;
        }
        return false;
    }
};

} // namespace ogbg::udp

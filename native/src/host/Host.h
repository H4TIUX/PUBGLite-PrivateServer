#pragma once
// Cross-platform replacement for Host-Erangel.ps1, LanTickets.cs and the gameplay .cmd files.
#include "net/BoostPlatform.h"
#include "net/LanNetworkPolicy.h"
#include <boost/asio.hpp>
#include <boost/predef/os.h>
#include <csignal>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <regex>
#include <stdexcept>
#include <string>
#if BOOST_OS_WINDOWS
#include <iphlpapi.h>
#pragma comment(lib, "iphlpapi.lib")
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#endif

namespace ogbg::host {

struct Settings {
    std::string bind = "0.0.0.0";
    unsigned short port = 9001;
};

inline std::string trim(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string{} : s.substr(a, b - a + 1);
}

// Private IPv4 subnets of the interfaces that are up, in LanNetworkPolicy syntax.
inline std::string localSubnets() {
    std::string result = "127.0.0.1/32";
    const auto add = [&](std::uint32_t ip, unsigned prefix) {
        if (prefix < 1 || prefix > 32 || !udp::LanNetworkPolicy::privateAddress(ip)) return;
        const std::uint32_t network = ip & (0xFFFFFFFFu << (32 - prefix));
        const auto item = boost::asio::ip::make_address_v4(network).to_string() + "/" + std::to_string(prefix);
        if (udp::LanNetworkPolicy{}.configure(item)) result += ";" + item;
    };
#if BOOST_OS_WINDOWS
    ULONG size = 1 << 15;
    std::vector<unsigned char> buffer(size);
    auto* list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
    if (GetAdaptersAddresses(AF_INET, 0, nullptr, list, &size) != NO_ERROR) return result;
    for (auto* a = list; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next)
            add(ntohl(reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr.s_addr), u->OnLinkPrefixLength);
    }
#else
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return result;
    for (auto* a = list; a; a = a->ifa_next) {
        if (!(a->ifa_flags & IFF_UP) || !a->ifa_addr || !a->ifa_netmask || a->ifa_addr->sa_family != AF_INET) continue;
        std::uint32_t mask = ntohl(reinterpret_cast<sockaddr_in*>(a->ifa_netmask)->sin_addr.s_addr);
        unsigned prefix = 0;
        for (; mask; mask <<= 1) ++prefix;
        add(ntohl(reinterpret_cast<sockaddr_in*>(a->ifa_addr)->sin_addr.s_addr), prefix);
    }
    freeifaddrs(list);
#endif
    return result;
}

// Reads key=value lines, exports the worker environment and makes the file's directory current.
template <class SetEnv>
Settings load(const std::string& path, SetEnv setEnv) {
    std::ifstream file(path);
    if (!file) throw std::runtime_error("cannot open " + path);
    Settings settings;
    std::string line, allow = "lan", minHumans = "1", bots = "98", lateJoin = "ErangelLateJoin.ini";
    while (std::getline(file, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        const auto equals = line.find('=');
        if (equals == std::string::npos) throw std::runtime_error("expected key=value: " + line);
        const auto key = trim(line.substr(0, equals)), value = trim(line.substr(equals + 1));
        if (key == "bind") settings.bind = value;
        else if (key == "port") {
            if (!std::regex_match(value, std::regex("[0-9]{1,5}")) || std::stoi(value) < 1 || std::stoi(value) > 65535)
                throw std::runtime_error("bad port: " + value);
            settings.port = static_cast<unsigned short>(std::stoi(value));
        }
        else if (key == "allow") allow = value;
        else if (key == "min_humans") minHumans = value;
        else if (key == "bots") bots = value;
        else if (key == "late_join_file") lateJoin = value;
        else if (key.rfind("LITE_CPP_", 0) == 0) setEnv(key.c_str(), value.c_str());
        else throw std::runtime_error("unknown key: " + key);
    }
    std::filesystem::current_path(std::filesystem::absolute(path).parent_path());

    const std::string subnets = allow == "lan" ? localSubnets() : allow == "any" ? "0.0.0.0/0" : allow;
    if (!udp::LanNetworkPolicy{}.configure(subnets)) throw std::runtime_error("bad allow: " + allow);

    unsigned char random[32];
    if (!crypto::randomBytes(random, sizeof random)) throw std::runtime_error("no random source");
    std::string key;
    for (auto c : random) { key += "0123456789abcdef"[c >> 4]; key += "0123456789abcdef"[c & 15]; }

    setEnv("LITE_CPP_LAN_SUBNETS", subnets.c_str());
    setEnv("LITE_CPP_ERANGEL_ENTRY_KEY", key.c_str());
    setEnv("LITE_CPP_ERANGEL_MIN_HUMANS", minHumans.c_str());
    setEnv("LITE_CPP_ERANGEL_TEST_BOTS", bots.c_str());
    setEnv("LITE_CPP_ERANGEL_LATE_JOIN_CONFIG", lateJoin.c_str());
    std::printf("Allowed subnets: %s\n", subnets.c_str());
    return settings;
}

// TCP "POST /entry/<account>" -> signed 90 second entry ticket, on the same port number as the game.
class Tickets {
    using tcp = boost::asio::ip::tcp;
    struct Session {
        explicit Session(tcp::socket s) : socket(std::move(s)), timer(socket.get_executor()) {}
        tcp::socket socket;
        boost::asio::steady_timer timer;
        boost::asio::streambuf input{4096};
        std::string output;
    };
    tcp::acceptor acceptor_;
    udp::LanNetworkPolicy policy_;
    std::string key_, port_;

    std::string respond(const std::string& request) const {
        static const std::regex entry("POST /entry/(dmr-[a-f0-9]{32}) HTTP/1\\.[01]");
        std::smatch match;
        std::string status = "400 Bad Request", body;
        if (std::regex_match(request, match, entry)) {
            body = match[1].str() + "." + std::to_string(static_cast<long long>(std::time(nullptr)) + 90);
            const std::string signedText = "erangel:" + port_ + ":" + body;
            unsigned char digest[32];
            crypto::HmacSha256 mac(reinterpret_cast<const unsigned char*>(key_.data()), key_.size());
            mac.message(reinterpret_cast<const unsigned char*>(signedText.data()), signedText.size());
            mac.finish(digest);
            body += ".";
            for (auto c : digest) { body += "0123456789abcdef"[c >> 4]; body += "0123456789abcdef"[c & 15]; }
            status = "200 OK";
        }
        return "HTTP/1.1 " + status + "\r\nContent-Type: text/plain\r\nContent-Length: " + std::to_string(body.size()) +
               "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" + body;
    }
    void serve(std::shared_ptr<Session> s) {
        s->timer.expires_after(std::chrono::milliseconds(1500));
        s->timer.async_wait([s](const boost::system::error_code& error) {
            if (!error) { boost::system::error_code ignored; s->socket.close(ignored); }
        });
        boost::asio::async_read_until(s->socket, s->input, "\r\n\r\n",
            [this, s](const boost::system::error_code& error, std::size_t) {
                if (error) { s->timer.cancel(); return; }
                std::istream in(&s->input);
                std::string request;
                std::getline(in, request);
                if (!request.empty() && request.back() == '\r') request.pop_back();
                s->output = respond(request);
                boost::asio::async_write(s->socket, boost::asio::buffer(s->output),
                    [s](const boost::system::error_code&, std::size_t) { s->timer.cancel(); });
            });
    }
    void accept() {
        acceptor_.async_accept([this](const boost::system::error_code& error, tcp::socket socket) {
            if (error == boost::asio::error::operation_aborted) return;
            if (!error) {
                boost::system::error_code failed;
                const auto peer = socket.remote_endpoint(failed);
                if (!failed && policy_.allows(peer.address().to_v4().to_uint()))
                    serve(std::make_shared<Session>(std::move(socket)));
            }
            accept();
        });
    }
public:
    Tickets(boost::asio::io_context& io, const Settings& settings)
        : acceptor_(io, tcp::endpoint(boost::asio::ip::make_address_v4(settings.bind), settings.port)),
          port_(std::to_string(settings.port)) {
        const char* subnets = std::getenv("LITE_CPP_LAN_SUBNETS");
        const char* key = std::getenv("LITE_CPP_ERANGEL_ENTRY_KEY");
        if (!key || !policy_.configure(subnets ? subnets : "")) throw std::runtime_error("host settings missing");
        key_ = key;
        accept();
    }
};

// Serves tickets until Ctrl+C or SIGTERM. The match itself runs on MatchHost's threads.
inline void run(const Settings& settings) {
    boost::asio::io_context io;
    boost::asio::signal_set signals(io, SIGINT, SIGTERM);
    signals.async_wait([&](const boost::system::error_code&, int) { io.stop(); });
    Tickets tickets(io, settings);
    std::printf("Listening on %s:%u (UDP game, TCP entry)\n", settings.bind.c_str(), settings.port);
    std::fflush(stdout);
    io.run();
}

}  // namespace ogbg::host

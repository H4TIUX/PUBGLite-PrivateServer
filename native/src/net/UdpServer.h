#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "net/BoostPlatform.h"
#include "net/LanNetworkPolicy.h"

namespace ogbg::udp {

using PacketHandler =
    std::function<void(const std::vector<unsigned char>& payload, const sockaddr_in& peer)>;

enum class DatagramResult { Sent, PacketLost, Failed };

// Single datagram socket for the game port. The match host owns one of these; every inbound
// datagram is handed to the handler on the receive thread. boost.asio provides the socket
// layer (and performs WSAStartup itself on Windows), while the peer addressing keeps the raw
// sockaddr_in the rest of the net code passes around.
class UdpServer {
public:
    UdpServer() = default;
    ~UdpServer();

    UdpServer(const UdpServer&) = delete;
    UdpServer& operator=(const UdpServer&) = delete;

    bool start(const std::string& bindAddress, unsigned short port, PacketHandler handler);
    void stop();

    bool sendTo(const void* data, std::size_t size, const sockaddr_in& peer);
    DatagramResult sendDatagram(const void* data, std::size_t size, const sockaddr_in& peer);

    unsigned short port() const { return port_; }

private:
    void receiveLoop();

    // The io_context outlives the socket because the receive thread still holds it while
    // stop() joins; both are reset together after the join.
    std::unique_ptr<boost::asio::io_context> io_;
    std::unique_ptr<boost::asio::ip::udp::socket> socket_;
    unsigned short port_ = 0;
    std::atomic<bool> running_{false};
    std::thread receiveThread_;
    PacketHandler handler_;
    LanNetworkPolicy lanPolicy_;
};

}  // namespace ogbg::udp

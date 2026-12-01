#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include "net/LanNetworkPolicy.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

namespace ogbg::udp {

using PacketHandler =
    std::function<void(const std::vector<unsigned char>& payload, const sockaddr_in& peer)>;

enum class DatagramResult { Sent, PacketLost, Failed };

// Single datagram socket for the game port. The match host owns one of these; every inbound
// datagram is handed to the handler on the receive thread.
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

    SOCKET socket_ = INVALID_SOCKET;
    unsigned short port_ = 0;
    std::atomic<bool> running_{false};
    std::thread receiveThread_;
    PacketHandler handler_;
    LanNetworkPolicy lanPolicy_;
};

}  // namespace ogbg::udp

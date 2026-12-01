#include "net/UdpServer.h"

#include <cstring>
#include <cstdlib>

#include "core/Log.h"

namespace ogbg::udp {
namespace {
constexpr int kReceiveTimeoutMs = 200;
constexpr std::size_t kMaxDatagram = 2048;
}  // namespace

UdpServer::~UdpServer() {
    stop();
}

bool UdpServer::start(const std::string& bindAddress, unsigned short port, PacketHandler handler) {
    if (running_.load()) {
        return true;
    }
    const char* configured = std::getenv("LITE_CPP_LAN_SUBNETS");
    if (!lanPolicy_.configure(configured ? configured : "")) {
        ogbg::log::error("udp", "Invalid LAN-only subnet configuration; refusing to listen.");
        return false;
    }
    std::uint32_t localAddress = 0;
    if (!LanNetworkPolicy::parseAddress(bindAddress, localAddress) ||
        (localAddress != 0 && !lanPolicy_.allows(localAddress))) {
        ogbg::log::error("udp", "This build only accepts a local IPv4 bind address.");
        return false;
    }
    handler_ = std::move(handler);

    socket_ = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_ == INVALID_SOCKET) {
        ogbg::log::error("udp", "socket() failed: " + std::to_string(WSAGetLastError()));
        return false;
    }

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    if (::inet_pton(AF_INET, bindAddress.c_str(), &address.sin_addr) != 1) {
        address.sin_addr.s_addr = INADDR_ANY;
    }
    if (::bind(socket_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR) {
        ogbg::log::error("udp", "bind() failed on " + bindAddress + ":" + std::to_string(port) +
                                    " (WSAEADDRINUSE means another server owns the game port): " +
                                    std::to_string(WSAGetLastError()));
        ::closesocket(socket_);
        socket_ = INVALID_SOCKET;
        return false;
    }

    DWORD timeout = kReceiveTimeoutMs;
    ::setsockopt(socket_, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout),
                 sizeof(timeout));

    sockaddr_in bound{};
    int boundSize = sizeof(bound);
    if (::getsockname(socket_, reinterpret_cast<sockaddr*>(&bound), &boundSize) == 0) {
        port_ = ntohs(bound.sin_port);
    } else {
        port_ = port;
    }

    running_.store(true);
    receiveThread_ = std::thread(&UdpServer::receiveLoop, this);
    return true;
}

void UdpServer::stop() {
    if (!running_.exchange(false)) {
        if (socket_ != INVALID_SOCKET) {
            ::closesocket(socket_);
            socket_ = INVALID_SOCKET;
        }
        return;
    }
    if (receiveThread_.joinable()) {
        receiveThread_.join();
    }
    if (socket_ != INVALID_SOCKET) {
        ::closesocket(socket_);
        socket_ = INVALID_SOCKET;
    }
}

bool UdpServer::sendTo(const void* data, std::size_t size, const sockaddr_in& peer) {
    return sendDatagram(data, size, peer) == DatagramResult::Sent;
}

DatagramResult UdpServer::sendDatagram(const void* data, std::size_t size, const sockaddr_in& peer) {
    if (peer.sin_family != AF_INET || !lanPolicy_.allows(ntohl(peer.sin_addr.s_addr)))
        return DatagramResult::Failed;
    if (!running_.load() || socket_ == INVALID_SOCKET) {
        return DatagramResult::Failed;
    }
    const int sent = ::sendto(socket_, static_cast<const char*>(data), static_cast<int>(size), 0,
                              reinterpret_cast<const sockaddr*>(&peer), sizeof(peer));
    if (sent == static_cast<int>(size)) {
        return DatagramResult::Sent;
    }
    if (sent != SOCKET_ERROR) {
        return DatagramResult::Failed;
    }
    switch (WSAGetLastError()) {
        case WSAEWOULDBLOCK:
        case WSAENOBUFS:
        case WSAENETDOWN:
        case WSAENETUNREACH:
        case WSAEHOSTUNREACH:
        case WSAETIMEDOUT:
            return DatagramResult::PacketLost;
        default:
            return DatagramResult::Failed;
    }
}

void UdpServer::receiveLoop() {
    std::vector<unsigned char> buffer(kMaxDatagram);
    while (running_.load()) {
        sockaddr_in peer{};
        int peerSize = sizeof(peer);
        const int received = ::recvfrom(socket_, reinterpret_cast<char*>(buffer.data()),
                                        static_cast<int>(buffer.size()), 0,
                                        reinterpret_cast<sockaddr*>(&peer), &peerSize);
        if (received > 0 && peer.sin_family == AF_INET && lanPolicy_.allows(ntohl(peer.sin_addr.s_addr))) {
            handler_(std::vector<unsigned char>(buffer.begin(), buffer.begin() + received), peer);
        }
    }
}

}  // namespace ogbg::udp

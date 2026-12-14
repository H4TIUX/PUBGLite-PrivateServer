#include "net/UdpServer.h"

#include <cerrno>
#include <cstdlib>
#include <system_error>

#include <boost/asio.hpp>
#include <boost/predef/os.h>
#if !BOOST_OS_WINDOWS
#include <poll.h>
#endif

#include "core/Log.h"

namespace ogbg::udp {
namespace {
constexpr int kReceiveTimeoutMs = 200;
constexpr std::size_t kMaxDatagram = 2048;

// SO_RCVTIMEO as a boost.asio socket option. asio has no public name for it (its timers are
// asynchronous), but the option just has to hold the platform's representation: timeval on
// POSIX, a DWORD in milliseconds on Windows. The loop polls with a timeout so stop() joins
// quickly, exactly like the winsock version did.
template <int Level, int Name>
class receive_timeout {
public:
    explicit receive_timeout(int milliseconds)
#if BOOST_OS_WINDOWS
        : value_(static_cast<DWORD>(milliseconds))
#else
        : value_{seconds_(milliseconds), microseconds_(milliseconds)}
#endif
    {
    }

    template <typename Protocol>
    int level(const Protocol&) const { return Level; }
    template <typename Protocol>
    int name(const Protocol&) const { return Name; }
    template <typename Protocol>
    const void* data(const Protocol&) const { return &value_; }
    template <typename Protocol>
    std::size_t size(const Protocol&) const { return sizeof(value_); }

private:
#if BOOST_OS_WINDOWS
    DWORD value_;
#else
    // Both members divide the milliseconds; one keeps the whole seconds.
    static constexpr long seconds_(int ms) { return static_cast<long>(ms / 1000); }
    static constexpr long microseconds_(int ms) { return static_cast<long>(ms % 1000) * 1000; }
    timeval value_;
#endif
};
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

    // asio opens the socket itself and runs WSAStartup on Windows, so the failures the old
    // code reported through WSAGetLastError() surface as system_error exceptions here.
    boost::asio::ip::udp::endpoint endpoint;
    std::uint32_t parsedAddress = 0;
    if (LanNetworkPolicy::parseAddress(bindAddress, parsedAddress) && parsedAddress != 0) {
        endpoint = boost::asio::ip::udp::endpoint(
            boost::asio::ip::make_address_v4(parsedAddress), port);
    } else {
        endpoint = boost::asio::ip::udp::endpoint(boost::asio::ip::udp::v4(), port);
    }
    try {
        io_ = std::make_unique<boost::asio::io_context>();
        socket_ = std::make_unique<boost::asio::ip::udp::socket>(*io_);
        socket_->open(boost::asio::ip::udp::v4());
        socket_->bind(endpoint);
        boost::system::error_code optionError;
        socket_->set_option(receive_timeout<SOL_SOCKET, SO_RCVTIMEO>(kReceiveTimeoutMs), optionError);
        // A receive timeout that fails to install only means stop() has to close the socket
        // to wake the loop; that path exists.
        port_ = static_cast<unsigned short>(socket_->local_endpoint().port());
    } catch (const boost::system::system_error& error) {
        socket_.reset();
        io_.reset();
        ogbg::log::error("udp", std::string("could not bind ") + bindAddress + ":" +
                                    std::to_string(port) + ": " + error.code().message() +
                                    " (the game port may already be owned by another server)");
        return false;
    }

    running_.store(true);
    receiveThread_ = std::thread(&UdpServer::receiveLoop, this);
    return true;
}

void UdpServer::stop() {
    if (!running_.exchange(false)) {
        socket_.reset();
        io_.reset();
        return;
    }
    // The receive loop wakes on its own timeout and sees running_ == false. Closing the
    // socket here would race with that thread and does not wake a blocked call on Linux.
    if (receiveThread_.joinable()) {
        receiveThread_.join();
    }
    socket_.reset();
    io_.reset();
}

bool UdpServer::sendTo(const void* data, std::size_t size, const sockaddr_in& peer) {
    return sendDatagram(data, size, peer) == DatagramResult::Sent;
}

DatagramResult UdpServer::sendDatagram(const void* data, std::size_t size, const sockaddr_in& peer) {
    if (peer.sin_family != AF_INET ||
        !lanPolicy_.allows(net::networkToHost32(peer.sin_addr.s_addr)))
        return DatagramResult::Failed;
    if (!running_.load() || !socket_) {
        return DatagramResult::Failed;
    }
    boost::system::error_code error;
    const std::size_t sent = socket_->send_to(
        boost::asio::const_buffer(data, size), net::toEndpoint(peer), 0, error);
    if (!error && sent == size) {
        return DatagramResult::Sent;
    }
    // The winsock version classified transient conditions as PacketLost so the caller can
    // retransmit; asio exposes the same OS error codes through system_error.
    const int code = error.value();
    if (code == EAGAIN || code == EWOULDBLOCK || code == ENOBUFS || code == ENETDOWN ||
        code == ENETUNREACH || code == EHOSTUNREACH) {
        return DatagramResult::PacketLost;
    }
#if BOOST_OS_WINDOWS
    if (error.value() == WSAETIMEDOUT) return DatagramResult::PacketLost;
#endif
    return DatagramResult::Failed;
}

void UdpServer::receiveLoop() {
    std::vector<unsigned char> buffer(kMaxDatagram);
    while (running_.load()) {
#if !BOOST_OS_WINDOWS
        // asio's synchronous receive ignores SO_RCVTIMEO: after EAGAIN it polls forever.
        pollfd ready{socket_->native_handle(), POLLIN, 0};
        if (::poll(&ready, 1, kReceiveTimeoutMs) <= 0) continue;
#endif
        boost::system::error_code error;
        boost::asio::ip::udp::endpoint peerEndpoint;
        const std::size_t received = socket_->receive_from(
            boost::asio::mutable_buffer(buffer.data(), buffer.size()), peerEndpoint, 0, error);
        if (error || received == 0) {
            continue;
        }
        const sockaddr_in peer = net::toSockaddr(peerEndpoint);
        if (lanPolicy_.allows(net::networkToHost32(peer.sin_addr.s_addr))) {
            handler_(std::vector<unsigned char>(buffer.begin(), buffer.begin() + received), peer);
        }
    }
}

}  // namespace ogbg::udp

#include "platform/datagram.h"

#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <mswsock.h>
#include <ws2tcpip.h>
#else
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace rerun::platform {
namespace {
#ifdef _WIN32
using Size = int;
using Descriptor = SOCKET;
constexpr Descriptor kBad = INVALID_SOCKET;
#else
using Size = socklen_t;
using Descriptor = int;
constexpr Descriptor kBad = -1;
#endif

sockaddr_in socketAddress(Address address) {
    sockaddr_in result{};
    result.sin_family = AF_INET;
    result.sin_port = htons(address.port);
    result.sin_addr.s_addr = htonl(address.ip);
    return result;
}

Address addressOf(const sockaddr_in& addr) {
    return {ntohl(addr.sin_addr.s_addr), ntohs(addr.sin_port)};
}
}  // namespace

struct DatagramSocket::Handle {
    Descriptor fd = kBad;
    Handle() {
#ifdef _WIN32
        static struct Winsock {
            Winsock() {
                WSADATA data;
                if (WSAStartup(MAKEWORD(2, 2), &data)) throw std::runtime_error("WSAStartup");
            }
            ~Winsock() { WSACleanup(); }
        } winsock;
#endif
        fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd == kBad) throw std::runtime_error("Cannot create UDP socket");
    }
    ~Handle() {
#ifdef _WIN32
        closesocket(fd);
#else
        close(fd);
#endif
    }
};

DatagramSocket::DatagramSocket(Address local) : handle(std::make_unique<Handle>()) {
    auto addr = socketAddress(local);
    if (bind(handle->fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr))
        throw std::runtime_error("Cannot bind UDP socket");
#ifdef _WIN32
    u_long nonblocking = 1;
    if (ioctlsocket(handle->fd, FIONBIO, &nonblocking))
#else
    if (fcntl(handle->fd, F_SETFL, O_NONBLOCK) == -1)
#endif
        throw std::runtime_error("Cannot set nonblocking UDP");
#ifdef _WIN32
    // Else a player who is gone lets the next read fail, though what others have sent waits behind it
    BOOL tells = FALSE;
    DWORD none = 0;
    WSAIoctl(handle->fd, SIO_UDP_CONNRESET, &tells, sizeof tells, nullptr, 0, &none, nullptr, nullptr);
#endif
}

DatagramSocket::~DatagramSocket() = default;

Address DatagramSocket::local() const {
    sockaddr_in addr{};
    Size n = sizeof addr;
    if (getsockname(handle->fd, reinterpret_cast<sockaddr*>(&addr), &n)) throw std::runtime_error("UDP local address");
    return addressOf(addr);
}

Address DatagramSocket::localFor(Address remote) const {
    auto here = local();
    if (here.ip) return here;
    DatagramSocket probe;
    auto addr = socketAddress(remote);
    if (connect(probe.handle->fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr))
        throw std::runtime_error("UDP route");
    return {probe.local().ip, here.port};
}

bool DatagramSocket::send(Address to, std::string_view bytes) const {
    if (!to.unicast() || bytes.size() > 2048) return false;
    auto addr = socketAddress(to);
    return sendto(handle->fd, bytes.data(), int(bytes.size()), 0, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == int(bytes.size());
}

std::optional<Datagram> DatagramSocket::read() const {
    sockaddr_in addr{};
    Size size = sizeof addr;
    char buffer[2049];  // extra byte distinguishes truncation from a maximum-sized host report
    const auto n = recvfrom(handle->fd, buffer, sizeof buffer, 0, reinterpret_cast<sockaddr*>(&addr), &size);
    if (n < 0) return {};
    return Datagram{addressOf(addr), std::string(buffer, size_t(n))};
}

}  // namespace rerun::platform

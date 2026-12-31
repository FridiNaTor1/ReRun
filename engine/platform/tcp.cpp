#include "platform/tcp.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <future>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace rerun::platform {

std::atomic<bool> Tcp::giveUp = false;

#ifdef _WIN32
static void startWinsock() {
    static struct Winsock {
        Winsock() {
            WSADATA data;
            if (WSAStartup(MAKEWORD(2, 2), &data)) throw std::runtime_error("WSAStartup");
        }
        ~Winsock() { WSACleanup(); }
    } winsock;
}
#endif

struct Tcp::Handle {
#ifdef _WIN32
    SOCKET fd;
    Handle() {
        startWinsock();
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd == INVALID_SOCKET) throw std::runtime_error("TCP socket");
    }
    ~Handle() { closesocket(fd); }
    bool poll(short events, int ms) const {
        WSAPOLLFD f{fd, events, 0};
        return WSAPoll(&f, 1, ms) > 0;
    }
#else
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    ~Handle() { if (fd >= 0) close(fd); }
    bool poll(short events, int ms) const {
        pollfd f{fd, events, 0};
        return ::poll(&f, 1, ms) > 0;
    }
#endif
    bool wait(short events, int ms) const {
        for (;; ms -= 50) {
            if (giveUp) throw std::runtime_error("TCP wait given up");
            if (poll(events, std::min(ms, 50))) return true;
            if (ms <= 50) return false;
        }
    }
};

Tcp::Tcp(Address remote) : handle(std::make_unique<Handle>()) {
    if (!remote.unicast()) throw std::invalid_argument("Server address");
    auto fd = handle->fd;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(remote.port);
    addr.sin_addr.s_addr = htonl(remote.ip);
#ifdef _WIN32
    u_long on = 1;
    if (ioctlsocket(fd, FIONBIO, &on)) throw std::runtime_error("TCP socket");
    int size = sizeof(int);
#else
    if (fd < 0 || fcntl(fd, F_SETFL, O_NONBLOCK) < 0) throw std::runtime_error("TCP socket");
    socklen_t size = sizeof(int);
#ifdef SO_NOSIGPIPE
    int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
#endif
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0) return;
    int error = 0;
    if (!handle->wait(POLLOUT, 10000) || getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) || error)
        throw std::runtime_error("TCP connection failed");
}

Tcp::~Tcp() = default;
bool Tcp::ready(int ms) const { return handle->wait(POLLIN, ms); }

std::string Tcp::read() {
    char bytes[4096];
    auto n = recv(handle->fd, bytes, sizeof bytes, 0);
    if (n <= 0) throw std::runtime_error("TCP connection lost");
    return {bytes, size_t(n)};
}

void Tcp::write(std::string_view bytes) {
    while (!bytes.empty()) {
        if (!handle->wait(POLLOUT, 10000)) throw std::runtime_error("TCP send timeout");
#ifdef MSG_NOSIGNAL
        constexpr int flags = MSG_NOSIGNAL;
#else
        constexpr int flags = 0;
#endif
        auto n = send(handle->fd, bytes.data(), int(bytes.size()), flags);
        if (n <= 0) throw std::runtime_error("TCP send failed");
        bytes.remove_prefix(size_t(n));
    }
}

// The resolver cannot be interrupted, so it has a thread of its own that is left behind when it takes too long.
uint32_t resolve(const std::string& host, int milliseconds, const std::atomic<bool>& stop) {
#ifdef _WIN32
    startWinsock();
#endif
    std::promise<uint32_t> promise;
    auto found = promise.get_future();
    std::thread([host, promise = std::move(promise)]() mutable {
        addrinfo hints{}, *list = nullptr;
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        uint32_t ip = 0;
        if (getaddrinfo(host.c_str(), nullptr, &hints, &list) == 0 && list) {
            sockaddr_in address;
            std::memcpy(&address, list->ai_addr, sizeof address);
            ip = ntohl(address.sin_addr.s_addr);
            freeaddrinfo(list);
        }
        promise.set_value(ip);
    }).detach();
    for (; milliseconds > 0 && !stop; milliseconds -= 50)
        if (found.wait_for(std::chrono::milliseconds(50)) == std::future_status::ready) return found.get();
    return 0;
}

}  // namespace rerun::platform

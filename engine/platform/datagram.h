#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace rerun::platform {

struct Address {
    uint32_t ip = 0;  // host order
    uint16_t port = 0;
    bool operator==(const Address&) const = default;
    bool unicast() const { return port && (ip >> 24) && (ip >> 28) < 14; }
};

struct Datagram {
    Address from;
    std::string bytes;
};

class DatagramSocket {
public:
    explicit DatagramSocket(Address local = {});
    ~DatagramSocket();
    Address local() const;
    Address localFor(Address remote) const;
    bool send(Address to, std::string_view bytes) const;
    std::optional<Datagram> read() const;

private:
    struct Handle;
    std::unique_ptr<Handle> handle;
};

}  // namespace rerun::platform

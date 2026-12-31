#pragma once

#include <atomic>

#include "platform/datagram.h"

namespace rerun::platform {

// A blocking client connection for the directory, chat and account worker.
class Tcp {
public:
    explicit Tcp(Address remote);
    ~Tcp();
    bool ready(int milliseconds) const;
    std::string read();
    void write(std::string_view bytes);
    static std::atomic<bool> giveUp;  // the program ends: every wait throws within 50 ms

private:
    struct Handle;
    std::unique_ptr<Handle> handle;
};

// The IPv4 address of a name, from the system's resolver; 0 when there is none, after so many milliseconds or when `stop` is set
uint32_t resolve(const std::string& host, int milliseconds, const std::atomic<bool>& stop);

}  // namespace rerun::platform

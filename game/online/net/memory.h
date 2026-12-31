#pragma once

#include <memory>

#include "online/net/link.h"

namespace rerun::online {

struct Conditions {
    uint32_t delayMs = 0;       // one way
    uint32_t jitterMs = 0;      // adds 0..jitterMs independently to each copy
    uint32_t loss = 0;          // probabilities in thousandths
    uint32_t duplicate = 0;
    uint32_t reorder = 0;       // hold for an extra delayMs + jitterMs + 1
};

// Connected on creation, peers 0..count-1. Advance the shared clock once for all
// endpoints. advance(0) delivers packets sent on a zero-delay network.
class MemoryNetwork {
public:
    explicit MemoryNetwork(size_t count, Conditions conditions = {}, uint32_t seed = 1);
    ~MemoryNetwork();
    Link& link(Peer peer);
    void advance(uint32_t elapsedMs);
    void conditions(Conditions value);
    void disconnect(Peer peer);  // permanent, discards traffic to and from this peer

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace rerun::online

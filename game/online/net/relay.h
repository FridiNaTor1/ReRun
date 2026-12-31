#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace rerun::online::net {

constexpr std::string_view kNatMagic = "\xfd\xfc\x1e\x66\x6a\xb2\x02";
constexpr size_t kMaxPacket = 1200;

// WarriorSpy protocol v1. Each negotiation owns a fresh ephemeral pair. The
// direction, counter and session token stay authenticated even on a direct path.
class Relay {
public:
    Relay(bool host, std::string cookie);
    ~Relay();
    std::string request() const;
    bool accept(std::string_view ready);  // only from the negotiation server
    std::string_view token() const;
    std::string seal(std::string_view payload);
    std::optional<std::string> open(std::string_view frame);

private:
    struct State;
    std::unique_ptr<State> state;
};

}  // namespace rerun::online::net

#pragma once

#include "online/spy/browser.h"
#include "online/spy/chat.h"

namespace rerun::online::spy {

// One per machine. Calls that wait for TCP replies belong on the network worker.
// The owner pumps poll even during a match and consumes udp.link() on the same thread.
class Client {
public:
    Client(Server server, const Account& login, Udp& udp, bool relayOnly = false);
    ~Client();
    void host(Listing game, const std::string& password = {});
    void update(Listing game);
    std::vector<Listing> list(const Filter& filter = {});
    void join(const Listing& game, std::string_view localHash, bool phone, const std::string& password = {});
    void join(const Listing& game, const lobby::Settings& installed, std::string_view edition, bool phone, const std::string& password = {});
    void leave();
    std::vector<ChatLine> poll(uint64_t nowMs);
    Chat& chat();
    bool listed() const;
    const std::map<Peer, std::string>& connected() const;
    const std::string& room() const;  // empty: in no lobby

private:
    void enter(const Listing& game, const std::string& password);
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace rerun::online::spy

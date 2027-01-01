#pragma once
#include <map>

#include "online/lobby/lobby.h"
#include "online/session/timeline.h"
#include "online/session/authority.h"
#include "online/session/glide.h"

namespace rerun::online::session {

// The host offers the original match, even if the lobby has changed since.
// The caller verifies the sender through the lobby before loading anything.
struct Offer {
    Peer host;
    lobby::State room;
    match::MatchSetup setup;
};
Offer readOffer(const Message& message, Peer host, const lobby::Settings& local);

// The room at the start of the match fixes the player numbers. Its revision
// identifies the match on this link. Subsequent arrivals stay in the lobby.
class Session {
public:
    Session(Link& link, const lobby::State& room, const LevelData& level, const match::MatchSetup& setup);

    Session(Link& link, const Offer& offer, const LevelData& level);
    // Only the host can invite a verified member. A peer without a seat
    // in the starting room can watch but never take control.
    bool invite(Peer peer, bool follows = false);

    // Called by each survivor with the successor elected by the lobby.
    // The caller keeps pumping the previously opened links to other guests.
    bool changeHost(Peer successor);
    bool migrating() const { return migrating_; }
    // This machine is the next host, but so far behind the others that it cannot go on from where they are
    bool lost() const { return lost_; }
    Peer host() const { return host_; }
    bool watching() const { return peers_.at(link_.self()).seats.empty(); }
    bool catchingUp() const { return catching_; }

    // As with the lobby, the caller routes messages and pumps the link.
    bool accept(const Message& message);
    // The host marks a departure. All of that machine's seats change
    // drivers on the next certain step.
    bool leave(Peer peer);
    bool away(Peer peer) const { return peers_.at(peer).away; }
    // Elapsed time only paces the steps. Whoever calls this once for each
    // step's length gets exactly one step each time. A span contains the hands
    // on this machine in seat order. Empty hands when its menu is open.
    // `tempered`: the caller's own clock already goes by tempo().
    void advance(uint32_t elapsedMs, std::span<const match::PlayerInput> hands, bool tempered = false);
    // How fast this machine's clock has to go to stay with the host's, 1 or a little beside it
    double tempo() const { return tempo_; }
    const Timeline& timeline() const { return timeline_; }
    std::vector<match::Correction> takeCorrections() { return timeline_.takeCorrections(); }
    // Of the winner's scene, for this machine alone
    void showOf(size_t standing) { timeline_.showOf(standing); }
    void showTable() { timeline_.showTable(); }
    bool running() const { return running_; }
    bool repairing() const { return replay_ != nullptr; }
    bool following() const { return following_; }
    uint32_t correctedThrough() const { return corrected_; }
    bool incompatible() const { return incompatible_; }
    // Machines with no budget for running ahead can display the certain
    // picture. Inputs and the host's stream continue at the same rate.
    void predict(bool enabled) { predict_ = enabled; }
    uint32_t predicted() const { return predicted_; }
    std::optional<SkipVote> skipVote() const;  // nothing before the first one
    uint32_t compared(Peer peer) const { return peers_.at(peer).compared; }
    uint32_t difference(Peer peer) const { return peers_.at(peer).difference; }

private:
    friend struct TimelineTest;
    using Packet = std::vector<uint8_t>;
    struct Member {
        bool ready = false, started = false;
        bool leaving = false, away = false, gone = false;  // gone: it has left the room, away alone: it may be heard again
        bool invited = false, returning = false, continuing = false;
        bool corrected = false, following = false, notify = false, sentEnd = false;
        uint32_t lastProgress = 0, replayTo = 0, newestSample = 0;
        uint32_t ack = 0, compared = 0, difference = 0;
        std::vector<size_t> seats;
    };

    Session(Link& link, const lobby::State& room, const LevelData& level, const match::MatchSetup& setup, bool late);
    Link& link_;
    Peer host_;
    uint64_t revision_;
    std::map<Peer, Member> peers_;
    std::vector<Peer> owners_;
    Packet hello_;
    bool running_ = false, incompatible_ = false, sentHello_ = false;
    HostStream hostStream_;
    GuestStream guestStream_;
    const LevelData& level_;
    Timeline timeline_;
    Glide glide_;
    std::unique_ptr<Timeline> replay_;
    uint32_t retryFrom_ = 0;
    bool following_ = false;
    uint32_t corrected_ = 0;
    uint8_t edition_ = 0;
    size_t carCursor_ = 0;
    world::ActorNumber objectCursor_ = 0;
    std::map<uint32_t, Authority> updates_;
    std::vector<Packet> packets_;
    std::deque<Packet> samples_;
    uint32_t sent_ = 0, hashes_ = 0, predicted_ = 0, newest_ = 0;
    int64_t clock_ = 0;  // thousandths of a step that are due; what is off by less than one waits for the next time
    uint64_t loadingMs_ = 0;
    // A guest's picture shows one step more each time, however the lines arrive. What it should show is known only on average.
    std::optional<uint32_t> shown_;
    double late_ = 0, tempo_ = 1;  // steps that the wanted one is ahead of it, smoothed
    uint32_t room_ = 0, roomy_ = 0, backlog_ = 0, quiet_ = 0;
    uint32_t shows(uint32_t most);
    double trip() const;
    static constexpr int64_t kAgain = 3;  // samples in a step
    uint32_t again_ = 0;                  // the next one that goes again
    // The host lets some samples wait (HostStream). The picture goes that much farther ahead, so that the newest hands are in it as before.
    // Not by the tempo: more samples would only wait there, too
    uint32_t mayWait_ = HostStream::kMostWaiting;  // so many this machine has the time for
    uint32_t extra_ = 0, spare_ = 0;  // steps farther; local steps in a row in which they were more than needed
    int64_t unseen_ = 0;              // hands missing in the picture, one step ago
    size_t playing_ = 0;
    bool catching_ = false, awake_ = false;  // awake_: it was in the match before and only stood still
    uint32_t joiningAt_ = 0;
    double workMs_ = 0;
    std::vector<bool> votes_, asked_;  // by the player: in a certain line; at the host also those that are not in one yet
    std::vector<bool> pressed_;        // the hands of this machine, one step ago: what is still down from the lobby is no vote
    unsigned ends_ = 0;                // so often the opening was told to end
    uint32_t endedAt_ = 0;
    bool predict_ = true;

    bool migrating_ = false, lost_ = false;
    Peer former_ = 0;
    uint64_t waitingMs_ = 0, nextNews_ = 0;
    std::map<Peer, uint32_t> heads_;
    bool migrationMessage(const Message& message);
    bool lateHead(const Message& message);
    void migrate(uint32_t elapsedMs);
    void promote();

    void start();
    std::vector<Event> departures();
    bool touring() const;
    SkipVote counted(const std::vector<bool>& votes) const;
    void ask(std::span<const match::PlayerInput> hands);
    void vote(std::vector<Event>& events);
    void note(const Line& line);
    void wake(Member& peer, uint32_t ack);
    void tick(std::span<const match::PlayerInput> hands);
    void sendLines();
    void sendHands();
    void watch();
    void apply(std::span<const Line> lines, bool silent);
    void report();
    void replay();
};

}  // namespace rerun::online::session

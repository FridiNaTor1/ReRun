#pragma once

#include <memory>
#include <optional>

#include "match/input.h"
#include "match/replay_file.h"
#include "online/lobby/lobby.h"
#include "online/session/stream.h"

namespace rerun {
class Disc;
class LevelData;
}

namespace rerun::online {
namespace session { class Timeline; }

enum class Phase { Joining, Lobby, Waiting, Loading, Playing, Watching, Results, Failed };

constexpr uint32_t kBetweenLevels = 16000;  // milliseconds, for the winner's scene and the table

// Copy for a page, or borrow until the next call to Service. The room stays
// live during play. Only the setup and local seat indices are frozen.
struct PageState {
    Phase phase = Phase::Joining;
    Peer self = 0, host = 0;
    lobby::State room;
    std::vector<lobby::Member> left;
    std::optional<lobby::Admission> refusal;
    std::string error;
    std::string content;  // what this machine has installed
    match::MatchSetup setup;
    std::vector<size_t> local;  // indices in setup.players, in local pad order
    match::MatchResult result;
    bool due = false;  // to the host: everybody is ready or the countdown is over, start() may follow
    std::optional<size_t> champion;  // Results: the standing of who has won the series, after its last level
    match::Tournament table;  // of a series, with this level once it is over
    std::vector<size_t> entrants;  // Results: for each standing its number in the table
    bool goesOn = false;      // Results: another level follows by itself, in so many milliseconds
    uint32_t nextMs = 0;
    bool migrating = false, catchingUp = false, following = false;
    bool hosting() const { return host == self; }
    bool original() const { return room.settings.content == "xbox"; }  // * in the browser
};

// One per connected machine. Pump the transport before advance(), on the
// same thread. The link must outlive the service. No socket or account work
// is required of the pages.
class Service {
public:
    // The host's member names the installed content when the settings use less.
    Service(Link& link, lobby::Member host, lobby::Settings settings);
    Service(Link& link, Peer host, lobby::Member local, lobby::Settings installed);
    ~Service();
    const PageState& state() const;
    // Without ready it is where the cursor stands. That goes out five times
    // a second at most, state() has it at once.
    bool choose(uint8_t slot, match::CharacterId character, uint8_t look, bool ready);
    bool say(std::string_view text);
    // Everybody at this machine, in the lobby, and their pictures (data/avatars.h)
    bool seats(const std::vector<std::string>& names, std::span<const uint8_t> avatars = {});
    bool configure(lobby::Settings settings);
    // The host keeps places for these accounts, and says who came together. For every poll
    void company(const std::vector<std::string>& held, const std::map<std::string, uint8_t>& groups);
    bool start(uint32_t seed, bool opening = true);  // host, when all ready or due
    bool watch();  // waiting member
    std::shared_ptr<const LevelData> load(const Disc& disc);  // synchronous, selects host content
    bool loaded(std::shared_ptr<const LevelData> level);  // Loading, for state().setup.level
    bool back();  // Results to Lobby, or stop watching. Not while the series goes on

    // Authenticated staging membership in arrival order, including self.
    void staging(const std::map<Peer, std::string>& connected, std::span<const std::string> order);
    void departed(Peer peer);
    // An empty span sends neutral hands. Keep advancing under menus.
    void advance(uint32_t elapsedMs, std::span<const match::PlayerInput> hands = {}, bool tempered = false);
    double tempo() const;  // session::Session
    void predict(bool on);  // off: this machine shows certain steps only, for one that has to save time
    void showTable();  // of the winner's scene: its camera goes back
    std::optional<session::SkipVote> skipVote() const;  // of the opening, from the first one who wants it to end
    // How the match runs here, for the log
    struct Health {
        uint32_t ahead = 0;      // steps that the picture shows before they are certain
        uint32_t corrected = 0;  // the last step that the host's word has changed
        bool repairing = false, catchingUp = false;
    };
    std::optional<Health> health() const;
    const session::Timeline* timeline() const;  // picture, effects, deeds and recording, while loaded
    std::vector<match::Correction> takeCorrections();  // Timeline::takeCorrections()

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace rerun::online

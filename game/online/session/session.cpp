#include "online/session/session.h"

#include <algorithm>
#include <utility>
#include <array>
#include <cmath>
#include <stdexcept>

#include "online/session/wire.h"
#include "world/world.h"
#include "platform/this_thread.h"

namespace rerun::online::session {
using namespace wire;
namespace {

using Hand = match::PlayerInput;
constexpr std::array fields = {&Hand::thrust, &Hand::turn, &Hand::pitch, &Hand::reverse, &Hand::cameraX, &Hand::cameraY};
constexpr uint32_t kWaiting = 4;  // lines at most that a spectator keeps for even motion
constexpr uint32_t kLongestStallMs = 5000;  // then the others count this machine as gone

// Send recent lines again, plus the oldest gap when the acknowledgement
// is further behind. A full 64-player line may require fragmentation.
template<class Packets>
void repeat(Link& link, Peer to, const Packets& packets, size_t first) {
    const auto send = [&](size_t index) {
        const auto& packet = packets[index];
        link.send(to, packet, packet.size() > Link::kDatagram);
    };
    if (first >= packets.size()) return;
    if (packets.size() - first > 3) {
        send(first);
        first = packets.size() - 3;
    }
    for (size_t i = first; i < packets.size(); ++i) send(i);
}

}  // namespace

Offer readOffer(const Message& message, Peer host, const lobby::Settings& local) {
    ByteReader in(message.bytes);
    if (!message.reliable || message.from != host || in.u8() != Setup) throw FormatError("unexpected match offer");
    Offer offer;
    offer.host = host;
    auto& room = offer.room;
    room.running = true;
    room.revision = number(in);
    room.settings = local;
    if (in.u8() > static_cast<uint8_t>(pita::Layout::HD) || text(in) != local.version) throw FormatError("match version differs");
    // The lobby has checked that this edition can play the host's arena.
    room.settings.content = text(in);
    room.settings.hash = text(in);
    if (room.settings.content == local.content && room.settings.hash != local.hash)
        throw FormatError("match content differs");
    const auto count = in.u8();
    if (!count || count > match::kMaxPlayers) throw FormatError("invalid seats");
    std::vector<Peer> owners;
    std::vector<uint8_t> looks;
    for (size_t i = 0; i < count; ++i) {
        owners.push_back(in.u32());
        looks.push_back(in.u8());
    }
    if (std::ranges::find(owners, host) == owners.end() || in.u32() != match::Recording::kVersion) throw FormatError("wrong host or recording version");
    auto recording = match::readRecording(in.bytes(in.left()));
    offer.setup = std::move(recording.setup);
    const auto& setup = offer.setup;
    if (setup.variant == match::Variant::Usual) offer.setup.rules.teamSmacksToWin = local.rules.teamSmacksToWin;  // which that event has not, nor its recording
    if (recording.steps || setup.players.size() != count || setup.level != local.arena || setup.mode != local.mode || setup.variant != local.variant ||
        std::ranges::any_of(setup.players, [&](const auto& player) { return player.difficulty != local.difficulty; }) || setup.rules != local.rules || setup.viewsOnScreen != 1 || setup.demo)
        throw FormatError("invalid match offer");
    for (size_t i = 0; i < count; ++i) {
        if (!i || owners[i] != owners[i - 1]) {
            if (std::ranges::find(room.members, owners[i], &lobby::Member::peer) != room.members.end())
                throw FormatError("split member in match offer");
            room.members.push_back({owners[i]});
        }
        const auto& player = setup.players[i];
        room.members.back().seats.push_back({player.name, player.character, looks[i], true});
    }
    return offer;
}

Session::Session(Link& link, const Offer& offer, const LevelData& level)
    : Session(link, offer.room, level, offer.setup, true) {
    host_ = offer.host;
}

Session::Session(Link& link, const lobby::State& room, const LevelData& level, const match::MatchSetup& setup)
    : Session(link, room, level, setup, false) {}

Session::Session(Link& link, const lobby::State& room, const LevelData& level, const match::MatchSetup& setup, bool late)
    : link_(link), host_(room.members.at(0).peer), revision_(room.revision), hello_(header(Ready, revision_)),
      hostStream_(setup.players.size()), guestStream_(setup.players.size()), level_(level), timeline_(level, setup) {
    const auto& settings = room.settings;
    if (!room.running || settings.version.empty() || settings.hash.empty() || settings.content.empty() ||
        setup.rules != settings.rules || setup.level != settings.arena || setup.mode != settings.mode || setup.variant != settings.variant)
        throw std::invalid_argument("match differs from room");
    edition_ = static_cast<uint8_t>(timeline_.memory_->world().players.at(0).car->shared->data.layout);
    hello_.push_back(edition_);
    text(hello_, settings.version);
    text(hello_, settings.content);
    text(hello_, settings.hash);
    put(hello_, setup.players.size(), 1);
    size_t player = 0;
    for (const auto& member : room.members) {
        if (member.waiting) continue;
        if (member.seats.empty() || peers_.contains(member.peer)) throw std::invalid_argument("invalid member");
        auto& peer = peers_[member.peer];
        peer.following = room.follows(member.peer);
        if (member.peer == link.self()) following_ = peer.following;
        for (const auto& seat : member.seats) {
            if (player >= setup.players.size() || seat.character != setup.players[player].character)
                throw std::invalid_argument("wrong character");
            put(hello_, member.peer, 4);
            hello_.push_back(seat.look);
            peer.seats.push_back(player++);
            owners_.push_back(member.peer);
        }
    }
    votes_.resize(player), asked_.resize(player), pressed_.assign(player, true);
    if (late) {
        catching_ = true;
        peers_[link.self()].away = true;
    }
    if (player != setup.players.size() || !peers_.contains(link.self()) || !peers_.contains(host_))
        throw std::invalid_argument("wrong players");
    playing_ = player;
    // The recording header includes its own format version and every rule.
    match::Recording recording;
    recording.setup = setup;
    put(hello_, match::Recording::kVersion, 4);
    const auto bytes = match::writeRecording(recording);
    hello_.insert(hello_.end(), bytes.begin(), bytes.end());
    if (hello_.size() > Link::kReliable) throw std::invalid_argument("setup too large");
    peers_.at(link.self()).ready = true;
}

bool Session::invite(Peer id, bool follows) {
    if (host_ != link_.self() || id == host_ || !running_ || timeline_.result().over) return false;
    auto it = peers_.find(id);
    if (it != peers_.end() && (!it->second.away || it->second.invited)) return false;
    if (it == peers_.end() && peers_.size() >= match::kMaxPlayers) return false;
    auto offer = hello_;
    offer.front() = Setup;
    if (!link_.send(id, offer, true)) return false;
    auto& peer = peers_[id];
    auto seats = std::move(peer.seats);
    peer = {};
    peer.seats = std::move(seats);
    peer.away = !peer.seats.empty();
    peer.invited = true;
    peer.following = follows;
    peer.lastProgress = timeline_.steps();
    return true;
}

bool Session::leave(Peer id) {
    if (link_.self() != host_ || id == host_) return false;
    const auto member = peers_.find(id);
    if (member == peers_.end() || member->second.leaving) return false;
    auto& peer = member->second;
    peer.gone = true;
    if (peer.invited || peer.seats.empty()) {
        if (peer.seats.empty()) peers_.erase(member);
        else peer.returning = peer.invited = false;
        return true;
    }
    if (peer.away) return false;
    peer.leaving = true;
    return true;
}

// Whoever only stood still is heard again: his session is still there, so he gets the lines from where he is, like one who has
// come back, and then his car
void Session::wake(Member& peer, uint32_t ack) {
    peer.invited = true;
    peer.returning = false, peer.newestSample = 0;
    peer.ack = std::max(peer.ack, ack);
    peer.replayTo = 0;
    peer.lastProgress = timeline_.steps();
}

std::vector<Event> Session::departures() {
    std::vector<Event> changes;
    const auto& rules = timeline_.recording().setup.rules;
    for (auto& [id, peer] : peers_) {
        if (id == host_) continue;
        if (peer.invited && timeline_.steps() - peer.lastProgress >= 30 * kStepsPerSecond) {
            peer.invited = false;
            peer.away = true;
        }
        if (peer.returning) {
            for (const auto seat : peer.seats) changes.push_back({Event::Return, static_cast<uint8_t>(seat)});
            playing_ += peer.seats.size();
            peer.returning = peer.invited = peer.away = false;
            peer.lastProgress = timeline_.steps();
            continue;
        }
        if (peer.away || peer.invited) continue;
        if (!peer.leaving && timeline_.steps() - peer.lastProgress < kWindow) continue;
        peer.away = true;
        for (const auto seat : peer.seats) {
            --playing_;
            const bool fill = rules.computerCars && playing_ < lobby::kComputerFill;
            changes.push_back({fill ? Event::Computer : Event::Leave, static_cast<uint8_t>(seat)});
        }
    }
    return changes;
}

// The drivers are still shown: nobody has begun to count down
bool Session::touring() const { return running_ && timeline_.certain_.opening.runs && !timeline_.certain_.opening.countdown; }

SkipVote Session::counted(const std::vector<bool>& votes) const {
    SkipVote out;
    size_t there = 0;
    for (const auto& [id, peer] : peers_) {
        if (peer.away) continue;
        there += peer.seats.size();
        for (const auto seat : peer.seats) out.votes += votes[seat];
    }
    out.needed = (there + 1) / 2;
    return out;
}

std::optional<SkipVote> Session::skipVote() const {
    const auto out = counted(votes_);
    return touring() && out.votes ? std::optional(out) : std::nullopt;
}

// A press of this machine's players. It is asked for until it is in a certain line, whoever is the host then
void Session::ask(std::span<const Hand> hands) {
    const auto& seats = peers_.at(link_.self()).seats;
    for (size_t i = 0; i < hands.size(); ++i) {
        const bool now = hands[i].held(Hand::kSkip);
        if (now && !pressed_[i] && touring()) asked_[seats[i]] = true;
        pressed_[i] = now;
    }
}

// The host's part. The way through the gates or of the flag is a piece of its own before the drivers (world::Opening::skip), so it can take two
void Session::vote(std::vector<Event>& events) {
    if (!touring()) return;
    auto votes = votes_;
    for (size_t seat = 0; seat < votes.size(); ++seat) {
        if (!asked_[seat] || votes[seat] || peers_.at(owners_[seat]).away) continue;
        if (std::ranges::find(events, uint8_t(seat), &Event::player) != events.end()) continue;  // it has just come back
        events.push_back({Event::Vote, static_cast<uint8_t>(seat)});
        votes[seat] = true;
    }
    const auto count = counted(votes);
    if (!count.votes || count.votes < count.needed || ends_ == 2 || (ends_ && timeline_.steps() < endedAt_ + 2)) return;
    // In the name of one of them: the match takes nothing from a seat whose player is gone
    for (size_t seat = 0; seat < votes.size(); ++seat)
        if (votes[seat] && !peers_.at(owners_[seat]).away) return events.push_back({Event::EndOpening, static_cast<uint8_t>(seat)});
}

void Session::note(const Line& line) {
    for (const auto event : line.events) {
        if (event.kind == Event::Vote) votes_[event.player] = true;
        if (event.kind == Event::EndOpening) ++ends_, endedAt_ = line.step;
    }
}

bool Session::accept(const Message& message) {
    if (!message.bytes.empty() && message.bytes.front() >= Head) return migrationMessage(message);
    if (migrating_ && link_.self() == host_) return false;
    const auto it = peers_.find(message.from);
    if (it == peers_.end() || message.from == link_.self()) return false;
    Member& peer = it->second;
    try {
        ByteReader in(message.bytes);
        const auto kind = in.u8();
        if (number(in) != revision_) return false;
        if (link_.self() != host_) {
            if (message.from != host_) return false;
            if (kind == Objects && message.bytes.size() <= (message.reliable ? Link::kReliable : Link::kDatagram)) {
                auto update = Authority::read(in);
                if (message.reliable != update.over) return false;
                if (update.step < timeline_.steps()) return true;
                if (update.over) {
                    if (update.cars.size() != timeline_.result().standings.size()) return false;
                    if (std::ranges::any_of(updates_, [](const auto& pair) { return pair.second.over; })) return false;
                } else if (update.step - timeline_.steps() > kWindow) return true;
                following_ = true;
                if (update.step == timeline_.steps()) {
                    if (update.over) {
                        timeline_.restore();
                        timeline_.memory_->correct([&](world::World& game) { update.apply(game, timeline_.memory_->actors()); });
                        timeline_.keep();
                        corrected_ = update.step;
                    }
                    return true;
                }
                updates_.try_emplace(update.step, std::move(update));
                return true;
            }
            if (kind == Replay && message.reliable && !retryFrom_) {
                const uint32_t second = in.u32();
                if (in.left() || !second || second > timeline_.recording().hashes.size()) return false;
                retryFrom_ = second;
                replay_ = std::make_unique<Timeline>(level_, timeline_.recording().setup);
                return true;
            }
            if (kind == Reject && message.reliable && !in.left()) return incompatible_ = true;
            if (kind == Start && message.reliable && !in.left()) return running_ = true;
            if (kind == Start && message.reliable && catching_ && in.left() == 4) {
                joiningAt_ = in.u32();
                newest_ = std::max(newest_, joiningAt_);
                return running_ = true;
            }
            if (kind == History && message.reliable) {
                newest_ = std::max(newest_, in.u32());
                while (in.left()) {
                    const auto delta = in.bytes(in.u16());
                    if (!guestStream_.receive(delta)) return false;
                    newest_ = std::max(newest_, le32(delta.data()) + 1);
                }
                return true;
            }
            if (kind != Step) return false;
            const auto delta = in.bytes(in.left());
            if (!guestStream_.receive(delta)) return false;
            newest_ = std::max(newest_, le32(delta.data()) + 1);
            return true;
        }
        if (peer.leaving || peer.gone) return false;
        if (peer.away && !peer.invited && (kind == Hands || kind == Progress)) {
            const auto ack = in.u32();
            if (!running_ || !peer.ready || ack > timeline_.steps()) return false;
            wake(peer, ack);
            return true;
        }
        if (kind == Ready && message.reliable) {
            const auto edition = in.u8();
            bool agrees = message.bytes == hello_;
            if (edition != edition_ && edition <= static_cast<uint8_t>(pita::Layout::HD)) {
                ByteReader own(hello_);
                own.u8(), number(own), own.u8();  // message kind, revision and edition
                agrees = text(in) == text(own);
                text(in), text(in), text(own), text(own);
                agrees &= std::ranges::equal(in.bytes(in.left()), own.bytes(own.left()));
            }
            if (!agrees && running_) return false;
            if (!agrees) incompatible_ = true;
            else {
                peer.ready = true;
                peer.following |= edition != edition_;
            }
            return true;
        }
        if (!running_ || !peer.ready) return false;
        if (kind == Hash && message.reliable) {
            const auto attempt = in.u8();
            const uint32_t second = in.u32();
            const auto hash = number(in);
            const auto& checks = timeline_.recording().hashes;
            if (in.left() || !second || second > checks.size()) return false;
            // Reliable reports already in flight describe the old world.
            if (attempt == 0 && peer.difference) return true;
            if (attempt > 1 || (attempt && !peer.difference) || second != peer.compared + 1) return false;
            if (checks[second - 1] != hash && !peer.following) {
                peer.difference = second;
                peer.notify = true;
                peer.following = true;
            } else {
                peer.compared = second;
                peer.corrected = attempt != 0;
            }
            return true;
        }
        if (kind == Progress) {
            const uint32_t ack = in.u32();
            if (in.left() || ack > timeline_.steps()) return false;
            if (!peer.invited && !peer.seats.empty()) return true;  // late after the return
            if (ack > peer.ack) {
                peer.ack = ack;
                peer.lastProgress = timeline_.steps();
            }
            const auto near = 2 + (peer.seats.empty() ? kWaiting : 0) + std::min(1000u, link_.rttMs(message.from)) * kStepsPerSecond / 1000;
            if (timeline_.steps() - peer.ack <= near && (!peer.difference || peer.corrected)) {
                if (peer.seats.empty()) peer.invited = peer.away = false;
                else if (peer.ack && peer.compared >= peer.ack / match::Recording::kStepsPerHash) peer.returning = true;
            }
            return true;
        }
        if (kind != Hands || peer.seats.empty()) return false;
        const auto ack = in.u32(), sample = in.u32();
        const uint32_t mayWait = in.u8();
        if (peer.away) {  // it has not come yet to the step in which its car was taken
            if (ack > timeline_.steps()) return false;
            if (ack > peer.ack) peer.ack = ack, peer.lastProgress = timeline_.steps();
            return true;
        }
        if (ack > timeline_.steps() || in.left() != peer.seats.size() * 14) return false;
        std::vector<Hand> hands(peer.seats.size());
        for (auto& hand : hands) {
            for (const auto field : fields) hand.*field = in.i16();
            hand.buttons = in.u16();
        }
        if (mayWait > HostStream::kMostWaiting || !hostStream_.sample(peer.seats, sample, hands)) return false;
        if (sample >= peer.newestSample) {  // packets come in any order, and again
            peer.newestSample = sample;
            for (const size_t seat : peer.seats) hostStream_.mayWait(seat, mayWait);
        }
        for (size_t i = 0; i < hands.size(); ++i)
            if (hands[i].held(Hand::kSkip)) asked_[peer.seats[i]] = true;
        if (ack > peer.ack) {
            peer.lastProgress = timeline_.steps();
            peer.ack = ack;
        }
        return true;
    } catch (const FormatError&) {
        return false;
    }
}

void Session::start() {
    if (link_.self() != host_) {
        if (!sentHello_) sentHello_ = link_.send(host_, hello_, true);
        return;
    }
    if (!incompatible_) {
        for (auto& [id, peer] : peers_) {
            if (peer.ready || peer.leaving) continue;
            if (loadingMs_ < 30000) return;
            peer.leaving = true;
        }
    }
    bool all = true;
    for (auto& [id, peer] : peers_) {
        if (id == host_ || peer.started || peer.leaving) continue;
        peer.started = link_.send(id, header(incompatible_ ? Reject : Start, revision_), true);
        all &= peer.started;
    }
    running_ = all && !incompatible_;
}

void Session::sendLines() {
    Packet state;
    for (auto& [id, peer] : peers_) {
        if (peer.notify) {
            auto event = header(Replay, revision_);
            put(event, peer.difference, 4);
            if (link_.send(id, event, true)) peer.notify = false;
        }
        if (id == host_ || (peer.away && !peer.invited) || !peer.ready) continue;
        if (peer.continuing) {
            auto go = header(Continue, revision_);
            put(go, former_, 4);
            put(go, host_, 4);
            if (!link_.send(id, go, true)) continue;
            peer.continuing = false;
            peer.started = true;
        }
        if (!peer.started) {
            auto start = header(Start, revision_);
            put(start, timeline_.steps(), 4);
            if (!link_.send(id, start, true)) continue;
            peer.started = true;
        }
        if (peer.following && timeline_.steps() && !peer.sentEnd) {
            if (state.empty()) state = Authority::send(revision_, timeline_.steps(), timeline_.memory_->world(), timeline_.memory_->actors(), carCursor_, objectCursor_);
            const bool end = timeline_.result().over;
            if (link_.send(id, state, end) && end) peer.sentEnd = true;
        }
        if (packets_.size() - peer.ack < kWindow) repeat(link_, id, packets_, peer.ack);
        // An inbox can fill during a stall. Repeating one old line every
        // round trip would then be slower than the match itself. Allow
        // one reliable batch at a time until the gap closes.
        if (packets_.size() - peer.ack <= kStepsPerSecond / 2 || peer.ack < peer.replayTo) continue;
        auto history = header(History, revision_);
        const auto offset = history.size();
        uint32_t end = peer.ack;
        put(history, packets_.size(), 4);
        while (end < packets_.size() && end - peer.ack < kWindow) {
            const auto delta = std::span(packets_[end]).subspan(offset);
            if (history.size() + 2 + delta.size() > Link::kReliable) break;
            put(history, delta.size(), 2);
            history.insert(history.end(), delta.begin(), delta.end());
            ++end;
        }
        if (link_.send(id, history, true)) peer.replayTo = end;
    }
}

void Session::sendHands() {
    repeat(link_, host_, samples_, 0);
    // After a halt many are missing at once, and the oldest alone would bring back one for each round trip: half a second without a line cost four
    // seconds without hands at 300 ms. So all that should have been confirmed by now go again, some in each step, the oldest first
    const uint32_t oldest = sent_ - static_cast<uint32_t>(samples_.size());
    const int64_t late = static_cast<int64_t>(samples_.size()) - std::llround(std::ceil(2 + trip() + extra_)) - kAgain;
    for (int64_t i = 0; i < std::min(kAgain, late - 1); ++i) {
        // Round and round: their number grows while the line is dead
        if (again_ <= oldest || again_ >= oldest + late) again_ = oldest + 1;
        link_.send(host_, samples_[again_++ - oldest], false);
    }
}

// The way to the host and back, in steps. 0: not measured yet
double Session::trip() const { return std::min(1000u, link_.rttMs(host_)) * kStepsPerSecond / 1000.0; }

void Session::replay() {
    if (!replay_) return;
    const auto first = replay_->steps();
    const uint32_t count = std::min(12u, timeline_.steps() - first);
    replay_->certain(std::span(guestStream_.lines()).subspan(first, count), true);
    if (replay_->steps() != timeline_.steps() && !replay_->result().over) return;
    // A different local finish time cannot supersede the host's result.
    if (!replay_->result().over && !timeline_.result().over) timeline_.correct(*replay_);
    replay_.reset();
    hashes_ = retryFrom_ - 1;
    report();
}

void Session::report() {
    if (replay_) return;
    const auto& hashes = timeline_.recording().hashes;
    while (hashes_ < hashes.size()) {
        auto packet = header(Hash, revision_);
        packet.push_back(retryFrom_ != 0);
        put(packet, hashes_ + 1, 4);
        put(packet, hashes[hashes_], 8);
        if (!link_.send(host_, packet, true)) break;
        ++hashes_;
    }
}

void Session::apply(std::span<const Line> lines, bool silent) {
    for (const auto& line : lines) {
        note(line);
        for (const auto event : line.events)
            if (event.drives()) peers_.at(owners_[event.player]).away = event.kind != Event::Return;
    }
    timeline_.commit(lines, silent, following_ ? &updates_ : nullptr, &corrected_);
}

void Session::watch() {
    const auto& lines = guestStream_.lines();
    auto pending = std::span(lines).subspan(timeline_.steps());
    if (catching_) pending = pending.first(std::min<size_t>(pending.size(), 12));
    else {
        // One step each time, also when two lines come together: what waits then is there when the next one is late. When there was
        // always one too many for some seconds, it is played as well.
        backlog_ = std::min(backlog_, static_cast<uint32_t>(pending.size()));
        const bool spare = ++quiet_ % (3 * kStepsPerSecond) == 0 && backlog_ > 1;
        if (quiet_ % (3 * kStepsPerSecond) == 0) backlog_ = kWindow;
        pending = pending.first(std::min(pending.size(), pending.size() > kWaiting ? pending.size() - kWaiting : size_t{1} + spare));
    }
    const bool caught = catching_;
    apply(pending, catching_);
    timeline_.ahead(0);
    if (caught || !timeline_.aside_) glide_.reset();
    else glide_.show(timeline_.ahead_);
    report();
    if (catching_ && timeline_.steps() >= joiningAt_) {
        if (watching()) {
            if (timeline_.steps() + 2 >= newest_) catching_ = false;
        } else if (!away(link_.self()) && timeline_.steps() > joiningAt_) {
            const auto& taken = lines[timeline_.steps() - 1].taken;
            sent_ = timeline_.steps();
            for (const auto seat : peers_.at(link_.self()).seats) sent_ = std::min(sent_, taken[seat]);
            catching_ = false;
            return;
        }
    }
    auto packet = header(Progress, revision_);
    put(packet, timeline_.steps(), 4);
    link_.send(host_, packet, false);
}

// How many steps ahead of the certain ones this picture is, `most` at most
uint32_t Session::shows(uint32_t most) {
    // The work of a step is measured anew each time. More room counts when it has been there for a while
    if (most <= room_) room_ = most, roomy_ = 0;
    else if (++roomy_ >= 2 * kStepsPerSecond || !shown_) room_ = most, roomy_ = 0;
    const double trip = this->trip();
    if (!shown_) extra_ = spare_ = 0, unseen_ = 0;
    // Hands that the coming picture would not have: none, but for what the host lets wait. While the average below is still on its way that is
    // its matter, and a number that changes from step to step is a halt at the host
    const auto waits = static_cast<int64_t>(timeline_.local_[peers_.at(link_.self()).seats.front()].hands.size());
    const int64_t lead = shown_ ? int64_t(*shown_) + 1 - timeline_.steps() : waits;
    const int64_t unseen = waits - lead;
    const bool halt = double(waits) > 2 + trip + extra_ + HostStream::kMostWaiting;
    const bool settled = !halt && trip > 0 && 2 + trip + extra_ - double(lead) < 1.5;  // 0: not measured yet
    if (settled && unseen > 0 && unseen == unseen_ && extra_ < HostStream::kMostWaiting && lead < room_) ++extra_, ++*shown_, unseen_ = 0;
    else unseen_ = unseen;
    spare_ = extra_ && unseen < 0 && double(waits) <= 1 + trip + extra_ ? spare_ + 1 : 0;
    if (spare_ > 10 * kStepsPerSecond) --extra_, spare_ = 0, --*shown_;
    mayWait_ = static_cast<uint32_t>(std::clamp(double(room_) - std::ceil(1 + trip), 0.0, double(HostStream::kMostWaiting)));
    const double wanted = timeline_.steps() + std::min(2 + trip + extra_, double(room_));
    const double off = shown_ ? wanted - (*shown_ + 1) : 0;
    if (!shown_ || std::abs(off) > 10) {  // the first one, or a real halt
        shown_ = static_cast<uint32_t>(std::lround(wanted));
        late_ = 0;
    } else {
        ++*shown_;
        late_ += (off - late_) / kStepsPerSecond;
        if (std::abs(late_) > 1.5) {  // the way has become longer or shorter
            const int by = late_ > 0 ? 1 : -1;
            shown_ = *shown_ + static_cast<uint32_t>(by);
            late_ -= by;
        }
    }
    tempo_ = 1 + std::clamp(late_ * 0.02, -0.02, 0.02);
    shown_ = std::max(*shown_, timeline_.steps());
    return std::min(*shown_ - timeline_.steps(), room_);
}

void Session::tick(std::span<const Hand> hands) {
    const auto& seats = peers_.at(link_.self()).seats;
    ask(hands);
    if (link_.self() == host_) {
        if (!timeline_.result().over) {
            auto events = departures();
            // The computer had the car when this machine became the host
            const bool back = std::exchange(peers_.at(host_).away, false);
            if (back) {
                for (const auto seat : seats) events.push_back({Event::Return, static_cast<uint8_t>(seat)});
                playing_ += seats.size();
            } else if (!hostStream_.sample(seats, sent_++, hands)) throw std::invalid_argument("host hands");
            vote(events);
            const auto before = hostStream_.last();
            const Line line = hostStream_.next(events);
            note(line);
            auto packet = header(Step, revision_);
            const auto delta = encode(line, line.step ? &before : nullptr);
            packet.insert(packet.end(), delta.begin(), delta.end());
            packets_.push_back(std::move(packet));
            timeline_.certain({&line, 1});
        }
        sendLines();
        return;
    }

    // It stood still for so long that the computer has the car
    if (!catching_ && !watching() && away(link_.self())) {
        catching_ = awake_ = true;
        joiningAt_ = timeline_.steps();
        samples_.clear();
        for (const auto seat : seats) timeline_.local_[seat].hands.clear();
        timeline_.ahead(0);
        predicted_ = 0;
        shown_.reset(), tempo_ = 1;
        glide_.reset();
    }
    if (catching_ || watching()) return watch();
    const auto& lines = guestStream_.lines();
    const auto count = guestStream_.certain();
    if (count && !samples_.empty()) {
        auto taken = lines.back().taken.at(seats.front());
        for (const auto seat : seats) taken = std::min(taken, lines.back().taken.at(seat));
        while (!samples_.empty() && sent_ - samples_.size() < taken) samples_.pop_front();
    }
    if (!timeline_.result().over && samples_.size() < kWindow) {
        auto packet = header(Hands, revision_);
        put(packet, count, 4);
        put(packet, sent_++, 4);
        put(packet, mayWait_, 1);
        for (size_t i = 0; i < hands.size(); ++i) {
            if (!count || sent_ > lines.back().taken[seats[i]]) timeline_.press(seats[i], hands[i]);
            for (auto field : fields) put(packet, static_cast<uint16_t>(hands[i].*field), 2);
            Hand asks = hands[i];
            asks.release(Hand::kSkip);
            if (asked_[seats[i]] && !votes_[seats[i]] && touring()) asks.buttons |= Hand::kSkip;
            put(packet, asks.buttons, 2);
        }
        samples_.push_back(std::move(packet));
    }
    sendHands();
    const auto from = timeline_.steps();
    const double began = threadMilliseconds();
    const auto arrived = std::span(lines).subspan(from);
    apply(arrived, false);
    report();
    // Reserve 25 ms for simulation (ONLINE.md). The first interval is
    // measured on this machine, independent of how long a frame takes.
    predicted_ = 0;
    if (!timeline_.result().over)
        predicted_ = shows(!predict_ ? 0 : workMs_ > 0 ? static_cast<uint32_t>(std::clamp(25.0 / workMs_ - 1.0, 0.0, double(kWindow))) : kWindow);
    timeline_.ahead(predicted_);
    if (timeline_.aside_) glide_.show(timeline_.ahead_);
    else glide_.reset();
    const uint32_t total = timeline_.steps() - from + predicted_;
    if (total) {
        const double ms = (threadMilliseconds() - began) / total;
        workMs_ = workMs_ ? (workMs_ * 7 + ms) / 8 : ms;
    }
}

void Session::advance(uint32_t elapsedMs, std::span<const Hand> hands, bool tempered) {
    timeline_.beginFrame();
    if (migrating_) return migrate(elapsedMs);
    if (!running_) {
        loadingMs_ += elapsedMs;
        start();
        // Time spent waiting for the room does not count as playing time.
        if (running_) elapsedMs = 0;
    }
    if (!running_ || incompatible_) return;
    if (hands.size() != peers_.at(link_.self()).seats.size()) throw std::invalid_argument("seat count");
    // After a long stall (a machine that slept) the others have gone on
    // without this one. Do not work through all of it before the next picture.
    // Simulation time itself is always 1/30 s.
    clock_ += std::llround(std::min(elapsedMs, kLongestStallMs) * kStepsPerSecond * (tempered ? 1.0 : tempo_));
    // A step's length is no whole number of milliseconds, so it is not the moment that counts but whether one is due by and large
    for (bool first = true; clock_ > (first ? 0 : 1000); first = false) {
        clock_ -= 1000;
        replay();
        tick(hands);
        if (!timeline_.result().over) continue;
        const auto& seats = peers_.at(link_.self()).seats;
        timeline_.celebrate(seats.empty() ? std::nullopt : std::optional(seats.front()));
    }
}

}  // namespace rerun::online::session

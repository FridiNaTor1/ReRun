#include "online/session/stream.h"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <utility>

#include "match/match.h"

namespace rerun::online::session {
namespace {

using Hand = match::PlayerInput;
constexpr std::array axes = {&Hand::thrust, &Hand::turn, &Hand::pitch, &Hand::reverse, &Hand::cameraX, &Hand::cameraY};
constexpr uint16_t kButtons = Hand::kTriggers | Hand::kCalls | Hand::kStunts;
static_assert(kWindow <= UINT8_MAX && match::kMaxPlayers <= UINT8_MAX);

size_t checked(size_t players) {
    if (!players || players > match::kMaxPlayers) throw std::invalid_argument("player count");
    return players;
}

bool valid(const Hand& hand) {
    if (hand.buttons & ~kButtons) return false;
    for (auto axis : axes)
        if (hand.*axis < -Hand::kFull) return false;
    return true;
}

bool valid(std::span<const Event> events, size_t players) {
    if (events.size() > players + 1) return false;
    std::array<bool, match::kMaxPlayers + 1> seen{};
    for (const Event event : events) {
        if (event.kind > Event::Vote || event.player >= players) return false;
        const size_t index = event.kind == Event::EndOpening ? players : event.player;
        if (seen[index]) return false;
        seen[index] = true;
    }
    return true;
}

// The six axes, then the low and high bytes of the buttons. A set bit
// replaces a field, so a packet can be checked before its base arrives.
void writeHand(std::vector<uint8_t>& out, const Hand& hand, const Hand& before) {
    const size_t mask = out.size();
    out.push_back(0);
    for (size_t i = 0; i < axes.size(); ++i) {
        const auto field = axes[i];
        if (hand.*field == before.*field) continue;
        out[mask] |= 1u << i;
        const auto value = static_cast<uint16_t>(hand.*field);
        out.push_back(static_cast<uint8_t>(value));
        out.push_back(static_cast<uint8_t>(value >> 8));
    }
    for (size_t i = 0; i < 2; ++i) {
        if (!((hand.buttons ^ before.buttons) & (0xffu << (8 * i)))) continue;
        out[mask] |= 0x40u << i;
        out.push_back(static_cast<uint8_t>(hand.buttons >> (8 * i)));
    }
}

Line read(Bytes packet, size_t players, const Line* previous) {
    ByteReader in(packet);
    Line line;
    line.step = in.u32();
    line.hands.resize(players);
    line.taken.resize(players);
    for (size_t p = 0; p < players; ++p) {
        Hand& hand = line.hands[p];
        if (previous) hand = previous->hands[p];
        const uint8_t mask = in.u8();
        for (size_t i = 0; i < axes.size(); ++i)
            if (mask & (1u << i)) hand.*axes[i] = in.i16();
        if (mask & 0x40) hand.buttons = (hand.buttons & 0xff00) | in.u8();
        if (mask & 0x80) hand.buttons = (hand.buttons & 0xff) | (in.u8() << 8);
        if (!valid(hand)) throw FormatError("invalid hand");
        line.taken[p] = 1;
    }
    // Normally one new sample per player. Name only the exceptions.
    const size_t exceptions = in.u8();
    if (exceptions > players) throw FormatError("too many sample counts");
    for (size_t i = 0; i < exceptions; ++i) {
        const uint8_t p = in.u8(), n = in.u8();
        if (p >= players || line.taken[p] != 1 || n == 1 || n > kWindow) throw FormatError("invalid sample count");
        line.taken[p] = n;
    }
    if (previous)
        for (size_t p = 0; p < players; ++p) line.taken[p] += previous->taken[p];
    const size_t count = in.u8();
    if (count > players + 1) throw FormatError("too many events");
    for (size_t i = 0; i < count; ++i) line.events.push_back({static_cast<Event::Kind>(in.u8()), in.u8()});
    if (in.left() || !valid(line.events, players)) throw FormatError("invalid events");
    return line;
}

}  // namespace

HostStream::HostStream(size_t players) : cushions_(checked(players)), waiting_(players), away_(players) {
    last_.hands.resize(players);
    last_.taken.resize(players);
}

void HostStream::resume(std::span<const Line> lines) {
    if (step_) throw std::logic_error("host already running");
    if (lines.empty()) return;
    if (lines.back().hands.size() != waiting_.size() || lines.back().step + 1 != lines.size())
        throw std::invalid_argument("invalid stream at handover");
    for (const auto& line : lines)
        for (const auto event : line.events)
            if (event.drives()) away_.at(event.player) = event.kind != Event::Return;
    last_ = lines.back();
    step_ = last_.step + 1;
}

bool HostStream::sample(size_t player, uint32_t number, Hand input) {
    return sample({&player, 1}, number, {&input, 1});
}

bool HostStream::sample(std::span<const size_t> seats, uint32_t number, std::span<const Hand> inputs) {
    if (seats.size() != inputs.size()) return false;
    std::array<bool, match::kMaxPlayers> seen{};
    for (size_t i = 0; i < seats.size(); ++i) {
        const size_t p = seats[i];
        Hand hand = inputs[i];
        hand.release(Hand::kSkip);
        if (p >= waiting_.size() || seen[p] || away_[p] || !valid(hand)) return false;
        seen[p] = true;
        if (number < last_.taken[p]) continue;
        if (number - last_.taken[p] >= kWindow) return false;
        const auto at = waiting_[p].find(number);
        if (at != waiting_[p].end() && at->second != hand) return false;
    }
    for (size_t i = 0; i < seats.size(); ++i) {
        const size_t p = seats[i];
        if (number < last_.taken[p]) continue;
        Hand hand = inputs[i];
        hand.release(Hand::kSkip);
        waiting_[p].try_emplace(number, hand);
    }
    return true;
}

uint32_t HostStream::left(size_t player, uint32_t ready) {
    Cushion& c = cushions_[player];
    if (!ready) {
        if (last_.taken[player]) ++c.missed;  // before the first one nothing is late
        // Each sample is sent three times. With more behind the gap the line was dead, and what was lost comes back bit by bit
        if (waiting_[player].size() > kMostWaiting) c.missed = kMostWaiting + 1;
        return 0;
    }
    // A longer gap is a halt. No cushion would have helped, and what waits now is too old
    if (const uint32_t missed = std::exchange(c.missed, 0); missed && missed <= kMostWaiting)
        c = {std::min(c.size + missed, c.most), c.most};
    c.size = std::min(c.size, c.most);
    const uint32_t stay = std::min(c.size, ready - 1);
    c.least = std::min(c.least, stay);
    if (++c.since < kCalm) return stay;
    if (c.least) --c.size;
    c.least = kWindow, c.since = 0;
    return std::min(c.size, ready - 1);
}

Line HostStream::next(std::span<const Event> events) {
    if (!valid(events, waiting_.size())) throw std::invalid_argument("invalid events");
    last_.step = step_++;
    last_.events.assign(events.begin(), events.end());
    for (const auto event : events) {
        if (!event.drives()) continue;
        away_[event.player] = event.kind != Event::Return;
        waiting_[event.player].clear();
        cushions_[event.player] = {};
        last_.hands[event.player] = {};
    }
    for (size_t p = 0; p < waiting_.size(); ++p) {
        auto& samples = waiting_[p];
        Hand& hand = last_.hands[p];
        uint32_t& taken = last_.taken[p];
        uint16_t changed = 0;
        uint32_t ready = 0;
        for (auto at = samples.begin(); at != samples.end() && at->first == taken + ready; ++at) ++ready;
        for (const uint32_t stay = left(p, ready); ready > stay; --ready) {
            const Hand& next = samples.begin()->second;
            const uint16_t edges = hand.buttons ^ next.buttons;
            // Consume late axes together, but never two edges of the same
            // button. A tap between lines gets both a press and a release.
            if (changed & edges) break;
            changed |= edges;
            hand = next;
            ++taken;
            samples.erase(samples.begin());
        }
    }
    return last_;
}

std::vector<uint8_t> encode(const Line& line, const Line* previous) {
    const size_t players = checked(line.hands.size());
    if (line.taken.size() != players || !valid(line.events, players) ||
        (previous ? previous->hands.size() != players || previous->taken.size() != players || previous->step + 1 != line.step : line.step != 0))
        throw std::invalid_argument("invalid stream base");
    std::vector<uint8_t> out;
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(line.step >> (8 * i)));
    for (size_t p = 0; p < players; ++p) {
        if (!valid(line.hands[p])) throw std::invalid_argument("invalid hand");
        writeHand(out, line.hands[p], previous ? previous->hands[p] : Hand{});
    }
    const size_t count = out.size();
    out.push_back(0);
    for (size_t p = 0; p < players; ++p) {
        const uint32_t delta = line.taken[p] - (previous ? previous->taken[p] : 0);
        if (delta == 1) continue;
        if (delta > kWindow) throw std::invalid_argument("invalid sample count");
        ++out[count];
        out.push_back(static_cast<uint8_t>(p));
        out.push_back(static_cast<uint8_t>(delta));
    }
    out.push_back(static_cast<uint8_t>(line.events.size()));
    for (const Event event : line.events) {
        out.push_back(event.kind);
        out.push_back(event.player);
    }
    return out;
}

GuestStream::GuestStream(size_t players) : players_(checked(players)) {}

bool GuestStream::receive(Bytes packet) {
    if (packet.size() < 4) return false;
    const uint32_t step = le32(packet.data());
    if (step < certain()) return true;
    if (step - certain() >= kWindow) return false;
    if (auto it = waiting_.find(step); it != waiting_.end()) return std::ranges::equal(it->second, packet);
    try {
        Line decoded = read(packet, players_, lines_.empty() || step != certain() ? nullptr : &lines_.back());
        if (step != certain()) {
            waiting_.emplace(step, std::vector<uint8_t>(packet.begin(), packet.end()));
            return true;
        }
        lines_.push_back(std::move(decoded));
        while (!waiting_.empty() && waiting_.begin()->first == certain()) {
            lines_.push_back(read(waiting_.begin()->second, players_, &lines_.back()));
            waiting_.erase(waiting_.begin());
        }
        return true;
    } catch (const FormatError&) {
        return false;
    }
}

}  // namespace rerun::online::session

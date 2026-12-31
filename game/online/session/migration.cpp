#include "online/session/session.h"

#include <algorithm>
#include <ranges>

#include "online/session/wire.h"

namespace rerun::online::session {
using namespace wire;
namespace {

constexpr uint64_t kLongestHandover = 10000;  // milliseconds: who has more steps but does not send them holds nobody up for longer

Packet handover(Kind kind, uint64_t revision, Peer former, Peer host) {
    auto packet = header(kind, revision);
    put(packet, former, 4);
    put(packet, host, 4);
    return packet;
}

}  // namespace

bool Session::changeHost(Peer successor) {
    if (!running() || migrating_ || host_ == link_.self() || successor == host_) return false;
    const auto next = peers_.find(successor);
    if (next == peers_.end() || next->second.seats.empty() || (successor == link_.self() && catching_ && !awake_)) return false;
    if (successor == link_.self()) catching_ = false;  // it only stood still and goes on from where it is
    former_ = host_;
    host_ = successor;
    migrating_ = true;
    waitingMs_ = nextNews_ = 0;
    heads_.clear();
    // Anything beyond the first gap was never certain here. A packet
    // chosen by the old host must not replace a choice made by the new one.
    guestStream_.discardGaps();
    timeline_.ahead(0);
    predicted_ = 0;
    shown_.reset(), tempo_ = 1;
    clock_ = 0;
    updates_.clear();
    hashes_ = 0;
    retryFrom_ = 0;
    replay_.reset();
    return true;
}

bool Session::migrationMessage(const Message& message) {
    if (!migrating_ && host_ == link_.self()) return lateHead(message);
    if (!migrating_ || message.from == link_.self() || message.from == former_ || !peers_.contains(message.from)) return false;
    try {
        ByteReader in(message.bytes);
        const auto kind = in.u8();
        if (number(in) != revision_ || in.u32() != former_ || in.u32() != host_) return false;
        if (host_ == link_.self()) {
            if (kind == Head && !message.reliable) {
                const auto count = in.u32();
                const auto edition = in.u8();
                const bool following = in.u8() != 0;
                if (in.left()) return false;
                if (uint64_t(count) > uint64_t(guestStream_.certain()) + kWindow) {
                    lost_ = true;  // stood still while the others went on
                    return false;
                }
                peers_.at(message.from).following = following || edition != edition_ || following_;
                heads_[message.from] = count;
                return true;
            }
            if (kind != Tail || !message.reliable || !heads_.contains(message.from)) return false;
            const auto end = heads_.at(message.from);
            while (in.left()) {
                const auto delta = in.bytes(in.u16());
                if (delta.size() < 4 || le32(delta.data()) >= end || !guestStream_.receive(delta)) return false;
            }
            return true;
        }
        if (message.from != host_) return false;
        if (kind == Continue && message.reliable && !in.left()) {
            migrating_ = false;
            return true;
        }
        if (kind != Need) return false;
        const auto first = in.u32();
        if (in.left() || first >= guestStream_.certain() || guestStream_.certain() - first > kWindow) return false;
        auto packet = handover(Tail, revision_, former_, host_);
        const auto& lines = guestStream_.lines();
        for (size_t i = first; i < lines.size(); ++i) {
            const auto delta = encode(lines[i], i ? &lines[i - 1] : nullptr);
            if (packet.size() + 2 + delta.size() > Link::kReliable) break;
            put(packet, delta.size(), 2);
            packet.insert(packet.end(), delta.begin(), delta.end());
        }
        return link_.send(host_, packet, true);
    } catch (const FormatError&) {
        return false;
    }
}

// One who stood still while the host changed, and hears of it only when this one has long gone on
bool Session::lateHead(const Message& message) {
    const auto it = peers_.find(message.from);
    if (it == peers_.end() || message.reliable || message.from == host_ || message.from == former_) return false;
    Member& peer = it->second;
    if (!peer.away || peer.invited || peer.gone) return false;
    try {
        ByteReader in(message.bytes);
        if (in.u8() != Head || number(in) != revision_ || in.u32() != former_ || in.u32() != host_) return false;
        const auto count = in.u32();
        const auto edition = in.u8();
        const bool following = in.u8() != 0;
        if (in.left() || count > timeline_.steps()) return false;
        peer.following = following || edition != edition_ || following_;
        peer.ready = peer.continuing = true;
        wake(peer, count);
        return true;
    } catch (const FormatError&) {
        return false;
    }
}

void Session::migrate(uint32_t elapsedMs) {
    waitingMs_ += elapsedMs;
    if (waitingMs_ < nextNews_) return;
    nextNews_ = waitingMs_ + 100;
    if (link_.self() != host_) {
        auto packet = handover(Head, revision_, former_, host_);
        put(packet, guestStream_.certain(), 4);
        packet.push_back(edition_);
        packet.push_back(following_);
        link_.send(host_, packet, false);
        return;
    }
    const auto best = std::ranges::max_element(heads_, {}, [](const auto& item) { return item.second; });
    if (waitingMs_ < kLongestHandover && best != heads_.end() && best->second > guestStream_.certain()) {
        if (waitingMs_ >= 3000 && link_.state(best->first) != State::Connected) {
            heads_.erase(best);
            return;
        }
        auto packet = handover(Need, revision_, former_, host_);
        put(packet, guestStream_.certain(), 4);
        link_.send(best->first, packet, false);
        return;
    }
    if (waitingMs_ < 2000) return;
    // Keep the old host in the roster until its departure is written
    // into the first new step, like any other seat.
    promote();
}

void Session::promote() {
    following_ = false;
    const auto& lines = guestStream_.lines();
    apply(std::span(lines).subspan(timeline_.steps()), false);
    hostStream_.resume(lines);
    packets_.reserve(lines.size());
    for (size_t i = 0; i < lines.size(); ++i) {
        auto packet = header(Step, revision_);
        const auto delta = encode(lines[i], i ? &lines[i - 1] : nullptr);
        packet.insert(packet.end(), delta.begin(), delta.end());
        packets_.push_back(std::move(packet));
    }
    // The new host's presses can still be in flight to the old host. When that was silent for long the queue is full: a second of
    // it is enough. If the computer has got the car meanwhile, tick() takes it back and none of them count.
    const auto& own = peers_.at(host_);
    const auto [oldest, newest] = std::ranges::minmax(own.seats | std::views::transform([&](size_t seat) { return timeline_.local_[seat].first; }));
    sent_ = own.away ? oldest : std::min(sent_, newest + kStepsPerSecond);
    for (size_t seat : own.seats) {
        auto& local = timeline_.local_[seat];
        while (!local.hands.empty() && local.first + local.hands.size() > sent_) local.hands.pop_front();
        uint32_t sample = local.first;
        for (const auto hand : local.hands) hostStream_.sample(seat, sample++, hand);
    }
    samples_.clear();
    playing_ = 0;
    for (auto& [id, peer] : peers_) {
        if (peer.away) {
            // One who stood still, but has answered this host
            if (const auto head = heads_.find(id); id != host_ && id != former_ && head != heads_.end()) {
                wake(peer, std::min(head->second, timeline_.steps()));
                peer.ready = peer.continuing = true;
            }
            continue;
        }
        playing_ += peer.seats.size();
        peer.lastProgress = timeline_.steps();
        if (id == host_) continue;
        if (id == former_) {
            peer.leaving = true;
            continue;
        }
        peer.ack = std::min(heads_[id], timeline_.steps());
        peer.ready = true;
        peer.continuing = true;
    }
    migrating_ = false;
}

}  // namespace rerun::online::session

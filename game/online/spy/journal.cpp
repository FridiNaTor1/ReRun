#include "online/spy/journal.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>

#include "online/session/timeline.h"

namespace rerun::online::spy {
namespace {
constexpr double kEach = 30;    // seconds between two lines of a match
constexpr double kHalt = 0.15;  // so long without another step is a halt

double seconds(Journal::Time from, Journal::Time to) { return std::chrono::duration<double>(to - from).count(); }

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
std::string text(const char* format, ...) {
    char out[400];
    va_list args;
    va_start(args, format);
    std::vsnprintf(out, sizeof out, format, args);
    va_end(args);
    return out;
}
}  // namespace

int Journal::number(Peer peer) {
    Machine& machine = machines_[peer];
    if (!machine.number) machine.number = static_cast<int>(machines_.size());
    return machine.number;
}

void Journal::ways(const PageState& state, const std::map<Peer, Way>& ways) {
    for (auto& [peer, machine] : machines_)
        if (!ways.contains(peer)) machine.last = {}, machine.told = false;
    for (const auto& [peer, way] : ways) {
        if (std::ranges::find(state.room.members, peer, &lobby::Member::peer) == state.room.members.end()) continue;
        const int n = number(peer);
        Machine& machine = machines_[peer];
        if (way.asked < machine.last.asked) machine.askedBefore = machine.lostBefore = 0;  // another connection
        if (way.state != machine.last.state && way.state != State::Connected && machine.last.state == State::Connected) say_(text("nothing is heard from machine %d any more", n)), machine.told = false;
        else if (way.ms && (!machine.told || way.direct != machine.last.direct)) {
            say_(text("machine %d: %s, delay %u ms", n, way.direct ? "direct" : "over the relay", way.ms));
            machine.told = true;
        }
        if (way.ms) {
            machine.least = machine.least ? std::min(machine.least, way.ms) : way.ms;
            machine.most = std::max(machine.most, way.ms);
        }
        machine.last = way;
    }
}

// How it went since the last line
void Journal::line(Time now) {
    Course& course = *course_;
    std::string out = text("%.0f s of the match:", seconds(course.from, now));
    for (auto& [peer, m] : machines_) {
        if (m.last.state != State::Connected || !m.most) continue;
        const uint32_t asked = m.last.asked - m.askedBefore, lost = m.last.lost - m.lostBefore;
        out += text(" machine %d %s %u ms (%u to %u), lost %u of %u;", m.number, m.last.direct ? "direct" : "relay", m.last.ms, m.least, m.most, lost, asked);
        m.askedBefore = m.last.asked, m.lostBefore = m.last.lost, m.least = m.most = 0;
    }
    out += text(" halts %u", course.halts);
    if (course.halts) out += text(" (the longest %.2f s)", course.longest);
    out += text(", corrected steps %u, repairs %u", course.corrections, course.repairs);
    say_(out);
    course.line = now, course.halts = course.corrections = course.repairs = 0, course.longest = 0;
}

void Journal::end(const char* how, Time now) {
    if (!course_) return;
    if (course_->over) return course_.reset();
    line(now);
    say_(text("the match %s after %.0f s, at step %u", how, seconds(course_->from, now), course_->shown));
    course_.reset();
}

void Journal::look(const PageState& state, const std::map<Peer, Way>& all, const std::optional<Match>& match, Time now) {
    if (!phase_) machines_.clear(), host_ = 0, present_ = 0, migrating_ = false;
    for (const auto& member : state.room.members) number(member.peer);
    const bool inside = state.phase != Phase::Joining && state.phase != Phase::Failed;
    if (state.phase == Phase::Failed && phase_ != state.phase)
        say_("not let in: " + (state.refusal ? std::string(lobby::reason(*state.refusal)) : state.error));
    if (inside) {
        const size_t present = state.room.members.size();
        const auto line = [&](const char* what) { return text("%s, %zu players on %zu machines, content %s", what, state.room.players(), present, state.room.settings.content.c_str()); };
        if (!host_) say_(line(state.hosting() ? "a room of our own" : "in a room as guest"));
        else if (host_ != state.host) say_(state.hosting() ? "the host is gone, this machine is the host now" : text("the host is gone, machine %d is the host now", number(state.host)));
        if (host_ && present != present_) say_(line(present > present_ ? "somebody came" : "somebody left"));
        host_ = state.host, present_ = present;
        if (state.migrating != std::exchange(migrating_, state.migrating)) say_(state.migrating ? "the match waits for its next host" : "the match goes on");
    }
    ways(state, all);

    if (!match) end("was left", now);
    else {
        if (course_ && course_->over && !match->over) course_.reset();  // the next level of a tournament
        if (!course_) {
            course_ = Course{.from = now, .line = now, .moved = now, .corrected = match->health.corrected};
            say_(text("a match in %s, %zu players%s%s", state.setup.level.c_str(), state.setup.players.size(), state.hosting() ? "" : state.following ? ", other data than the host's" : "",
                      state.phase == Phase::Watching ? ", watching" : ""));
        }
        Course& course = *course_;
        if (match->health.catchingUp != std::exchange(course.catching, match->health.catchingUp)) say_(match->health.catchingUp ? "this machine is behind and catches up" : "it has caught up");
        if (match->health.repairing && !std::exchange(course.repairing, match->health.repairing)) course.repairs++, say_("the match differs from the host's and is worked out again");
        course.repairing = match->health.repairing;
        if (std::exchange(course.corrected, match->health.corrected) != match->health.corrected) course.corrections++;
        if (match->shown != course.shown || match->over) {
            const double still = seconds(course.moved, now);
            if (std::exchange(course.moves, true) && still >= kHalt && !match->over) course.halts++, course.longest = std::max(course.longest, still);
            course.shown = std::max(course.shown, match->shown), course.moved = now;
        }
        if (match->over && !std::exchange(course.over, true)) line(now), say_(text("the match was over after %.0f s, at step %u", seconds(course.from, now), course.shown));
        else if (!course.over && seconds(course.line, now) >= kEach) line(now);
    }
    phase_ = state.phase;
}

void Journal::left(const std::string& why, Time now) {
    end("was left", now);
    if (phase_ && host_) say_(why.empty() ? "out of the room" : "out of the room: " + why);
    else if (!why.empty()) say_("the connection ended: " + why);
    phase_.reset();
}

}  // namespace rerun::online::spy

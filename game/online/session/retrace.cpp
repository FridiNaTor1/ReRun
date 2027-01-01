#include "online/session/retrace.h"

#include <algorithm>

#include "online/session/authority.h"
#include "world/world.h"

namespace rerun::online::session {

Retrace::Retrace(const LevelData& level, const match::Replay& replay)
    : replay_(replay), memory_(std::make_unique<world::Memory>(level, replay.match.setup, !replay.corrections.empty())), last_(replay.match.setup.players.size()) {
    memory_->quiet();
}

void Retrace::step(Effects* effects) {
    if (done()) return;
    const match::Recording& match = replay_.match;
    for (; halt_ < match.halts.size() && match.halts[halt_].at <= steps_; halt_++) memory_->halted(match.halts[halt_].steps);
    const auto hands = match.step(steps_);
    last_.assign(hands.begin(), hands.end());
    memory_->step(last_, match.drivers(steps_));
    steps_++;
    if (effects) effects->take(memory_->world(), steps_, true);
    memory_->quiet();
    correct(false);
    constexpr uint32_t kEach = match::Recording::kStepsPerHash;
    if (const uint32_t second = steps_ / kEach; steps_ % kEach == 0 && !strayed_ && second <= match.hashes.size() && memory_->world().hash() != match.hashes[second - 1]) strayed_ = second;
    correct(true);
}

// As Timeline::commit() has done it: before the hash of this step, or, when it came late, after it
void Retrace::correct(bool late) {
    const auto& all = replay_.corrections;
    for (; correction_ < all.size() && all[correction_].steps <= steps_ && (late || !all[correction_].late); correction_++) {
        if (all[correction_].state.empty()) {
            memory_->correct([](world::World& game) { game.result.over = false; });
            continue;
        }
        ByteReader in(all[correction_].state);
        const Authority state = Authority::read(in);
        memory_->correct([&](world::World& game) { state.apply(game, memory_->actors()); });
    }
}

void Retrace::celebrate(world::Picture& picture, bool atTable, Effects* effects) {
    if (!over()) return;
    for (match::PlayerInput& hand : last_) hand.release(match::PlayerInput::kSkip);
    memory_->step(last_);
    if (effects) effects->take(memory_->world(), steps_, true);
    memory_->quiet();
    memory_->see(picture);
    if (!ending_) ending_ = std::make_unique<world::Ending>(memory_->world());
    ending_->step(picture, atTable);
}

void Retrace::back(size_t slot, uint32_t steps) {
    ending_.reset();  // it refers to what is in the memory
    memory_->back(slot);
    steps_ = steps;
    const auto& halts = replay_.match.halts;
    halt_ = static_cast<size_t>(std::ranges::lower_bound(halts, steps, {}, &match::Recording::Halt::at) - halts.begin());
    const auto& all = replay_.corrections;
    correction_ = static_cast<size_t>(std::ranges::upper_bound(all, steps, {}, &match::Correction::steps) - all.begin());
    const auto hands = steps ? replay_.match.step(steps - 1) : std::span<const match::PlayerInput>{};
    if (steps) last_.assign(hands.begin(), hands.end());
}

}  // namespace rerun::online::session

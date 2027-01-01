#include "online/session/timeline.h"

#include <algorithm>
#include <stdexcept>

#include "world/world.h"

namespace rerun::online::session {
namespace {

const match::MatchSetup& checked(const match::MatchSetup& setup) {
    if (setup.viewsOnScreen != 1 || setup.demo) throw std::invalid_argument("invalid online setup");
    return setup;
}

}  // namespace

Timeline::Timeline(const LevelData& data, const match::MatchSetup& setup)
    : memory_(std::make_unique<world::Memory>(data, checked(setup), true)), local_(setup.players.size()), last_(setup.players.size()) {
    recording_.setup = setup;
    memory_->quiet();
    keep();
}

uint32_t Timeline::press(size_t player, match::PlayerInput input) {
    Local& local = local_.at(player);
    input.release(match::PlayerInput::kSkip);
    const auto number = local.first + static_cast<uint32_t>(local.hands.size());
    local.hands.push_back(input);
    return number;
}

void Timeline::keep() {
    result_ = memory_->world().result;
    ending_.reset();
    memory_->see(certain_);
    memory_->keep();
}

void Timeline::celebrate(std::optional<size_t> player) {
    restore();
    if (!result_.over) return;
    memory_->step(last_);
    if (shown_) memory_->correct([&](world::World& world) { world::Ending::standAgain(world, *shown_); });
    memory_->see(certain_);
    if (!ending_) ending_ = std::make_unique<world::Ending>(memory_->world(), player);
    if (shown_) ending_->showOf(*shown_);
    ending_->step(certain_, atTable_);
    effects_.advanced = true;
}

void Timeline::restore() {
    aside_ = false;
    if (!predicted_) return;
    memory_->back();
    predicted_ = false;
}

// The second world used the same confirmed lines. Keep local samples,
// sound history and any outputs already collected in this frame.
void Timeline::correct(Timeline& replay) {
    if (replay.steps() != steps() || replay.predicted_) throw std::logic_error("replay has not reached the match");
    memory_.swap(replay.memory_);
    last_ = std::move(replay.last_);
    recording_ = std::move(replay.recording_);
    corrections_ = std::move(replay.corrections_);
    repairs_++;
    result_ = std::move(replay.result_);
    certain_ = std::move(replay.certain_);
    predicted_ = aside_ = false;
}

void Timeline::beginFrame() {
    effects_.clear();
    deeds_.clear();
    (aside_ ? ahead_ : certain_).stand();
}

void Timeline::certain(std::span<const Line> lines, bool silent) { commit(lines, silent, nullptr, nullptr); }

void Timeline::commit(std::span<const Line> lines, bool silent, std::map<uint32_t, Authority>* updates, uint32_t* through) {
    restore();
    if (lines.empty() || result_.over) return;
    const auto& world = memory_->world();
    for (const Line& line : lines) {
        if (line.step != steps() || line.hands.size() != last_.size() || line.taken.size() != last_.size())
            throw std::invalid_argument("missing step or player");
        last_ = line.hands;
        using Change = match::DriverChange;
        for (const Event event : line.events) {
            if (event.kind == Event::EndOpening) {
                last_.at(event.player).buttons |= match::PlayerInput::kSkip;
                continue;
            }
            if (!event.drives()) continue;
            const auto driver = event.kind == Event::Leave ? Change::Gone : event.kind == Event::Computer ? Change::Computer : Change::Player;
            recording_.changes.push_back({line.step, event.player, driver});
        }
        memory_->step(last_, recording_.drivers(line.step));
        recording_.add(last_);
        if (!silent) {
            effects_.take(world, steps(), true);
            deeds_.insert(deeds_.end(), world.deeds.begin(), world.deeds.end());
        }
        memory_->quiet();
        if (updates) {
            // A state belongs to the end of its own certain step, before its
            // hash and checkpoint. Never fold a prediction into a correction.
            if (auto state = updates->extract(steps())) {
                memory_->correct([&](world::World& game) { state.mapped().apply(game, memory_->actors()); });
                corrections_.push_back({steps(), false, std::move(state.mapped().bytes)});
                *through = steps();
            } else if (world.result.over) {
                // Wait for the host's reliable final state.
                memory_->correct([](world::World& game) { game.result.over = false; });
                corrections_.push_back({steps(), false, {}});
            }
        }
        if (steps() % match::Recording::kStepsPerHash == 0) recording_.hashes.push_back(world.hash());
        for (size_t p = 0; p < local_.size(); ++p) {
            Local& local = local_[p];
            const auto count = line.taken[p];
            if (count < local.first) throw std::invalid_argument("sample count went backwards");
            const size_t used = std::min<size_t>(count - local.first, local.hands.size());
            for (size_t i = 0; i < used; ++i) local.hands.pop_front();
            local.first = count;
            last_[p].release(match::PlayerInput::kSkip);
        }
        if (world.result.over) break;
    }
    keep();
}

void Timeline::late(const Authority& state) {
    restore();
    memory_->correct([&](world::World& game) { state.apply(game, memory_->actors()); });
    corrections_.push_back({steps(), true, state.bytes});
    keep();
}

void Timeline::ahead(uint32_t steps) {
    restore();
    if (result_.over) return;
    aside_ = true;
    if (!steps) {
        ahead_ = certain_;
        return;
    }
    effects_.replay();
    predicted_ = true;
    auto hands = last_;
    for (uint32_t i = 0; i < steps; ++i) {
        for (size_t p = 0; p < local_.size(); ++p)
            if (i < local_[p].hands.size()) hands[p] = local_[p].hands[i];
        memory_->step(hands);
        effects_.take(memory_->world(), this->steps() + i + 1, false);
        memory_->quiet();
        if (memory_->world().result.over) break;
    }
    memory_->see(ahead_);
    ahead_.ranking = certain_.ranking;
    ahead_.decided = certain_.decided;
    ahead_.end = certain_.end;
    ahead_.wrecks = certain_.wrecks;
    ahead_.flags = certain_.flags;
    for (auto& car : ahead_.cars) {
        const auto it = std::ranges::find(certain_.cars, car.identity, &world::SeenCar::identity);
        car.flags = it == certain_.cars.end() ? 0 : it->flags;
    }
}

}  // namespace rerun::online::session

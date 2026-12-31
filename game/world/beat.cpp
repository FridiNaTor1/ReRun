#include "world/beat.h"

#include <cmath>

#include "physics/number.h"
#include "world/state_hash.h"

namespace rerun::world {

void Beat::start(const BeatMarks& marks, double seconds, std::string_view name, uint32_t step) {
    wanted_ = {&marks, seconds, name};
    if (!now_.marks) begin(wanted_, step);
}

void Beat::begin(const Piece& piece, uint32_t step) {
    now_ = piece;
    start_ = step;
    next_ = 0;
}

void Beat::endPiece(uint32_t step) { begin(wanted_, step); }

void Beat::stop() { now_ = wanted_ = {}; }

// HD 0x2d7448, PS2 0x2544b0. The counter carries on across changes
// of piece. The half-beat pulse lasts one step, unlike the four-step
// window used by the walkers.
void Beat::laterBeat(float count) {
    const float ahead = count + 0.35f;
    const auto whole = static_cast<int32_t>(std::floor(ahead));
    const auto half = static_cast<int32_t>(std::floor(ahead + 0.5f));
    if (whole != whole_) {
        odd_ = !odd_;
        pulse_ = 4;
    } else if (pulse_) --pulse_;
    offbeat_ = half != half_;
    whole_ = whole;
    half_ = half;
}

void Beat::step(uint32_t step, bool later) {
    if (heard_) {
        count_ = heard_->count, strength_ = heard_->strength, perSecond_ = heard_->perSecond;
        struck_ = heard_->struck, playing_ = heard_->playing;
        laterBeat(count_);
        heard_.reset();
        return;
    }
    const auto whole = [&] { return physics::toNearest(static_cast<double>(count_) + 0.125 - 0.5); };
    const int32_t before = whole();
    count_ = 0;
    strength_ = 0;
    perSecond_ = 2.5f;
    playing_ = false;
    if (now_.marks && !now_.marks->marks.empty()) {
        if (now_.seconds > 0 && (step - start_) / 30.0 >= now_.seconds) begin(wanted_, step);
        const float now = static_cast<float>((step - start_) / 30.0);
        const auto& marks = now_.marks->marks;
        perSecond_ = now_.marks->beatsPerSecond;
        while (next_ < marks.size() && marks[next_].time < now) next_++;
        const float from = next_ ? marks[next_ - 1].strength : 0.0f;
        if (next_ < marks.size()) {
            const double since = next_ ? marks[next_ - 1].time : -16.0f;
            double part = (now - since) / (marks[next_].time - since);
            if (part < -1.0) part = -1.0;
            strength_ = static_cast<float>((static_cast<double>(marks[next_].strength) - from) * part + from);
            count_ = static_cast<float>(static_cast<double>(next_) + part - 1.0);
        } else {
            count_ = static_cast<float>(next_);
        }
        playing_ = true;
    }
    if (later && (!playing_ || next_ >= now_.marks->marks.size())) {  // HD 0x2d71b8
        const double since = playing_ ? now_.marks->marks.back().time : 0.0;
        count_ += static_cast<float>(((step - start_) / 30.0 - since) * perSecond_);
        strength_ = 0.0625f;
        playing_ = false;
    }
    strength_ *= loudness_;
    struck_ = whole() != before;
    laterBeat(playing_ || later ? count_ : static_cast<float>((step - start_) / 12.0));
}

void Beat::state(StateHash& h, bool overdrive) const {
    h.add(start_);
    h.add(wanted_.marks != now_.marks);
    h.add(count_);
    h.add(strength_);
    h.add(playing_);
    if (overdrive) h.add(whole_), h.add(half_), h.add(odd_), h.add(offbeat_), h.add(pulse_);
}

}  // namespace rerun::world

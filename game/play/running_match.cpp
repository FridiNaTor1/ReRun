#include "play/running_match.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "data/disc.h"
#include "platform/log.h"
#include "platform/this_thread.h"
#include "sim_rate.h"
#include "world/camera.h"
#include "world/opening.h"
#include "world/ending.h"
#include "world/world.h"

namespace rerun::play {

struct RunningMatch::Seen {
    world::Picture picture;
    std::vector<world::Heard> heard;
    std::vector<world::Spoken> spoken;
    std::vector<world::Shaken> shaken;
    std::vector<match::Deed> deeds;
    match::MatchResult result;
    double worked = 0;
    uint32_t steps = 0;
    std::optional<uint32_t> strayed;
};

// The players' views beside the simulation's
struct RunningMatch::Sides {
    struct One {
        match::CarView wanted = match::CarView::Usual;
        std::optional<world::Camera::Side> side;    // near, far or on the way back
    };
    std::vector<One> of;

    void step(const world::World& world, size_t player, world::Camera& camera, const world::Camera::Ray& ray) {
        if (player >= of.size()) return;
        One& one = of[player];
        if (world.opening || world.setup.demo) {
            one.side.reset();
            return;
        }
        // With Xbox rules the middle view returns to the simulation's own camera, whose eye is another
        const bool usual = one.wanted == match::CarView::Usual;
        if (!usual && !one.side) one.side = camera.side();
        if (!one.side) return;
        const int view = static_cast<int>(one.wanted);
        const bool original = usual && !world.setup.rules.overdrive();
        if (original) one.side->ahead = camera.ahead, one.side->distance = camera.distance;
        else one.side->see(view);
        camera.stepBeside(*one.side, ray, original ? std::nullopt : std::optional(view));
    }
};

RunningMatch::RunningMatch(const LevelData& level, const match::MatchSetup& setup) {
    recording_.setup = setup;
    start(level);
}

RunningMatch::RunningMatch(const LevelData& level, match::Recording recording) : recording_(std::move(recording)), replays_(true) {
    length_ = recording_.steps;
    start(level);
}

RunningMatch::~RunningMatch() {
    if (!thread_.joinable()) return;
    while (phase_ == Phase::Works) phase_.wait(Phase::Works);
    phase_ = Phase::Ends;
    phase_.notify_all();
    thread_.join();
}

void RunningMatch::start(const LevelData& level) {
    if (const char* wrong = match::problem(recording_.setup, level.characters.size())) throw FormatError(std::string("no match can be made: ") + wrong);
    world_ = std::make_unique<world::World>(level);
    world_->setup.rules = recording_.setup.rules;  // shared and instance fields can depend on the match rules
    world_->load(recording_.setup.level);
    world_->start(recording_.setup);
    world_->shaken.clear(), world_->deeds.clear();
    sides_ = std::make_unique<Sides>();
    sides_->of.resize(world_->players.size());
    world_->besideCamera = [this](size_t i, world::Camera& camera, const world::Camera::Ray& ray) { sides_->step(*world_, i, camera, ray); };
    now_ = std::make_unique<Seen>(), next_ = std::make_unique<Seen>();
    world_->see(next_->picture);
    take();
}

// What the step has left, over to the others' side
void RunningMatch::take() {
    next_->heard.assign(world_->heard.begin(), world_->heard.end());
    next_->spoken.assign(world_->spoken.begin(), world_->spoken.end());
    if (!replays_) next_->shaken.assign(world_->shaken.begin(), world_->shaken.end());
    next_->deeds.assign(world_->deeds.begin(), world_->deeds.end());
    next_->result = world_->result;
    next_->steps = steps_, next_->strayed = strayed_;
    std::swap(now_, next_);
}

void RunningMatch::settled() const {
    if (works_) throw std::logic_error("a step of the match is being worked out");
}

const world::Picture& RunningMatch::picture() const { return now_->picture; }
std::span<const world::Heard> RunningMatch::heard() const { return now_->heard; }
std::span<const world::Spoken> RunningMatch::spoken() const { return now_->spoken; }
const match::MatchResult& RunningMatch::result() const { return now_->result; }
uint32_t RunningMatch::steps() const { return now_->steps; }
double RunningMatch::worked() const { return now_->worked; }
std::optional<uint32_t> RunningMatch::strayed() const { return now_->strayed; }

std::span<const world::Shaken> RunningMatch::shaken() const { return now_->shaken; }
std::span<const match::Deed> RunningMatch::deeds() const { return now_->deeds; }

void RunningMatch::lookFrom(size_t player, match::CarView view) {
    settled();
    if (player < sides_->of.size()) sides_->of[player].wanted = view;
}

void RunningMatch::showSides() {
    if (world_->opening) return;
    world::Picture& picture = next_->picture;
    for (size_t i = 0; i < std::min(sides_->of.size(), picture.cameras.size()); i++) {
        Sides::One& one = sides_->of[i];
        if (!one.side) continue;
        const world::Camera& camera = *world_->cameras[i];
        const auto middle = camera.side();
        one.side->cameraWas = camera.place, one.side->speedWas = camera.speed, one.side->jumpsWas = camera.jumps, one.side->shockWas = middle.shock;
        if (one.wanted == match::CarView::Usual) {
            // Changing the distance alone can leave the two cameras
            // following different paths around an obstacle.
            auto& side = *one.side;
            const auto off = side.place.position - middle.place.position, faster = side.speed - middle.speed;
            if (physics::squared(off) < 1e-6 && physics::squared(faster) < 1e-4) {
                one.side.reset();
                continue;
            } else {
                const double t = std::min(1.0, world_->stepLength() / 0.25);
                side.place.position = between(side.place.position, t, middle.place.position);
                side.place.turn = between(side.place.turn, t, middle.place.turn);
                side.speed = between(side.speed, t, middle.speed);
                side.turning = between(side.turning, t, middle.turning);
                side.lookAt = between(side.lookAt, t, middle.lookAt);
                side.wanted = between(side.wanted, t, middle.wanted);
            }
        }
        const auto& view = *one.side;
        world::SeenCamera& seen = picture.cameras[i];
        seen.place = view.place, seen.before = view.before, seen.lookAt = view.lookAt, seen.jumps += view.cuts;
    }
}

void RunningMatch::halted(uint32_t steps) {
    settled();
    if (replays_ || !steps) return;
    world_->beat.goOn(steps);
    if (keeps_) recording_.halts.push_back({steps_, steps});
}

void RunningMatch::step(std::span<const match::PlayerInput> inputs) {
    settled();
    if (over()) return;
    work(inputs);
    take();
}

void RunningMatch::begin(std::span<const match::PlayerInput> inputs, bool here) {
    settled();
    if (over()) return;
    if (here) {
        work(inputs);
        works_ = true;
        phase_ = Phase::Done;
        return;
    }
    inputs_.assign(inputs.begin(), inputs.end());
    works_ = true;
    phase_ = Phase::Works;
    if (thread_.joinable()) phase_.notify_all();
    else thread_ = std::thread([this] { loop(); });
}

void RunningMatch::finish() {
    if (!works_) return;
    while (phase_ == Phase::Works) phase_.wait(Phase::Works);  // a sanitizer sees the load, but not into wait()
    works_ = false;
    phase_ = Phase::Rests;
    if (thrown_) std::rethrow_exception(std::exchange(thrown_, nullptr));
    take();
}

void RunningMatch::loop() {
    for (;;) {
        phase_.wait(Phase::Rests);
        phase_.wait(Phase::Done);
        const Phase phase = phase_;
        if (phase == Phase::Ends) return;
        if (phase != Phase::Works) continue;
        try {
            work(inputs_);
        } catch (...) {
            thrown_ = std::current_exception();
        }
        phase_ = Phase::Done;
        phase_.notify_all();
    }
}

void RunningMatch::work(std::span<const match::PlayerInput> inputs) {
    const struct Work {
        double before;
        double& seconds;
        ~Work() { seconds = Worked() - before; }
    } mine{Worked(), next_->worked};
    if (replays_) {
        inputs = recording_.step(steps_);
        for (; nextHalt_ < recording_.halts.size() && recording_.halts[nextHalt_].at == steps_; nextHalt_++) world_->beat.goOn(recording_.halts[nextHalt_].steps);
    }
    world_->quiet();
    world_->step(inputs, recording_.drivers(steps_));
    world_->see(next_->picture);
    showSides();
    if (world_->result.over) {
        if (!ending_) ending_ = std::make_unique<world::Ending>(*world_);
        ending_->step(next_->picture, atTable_);
    }
    steps_++;
    if (keeps_) recording_.add(inputs);
    if (steps_ % match::Recording::kStepsPerHash || (!keeps_ && !replays_)) return;
    const uint64_t hash = world_->hash();
    if (keeps_) recording_.hashes.push_back(hash);
    const uint32_t second = steps_ / match::Recording::kStepsPerHash;
    if (!replays_ || strayed_ || second > recording_.hashes.size() || hash == recording_.hashes[second - 1]) return;
    strayed_ = second;
    log::print("the recording goes another way in second %u", second);
}

}  // namespace rerun::play

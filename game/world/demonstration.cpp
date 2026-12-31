#include "world/demonstration.h"

#include <limits>

#include "funcs/figure.h"
#include "funcs/planner.h"
#include "world/state_hash.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

constexpr uint8_t kCar = 6;
constexpr float kStay = 8, kFace = 2;        // seconds with one car, and of its driver's face
constexpr float kWrecked = 2.5f;             // with a wreck, if its pack does not say when it comes back
constexpr uint8_t kFirstShown = 12, kLastShown = 17;  // what a driver does that is worth a look at his face
constexpr double kAlone = 4096;              // squared: only if nobody else is this near
constexpr const char* kFavourite = "rhSkully";  // 0x2b28e4: the original itself likes to look at this car

}  // namespace

void Demonstration::begin(World& world) {
    const Ref<Demonstration> show = new Demonstration(world);
    for (const Ref<Pack>& pack : world.active)  // 0x189900
        if (pack->kind() == kCar) show->cars_.push_back(pack);
    if (show->cars_.empty()) return;
    world.difficulty = match::Difficulty::InsaneToon;
    show->camera_ = Camera::behind(world, *show->cars_.front());
    world.cameras.assign(1, show->camera_);
    world.eachStep({[](World&, Object* o, int) { static_cast<Demonstration*>(o)->step(); }, show, 0});
}

void Demonstration::drop() { cars_.clear(), camera_ = {}; }

Pack* Demonstration::choose() {
    f32 most = -std::numeric_limits<float>::max();
    Pack* best = nullptr;
    for (const Ref<Pack>& car : cars_) {
        const funcs::Planner* planner = funcs::plannerOf(*car);
        f32 score = planner ? planner->mood[2] : 0.0f;
        const double worth = funcs::worthOf(*car);
        if (worth >= 8.0) {
            const double more = (worth - 4.0) * static_cast<double>(0.16666667f);
            score = more * more + score;
        }
        const double strong = funcs::strengthOf(*car) > 4.0 ? score + 0.75 : static_cast<double>(score);
        score = (world.random.next() * static_cast<double>(7.629627e-06f) + 1.0) * strong;
        if (car->shared->name() == kFavourite) score = score * 1.75;
        if (!car->shallBeActive) score = score * 0.0009765625;
        if (most < score) most = score, best = car.get();
    }
    return best;
}

void Demonstration::step() {
    const float now = world.time();
    const Pack* car = camera_->watched.get();
    if (!car) {  // 0x195ff0
        camera_->watch(choose());
        car = camera_->watched.get();
        if (!car) return;
    }
    uint8_t action = 0;
    if (!car->active) {
        const float after = car->returnDelay && *car->returnDelay != 0 ? *car->returnDelay - 0.5f : kWrecked;
        if (after + now < next_) next_ = after + now;
        stays_ = 0;
    } else if (const funcs::Figure* driver = funcs::figureOn(*car); driver && !driver->sequence) {
        action = driver->action;
    }
    if (camera_->mode == Camera::Mode::Face) {
        if (stays_ < now) camera_->mode = Camera::Mode::Watch;
    } else if (action != action_ && action >= kFirstShown && action <= kLastShown) {
        const V3 at = car->root().place().position;
        bool alone = true;
        for (const Ref<Pack>& other : cars_)
            if (other != car && other->active && other->shallBeActive && physics::squared(other->root().place().position - at) <= kAlone) alone = false;
        if (alone) camera_->mode = Camera::Mode::Face, stays_ = now + kFace;
    }
    action_ = action;
    if (!(next_ < now && stays_ < now)) return;
    camera_->watch(choose());
    camera_->mode = Camera::Mode::Watch;
    next_ = now + kStay;
}

void Demonstration::state(StateHash& h) const { h.add(action_), h.add(next_), h.add(stays_), h.add(camera_->watched); }

}  // namespace rerun::world

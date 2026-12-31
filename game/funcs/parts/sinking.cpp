#include "funcs/sinking.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "funcs/moves.h"
#include "funcs/wound.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/way.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::V3;
using world::Pack;

void Sinking::state(world::StateHash& h) const {
    Func::state(h);
    for (const Victim& v : victims_) {
        h.add(v.sunk), h.add(v.sinks), h.add(v.car);
        if (world.setup.rules.overdrive()) h.add(v.entered);
    }
}

bool Sinking::holds(const Pack& car) const {
    return std::any_of(victims_.begin(), victims_.end(), [&](const Victim& v) { return v.car.get() == &car; });
}

void Sinking::hold(Pack& car, const world::Ref<world::Object>& sound, const V3& at) {
    if (victims_.empty()) world.eachStep({all, this, 0});
    const double sinks = static_cast<double>(world.time()) + 1.25;
    const bool later = world.setup.rules.overdrive();
    victims_.push_back({static_cast<float>(sinks + (later ? 1 : 0.25)), static_cast<float>(sinks), &car, car.root().place().position});
    if (later) car.standAside(true);
    play(sound, at);
}

void Sinking::warn(Pack& car) {
    if (!car.world.setup.rules.overdrive()) car.returnDelay = 1.0f;
    uint32_t& cues = car.notes.get<world::DriverCues>().bits;
    cues = (cues & ~0x200U) | 0x100 | world::DriverCues::kHelpless | world::DriverCues::kThreatened;
}

void Sinking::play(const world::Ref<world::Object>& sound, const V3& at) {
    if (const auto* one = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&one->data, at, {}});
}

void Sinking::blow(const std::string& batch, const V3& at) {
    const float z = worldPoint().z;
    const world::Ref<Pack> made = world.makeBatch(batch);
    if (!made) return;
    made->setPlace({{at.x, at.y, z}, worldPlace().turn});
    made->setSpeed({{0, 0, 1}, {}});
    made->activate();
}

void Sinking::all(world::World& world, world::Object* self, int) {
    auto& own = *static_cast<Sinking*>(self);
    if (!own.acts()) own.victims_.clear();
    for (size_t i = own.victims_.size(); i-- > 0;)
        if (!own.sink(own.victims_[i])) own.victims_.erase(own.victims_.begin() + static_cast<std::ptrdiff_t>(i));
    if (own.victims_.empty()) world.endEachStep(self);
}

namespace {

// PS2 0x180cd0. Keep the arc under gravity alone for the first second and a half.
void flying(world::World& game, world::Object* object, int end) {
    auto& car = static_cast<Pack&>(*object);
    if (!car.active || game.ticks() > static_cast<uint32_t>(end)) {
        game.endEachStep(&car, world::World::When::BeforeContacts);
        return;
    }
    physics::pushInWorld(*car.root().body, {game.gravity(), {}}, 2);
    if (auto* camera = game.cameraOf(&car)) camera->standStill(2);
}

}  // namespace

void thrownBack(Pack& car, const V3& way, double share, double falls, const V3& turning, double seconds) {
    world::World& world = car.world;
    physics::pushToSpeed(*car.root().body, {way * share - world.gravity() * falls, turning}, 2);
    world.eachStep({flying, &car, static_cast<int>(world.ticks() + static_cast<uint32_t>(seconds * 120))}, world::World::When::BeforeContacts);
}

bool Sinking::sink(Victim& v) {
    const world::Ref<Pack> car = v.car;
    const bool later = world.setup.rules.overdrive();
    if (!car->active || (later && !car->isRoot())) {
        if (later) car->standAside(false);
        return false;
    }
    const V3 own = worldPoint();
    if (world::Camera* camera = world.cameraOf(car.get())) {
        V3 at = camera->place.position;
        if (own.z + 6.0 > at.z) at.z = own.z + 6.0;
        camera->goTo(at, nullptr, false, 3);
    }
    const V3 place = car->root().place().position;
    if (v.sinks < world.time()) {
        v.sinks = static_cast<float>(static_cast<double>(world.time()) + 1e6);
        goesDown(place);
    }
    if (v.sunk < world.time()) {
        Func* comment = pack()->find("dwKillCommentary", false);
        if (later && car->driven) {  // PS2 0x2605e0. Throw a driver back towards the road.
            V3 turn;
            physics::turnBetween(physics::axisZ(car->root().place().turn), {0, 0, 1}, turn);
            turn = turn * ((2 * std::numbers::pi / std::max(0.0625, std::sqrt(dot(turn, turn))) + 1) * 0.5);
            rises(place);
            // Re-enable contacts before asking the physics engine to skip this pair.
            car->standAside(false);
            world.space->ignore(*car->body, *pack()->body, 1);
            thrownBack(*car, world::landingOnPath(world, place) - place, 0.375, 1, turn, 1.5);
            wound(*car, {0x1.999998p-2, 0, nullptr, comment});
            return false;
        }
        car->setDamage(5, comment ? damager() : nullptr, comment, comment ? points() : 0);
        return false;
    }
    physics::f32 up = static_cast<double>(own.z) - place.z;
    if (later) {
        const bool down = v.sunk < v.sinks;
        const double frequency = down ? 6 : 2;
        const V3 offset{v.entered.x - place.x, v.entered.y - place.y, down ? up - 3.5 : up.value()};
        auto& root = *car->root().body;
        V3 turn;
        physics::turnBetween(physics::axisX(root.pose.turn), {0, 0, 1}, turn);
        physics::pushInWorld(root, {physics::springPull(offset, root.speed.linear, frequency, 1.1f),
                                    physics::springPull(turn, root.speed.angular, frequency, 0.5)}, 2);
        return true;
    }
    double seconds = static_cast<double>(0.675f);
    if (v.sunk < v.sinks) up = up - 2.5, seconds = 0.25;
    else afloat(place);
    physics::Frame& root = *car->root().body;
    V3 turn;
    physics::turnBetween(physics::axisX(root.pose.turn), {0, 0, 1}, turn);
    physics::pushInWorld(root, {physics::springPullIn({0, 0, up}, root.speed.linear, seconds, 1), physics::springPullIn(turn, root.speed.angular, seconds, static_cast<double>(0.675f))}, 5);
    return true;
}

}  // namespace rerun::funcs

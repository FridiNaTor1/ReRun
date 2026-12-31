#include "funcs/pull.h"

#include "funcs/car.h"

namespace rerun::funcs {
namespace {

// PS2 0x1a0dd0 keeps the target shape and the time at which to stop pulling.
struct Growth final : world::Object {
    using Object::Object;
    world::Weak<world::Frame> root;
    physics::SoftPoints to;
    float until = 0;
    world::Call then;
    void state(world::StateHash& h) const override {
        h.add(root), h.add(until);
        if (then.what) h.add(then.object), h.add(then.number);
        for (const auto& p : to.at) h.add(p);
    }
};

// PS2 0x1a0d00. The thing's own spring goes on beside it, whatever moves it
void grow(world::World& world, world::Object* object, int) {
    const auto& growth = *static_cast<Growth*>(object);
    auto* root = growth.root.get();
    if (root && root->body && root->body->active) {
        if (world.time() < growth.until) {
            world.space->softBodies().force(*root->body).pullTo(growth.to, 10, 0);
            return;
        }
        world.space->wake(*root->pack->rootPack()->body);
        const world::Call then = growth.then;
        if (then.what && !(then.object && then.object->gone())) then.what(world, then.object.get(), then.number);
    }
    world.endEachStep(object, world::World::When::BeforeContacts);
}

struct Pull final : world::Object {  // 0x280dcc
    using Object::Object;
    world::Weak<world::Frame> frame;  // +8
    world::Call then;                 // +c
    float until = 0, loose = 0;       // +10, +14
    uint8_t priority = 0;             // +19
    physics::SoftPoints growth;       // +1c
    void state(world::StateHash& h) const override {
        h.add(frame), h.add(until), h.add(loose), h.add(priority);
        h.add(then.object), h.add(then.number);
        for (const physics::V3& v : growth.at) h.add(v);
    }
};

void step(world::World& world, world::Object* object, int) {
    const auto& self = static_cast<const Pull&>(*object);
    world::Frame* frame = self.frame.get();
    if (frame && frame->body && frame->body->active) {
        physics::SoftBody* body = world.space->softBodies().bend(*frame->body);
        if (world.time() < self.until) {
            if (!body || body->priority >= self.priority) return;
            body->priority = self.priority;
            body->push(self.growth, physics::f32(body->spring.way / (world.space->softBodies().time.rate - body->spring.speed)));
            return;
        }
        if (body && body->priority <= self.priority) {
            body->priority = self.priority;
            body->setSpring(8.0, 0.0);  // 0x280dbc
        }
        world.space->wake(*frame->pack->rootPack()->body);
        if (auto* car = dynamic_cast<Car*>(frame->pack->find("rtf_car"))) car->takeOver(self.loose, 2, 9);
        if (self.then.what && !(self.then.object && self.then.object->gone())) self.then.what(world, self.then.object.get(), self.then.number);
    }
    world.endEachStep(&self, world::World::When::BeforeContacts);
}

}  // namespace

void growRound(world::World& world, physics::SoftBody& body, float seconds, bool startNow) {
    const world::Ref<Growth> growth = new Growth(world);
    growth->root = body.frame.owner;
    growth->to = body.shape->scaled({2.5, 2.5, 2.5});
    growth->until = world.time() + seconds;
    if (startNow) grow(world, growth.get(), 0);
    world.eachStep({&grow, growth, 0}, world::World::When::BeforeContacts);
}

void pull(world::World& world, physics::SoftBody& body, physics::SoftPoints growth, float seconds, float loose, uint8_t priority, world::Call then) {
    if (world.setup.rules.overdrive()) {  // a target and an end; no rank, and no driver loses his car by it
        const world::Ref<Growth> growing = new Growth(world);
        growing->root = body.frame.owner;
        growing->to = body.shape->convert(body.shape->rest, growth.form, false);
        for (size_t i = 0; i < growth.at.size(); i++) growing->to.at[i] += growth.at[i];
        growing->until = world.time() + seconds;
        growing->then = std::move(then);
        world.eachStep({&grow, growing, 0}, world::World::When::BeforeContacts);
        return;
    }
    const world::Ref<Pull> made = new Pull(world);
    made->frame = body.frame.owner;
    made->then = std::move(then);
    made->until = static_cast<float>(static_cast<double>(world.time()) + seconds);
    made->loose = loose;
    made->priority = priority;
    made->growth = std::move(growth);
    body.priority = 0;
    world.eachStep({step, made, 0}, world::World::When::BeforeContacts);
}

void pullToSize(world::World& world, physics::SoftBody& body, const physics::V3& size, float seconds, float loose, uint8_t priority, world::Call then) {
    pull(world, body, body.shape->growth(size), seconds, loose, priority, std::move(then));
}

void swell(physics::SoftBody& body, uint8_t priority, double frequency, double damping) {
    if (body.priority > priority) return;
    body.priority = priority;
    body.setSpring(frequency, damping);
}

void push(physics::SoftBody& body, const physics::SoftPoints& by) {
    body.push(by, physics::f32(body.spring.way / (physics::kStepRate - body.spring.speed)));
}

void swing(physics::SoftBody& body, float seconds, float damping, uint8_t priority) {
    if (body.priority > priority) return;
    body.priority = priority;
    body.setSwing(seconds, damping);
}

void spring(physics::SoftBody& body, const physics::SpringGains& force, uint8_t priority) {
    if (body.priority > priority) return;
    body.priority = priority;
    body.setForce(force);
}

void comeOut(world::Pack& pack) {
    if (!pack.active) return;
    physics::SoftBody& body = pack.world.space->softBodies().force(*pack.root().body);
    swing(body, 0.25, 0.5, 8);
    body.scale({0.05f, 0.05f, 0.05f});
}

void foldAway(world::Pack& pack, float seconds, world::Call then) {
    if (!pack.active) return;
    physics::SoftBody& body = pack.world.space->softBodies().force(*pack.root().body);
    swing(body, seconds, 1, 8);
    pullToSize(pack.world, body, {0.05f, 0.05f, 0.05f}, seconds, 1, 8, std::move(then));
}

}  // namespace rerun::funcs

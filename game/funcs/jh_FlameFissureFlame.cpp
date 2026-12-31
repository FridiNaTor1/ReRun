// A flame of a crack in the ground: up, a while there, down again. What it touches meanwhile catches fire, or breaks
#include "funcs/arena.h"
#include "funcs/cinder.h"
#include "funcs/flame_fissure.h"
#include "funcs/marks.h"
#include "funcs/points.h"
#include "funcs/walker.h"
#include "funcs/wound.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

using physics::V3;

void FissureFlame::Shared::load(world::Fields& f) {
    f("m1_killScoreId", score), f("m1_cinderFxPid", cinder), f("m1_cinderCrepId", sensor), f("m1_moveSignalId", signal);
    f("m1_loweredPosition", low), f("m1_raisedPosition", high), f("m1_raisingTime", rises), f("m1_raisedTime", stays), f("m1_loweringTime", falls);
    f("m1_requiredStartRaisingMsgs", whenRising), f("m1_startLoweredMsgs", whenDown), f("m1_optionalStartRaisingMsgs", whenCalled);
}

void FissureFlame::packActive(bool active) {
    on_ = active;
    if (active) go(Doing::Down);
}

void FissureFlame::receive(const world::Message& message, const world::Delivery& delivery) {
    if (const auto* command = dynamic_cast<const world::Command*>(&message); command && command->command == 0) call(true);
    Func::receive(message, delivery);
}

void FissureFlame::callLoud(world::World&, Object* self, int) { static_cast<FissureFlame*>(self)->call(true); }
void FissureFlame::callQuiet(world::World&, Object* self, int) { static_cast<FissureFlame*>(self)->call(false); }

void FissureFlame::call(bool loud) {
    if (packInactive || !on_ || doing_ != Doing::Down) return;
    if (loud) send(data().whenCalled, frame.get());
    world.after(data().after, {[](world::World&, Object* self, int) { static_cast<FissureFlame*>(self)->go(Doing::Rises); }, this, 0});
}

void FissureFlame::go(Doing to) {
    if (to == Doing::Stays && packInactive) return;
    const Shared& s = data();
    doing_ = to;
    since_ = world.time();
    from_ = to == Doing::Down || to == Doing::Rises ? s.low : s.high;
    to_ = to == Doing::Down || to == Doing::Falls ? s.low : s.high;
    switch (to) {
        case Doing::Down: seconds_ = 0, send(s.whenDown, frame.get()); break;            // 0xcacf0
        case Doing::Rises: seconds_ = s.rises, send(s.whenRising, frame.get()); break;  // 0xcad30
        case Doing::Stays: seconds_ = s.stays; break;                                    // 0xcac60
        case Doing::Falls: seconds_ = s.falls; break;                                    // 0xcac90
    }
}

void FissureFlame::step() {
    if (!on_) return;
    const float now = physics::f32(static_cast<double>(world.time()) - since_).value();
    double part = 1;
    if (seconds_ > 0) {
        part = physics::f32(static_cast<double>(now) / seconds_).value();
        part = part >= 1.0 ? 1.0 : part <= 0.0 ? 0.0 : part;
    }
    const int32_t signal = data().signal;
    pack()->setSignal(signal >= 0 && signal <= 3 ? signal + 1 : 0, physics::f32((static_cast<double>(to_) - from_) * part + from_).value());
    if (now < seconds_) return;
    if (doing_ == Doing::Rises) go(Doing::Stays);
    else if (doing_ == Doing::Stays) go(Doing::Falls);
    else if (doing_ == Doing::Falls) go(Doing::Down);
}

physics::Answer FissureFlame::contact(const physics::Contact& c) {
    if (!on_ || !isSensor(data().sensor, c)) return physics::Answer::Go;
    if (doing_ == Doing::Down) return physics::Answer::Ignore;
    world::Pack& hit = *c.other->pack->owner->rootPack();
    if (world.setup.rules.overdrive()) {  // HD 0x1303d8, PS2 0x307ae0
        for (const auto& target : data().struck)
            if (target.get() == &hit) return physics::Answer::Ignore;
        data().struck.emplace_back(&hit);
        throwOver(hit, {}, 0.5, 0.5);
        jolt(hit, {0x1.333332p-1, 0, nullptr, weapon.get(), false, false, physics::Pose{c.otherPoint, physics::bringZ(c.normal)}}, c.otherPoint, 1);
        return physics::Answer::Ignore;
    }
    if (hit.kind() == 6 || world::marked<world::CanBurn>(hit.notes)) {
        if (world::marked<world::IsBurning>(hit.notes)) return physics::Answer::Ignore;
        if (const world::Ref<world::Pack> cinder = world.makeBatch(data().cinder)) ignite(hit, *cinder, nullptr, weapon.get(), {}, false, pointsFor(data().score));
    } else if (hit.shared->brittle) {
        hit.hurt(hit.root(), 1, nullptr, weapon.get(), hit.root().place().position, {0, 0, -1});
    }
    return physics::Answer::Ignore;
}

void FissureFlame::state(world::StateHash& h) const {
    Func::state(h);
    if (world.setup.rules.overdrive())
        for (const auto& target : data().struck) h.add(target);
    h.add(on_), h.add(weapon), h.add(static_cast<uint32_t>(doing_)), h.add(from_), h.add(to_), h.add(since_), h.add(seconds_);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_FlameFissureFlame, rerun::funcs::FissureFlame::Shared, rerun::funcs::FissureFlame);
}

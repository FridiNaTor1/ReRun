// Saucers over the arena in space. They wander along a way of their own; when a driver sends for them, one of the attackers that has nothing else to do
// goes to its place and shines there: it takes the flags from the cars below and brings them to where they are to go, and with other rules it burns the
// cars. The beam is a pack of its own that hangs under the saucer
#include <algorithm>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/chance.h"
#include "funcs/cinder.h"
#include "funcs/marks.h"
#include "funcs/match_parts.h"
#include "funcs/path_controller.h"
#include "funcs/points.h"
#include "funcs/throw.h"
#include "funcs/weapon.h"
#include "funcs/whose.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

constexpr float kRingLasts = 0.75f;     // 0x27d2a4
constexpr float kNotTwiceWithin = 5.0f;  // 0xc07f8: seconds

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t score = 0;                     // +34
    std::string cinder;                    // +38
    std::string takes, burns;              // +40, +48: the beams
    V3 beamAt;                             // +50
    int32_t sensor = 0;                    // +5c: of the beam
    float slow = 0, step = 0;              // +60, +64: how hard it pushes itself; a part of the way for each of its paths
    V3 spread;                             // +68
    float near = 0;                        // +74
    V3 attack, from, to;                   // +78, +84, +90: where it shines, where it lets flags go and where they end
    float fast = 0;                        // +9c
    float longest = 0, flagTakes = 0, shines = 0, rests = 0;  // +a0 to +ac: seconds; nothing asks for the last one
    float upright = 0;                     // +b0
    V3 slows, slowsTurning;                // +b4, +c0
    float height = 0, within = 0;          // +cc, +d0: farther away than that it rises before it goes on
    float bounce = 0;                      // +d4
    float delay = 0;                       // +d8
    MessageList begins, beamOn, beamOff;   // +dc, +e4, +ec
    Ref<Object> taking, burning;           // +f4, +fc: rings of the beam
    void load(Fields& f) override {
        f("m1_killScoreId", score), f("m1_cinderFxPid", cinder), f("m1_tractorBeamFxPid", takes), f("m1_cinderBeamFxPid", burns), f("m1_beamFxAttachLc", beamAt);
        f("m1_beamSensorId", sensor), f("m1_wanderThrust", slow), f("m1_wanderPathStep", step), f("m1_wanderPathOffset", spread), f("m1_minTargetDist", near);
        f("m1_attackGc", attack), f("m1_dropOffFromGc", from), f("m1_dropOffToGc", to), f("m1_toSpecialThrust", fast), f("m1_maxTravelTime", longest);
        f("m1_flagTravelTime", flagTakes), f("m1_attackTime", shines), f("m1_resetTime", rests), f("m1_stabilizeThrust", upright), f("m1_linDamping", slows);
        f("m1_angDamping", slowsTurning), f("m1_slewHeight", height), f("m1_slewMinDistance", within), f("m1_bounceAccel", bounce), f("m1_beamOnDelay", delay);
        f("m1_startAttackingMsgs", begins), f("m1_beamActivateMsgs", beamOn), f("m1_beamDeactivateMsgs", beamOff);
        f("tractorBeamSprite", taking), f("deathBeamSprite", burning);
    }
};

// What all saucers of the arena have in common (0x2912d4, 0x2ba8e8)
struct Attackers final : Note {
    std::vector<Weak<Func>> all;
    Weak<Pack> sentBy;
    void state(StateHash& h) const override {
        for (const Weak<Func>& one : all) h.add(one);
        h.add(sentBy);
    }
};

class Ufo final : public Func {
public:
    using Func::Func;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    float wayStart = 0;     // +14: a part of its way
    bool attacks = false;  // +18
    void load(Fields& f) override { f("m0_wanderPathStart", wayStart), f("m0_isAttacker", attacks); }

    void packActive(bool active) override {  // 0xbfa90
        if (active) world.after(0.5f, {&start, this, 0});
        else leave();
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (!world.setup.rules.overdrive() && message.kind == MessageKind::Command && !(static_cast<const Command&>(message).command & 0xff) && delivery.from && delivery.from->pack) {
            auto& common = world.notes.get<Attackers>();
            common.sentBy = funcs::whoseIs(*delivery.from->pack);
            if (common.sentBy.get() && common.sentBy->active) sendOne(world);
        }
        Func::receive(message, delivery);
    }

    // The later saucers only fly along their paths: PS2 0x315700 listens to no message and no contact
    physics::Answer contact(const physics::Contact& c) override {
        if (world.setup.rules.overdrive()) return Func::contact(c);
        Pack& other = *c.other->pack->owner->rootPack();
        if (c.frame->pack->owner == beam_.get()) {
            if (!funcs::isSensor(data().sensor, c)) return bump(other);
            if (on_ && state_ == State::Shines) shineOn(other);
            return physics::Answer::Ignore;
        }
        return bump(other);
    }

    void step() override {  // 0xbfea0
        if (!ready_) return;
        // The rings of the beam are only for the picture
        while (!rings_.empty() && static_cast<double>(rings_.front()) + kRingLasts <= world.time()) rings_.erase(rings_.begin());
        if (on_ && !(world.ticks() & 7)) rings_.push_back(world.time());

        const Shared& s = data();
        const f32 passed = static_cast<double>(world.time()) - since_;
        const auto* carrier = dynamic_cast<const FlagCarrier*>(flags_.get());
        const int flags = carrier ? carrier->flagsCarried() : 0;
        const V3 at = worldPoint();
        const double dx = target_.x - at.x, dy = target_.y - at.y;
        double away;
        if (at.z < s.height && std::sqrt(dy * dy + dx * dx) > s.within) {
            fly({at.x, at.y, s.height}, thrust_);
            const f32 y = dy, z = target_.z - at.z;
            away = std::sqrt(dx * dx + y * y + z * z);
        } else {
            away = fly(target_, thrust_);
        }
        const auto late = [&](float after) { return !(passed < after); };
        switch (state_) {
            case State::Wanders:
                if (away <= s.near) goOn();
                break;
            case State::Comes:
                if (away <= s.near) shine();
                else if (late(s.longest)) wander();
                break;
            case State::Shines:
                std::erase_if(robbed_, [&](const Robbed& r) { return static_cast<double>(world.time()) - r.when >= r.length; });  // 0xbf240
                funcs::holdStill(*pack());
                if (!flights_.empty() && flags < 1) moveFlags();
                else if (flags > 0) go(State::Brings, s.from, s.fast), dark();  // 0xbdc50
                else if (late(s.shines)) wander();
                break;
            case State::Brings:
                if (away <= s.near) letGo();
                else if (late(s.longest)) wander();
                break;
            case State::LetsGo:
                funcs::holdStill(*pack());
                if (!flights_.empty()) moveFlags();
                else wander();
                break;
        }
    }

    void show(Picture& out) const override {  // 0xbe0c0
        if (rings_.empty()) return;
        const bool takes = world.setup.flags();
        const auto* texture = as<Resource>((takes ? data().taking : data().burning).get());
        if (!texture) return;
        SeenBeam beam{id, &texture->data, worldPoint(), world.up(), {}};
        for (const float since : rings_) {
            const float part = (world.time() - since) * (1 / kRingLasts);
            beam.rings.push_back({since, takes ? 1 - part : part});
        }
        out.beams.push_back(std::move(beam));
    }

    void drop() override { beam_ = {}, way_ = {}, flags_ = {}, flights_.clear(), robbed_.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(on_), h.add(beam_), h.add(static_cast<uint8_t>(state_)), h.add(since_), h.add(target_), h.add(thrust_);
        for (const Flight& f : flights_) h.add(f.flag), h.add(f.from), h.add(f.to), h.add(f.since), h.add(f.takes);
        for (const Robbed& r : robbed_) h.add(r.car), h.add(r.when), h.add(r.length);
    }

private:
    enum class State : uint8_t { Wanders = 1, Comes, Shines, Brings, LetsGo };
    struct Flight {
        Weak<Pack> flag;
        V3 from, to;
        float since = 0, takes = 0;
    };
    struct Robbed {
        Weak<Pack> car;
        float when = 0, length = 0;
    };

    static void start(World& world, Object* object, int) {  // 0xbf450
        auto& self = *static_cast<Ufo*>(object);
        if (self.packInactive) return;
        const Shared& s = self.data();
        self.ready_ = true, self.on_ = false;
        if (self.attacks && !world.setup.rules.overdrive()) world.notes.get<Attackers>().all.push_back(&self);
        self.way_ = dynamic_cast<PathController*>(self.pack()->find("jh_PathController", false));
        if (PathController* way = self.way_.get()) {
            way->seek(self.wayStart);
            way->stepLength = static_cast<float>(static_cast<double>(way->count()) * s.step);
            way->round = true;
        }
        self.flags_ = self.pack()->find("rh_flagHandler", false);
        self.wander();
        // The later ones have no beam and send none of their messages (PS2 0x3157c0): the sound of an attack goes on all the time
        if (world.setup.rules.overdrive()) return;
        const physics::Pose place = self.worldPlace();
        const Ref<Pack> beam = funcs::throwBatch(world, world.setup.flags() ? s.takes : s.burns, {physics::point(place, s.beamAt), place.turn}, {});
        self.beam_ = beam.get();
        if (!beam) return;
        self.listenTo(*beam, true);
        beam->attachLater(*self.frame, {s.beamAt, {}});
        self.off();
    }
    void leave() {  // 0xbef90
        if (!std::exchange(ready_, false)) return;
        if (attacks) {
            auto& all = world.notes.get<Attackers>().all;
            if (const auto own = std::ranges::find_if(all, [this](const Weak<Func>& f) { return f == this; }); own != all.end()) all.erase(own);
        }
        if (beam_.get() && beam_->active) beam_->detachLater(true);
        beam_ = {};
    }
    static void sendOne(World& world) {  // 0xc03c0
        std::vector<Ufo*> idle;
        for (const Weak<Func>& one : world.notes.get<Attackers>().all) {
            auto* ufo = static_cast<Ufo*>(one.get());
            if (!ufo || !ufo->acts()) continue;
            if (ufo->state_ == State::Comes || ufo->state_ == State::Shines) return;
            if (ufo->state_ == State::Wanders) idle.push_back(ufo);
        }
        if (idle.empty()) return;
        const auto count = static_cast<int>(idle.size());
        Ufo& ufo = *idle[static_cast<size_t>(funcs::whole(static_cast<double>(world.random.next()) * count * static_cast<double>(3.051851e-05f)) % count)];
        ufo.go(State::Comes, ufo.data().attack, ufo.data().fast), ufo.dark();  // 0xbdb70
    }

    void go(State to, const V3& where, float thrust) { since_ = world.time(), state_ = to, target_ = where, thrust_ = thrust; }
    void goOn() {  // 0xbe020
        if (PathController* way = way_.get()) target_ = way->next().position;
        const V3 by = funcs::aside(world.random, V3(), data().spread);
        target_ = {target_.x + by.x, by.y + target_.y, by.z + target_.z};
    }
    void wander() {  // 0xbe080
        go(State::Wanders, target_, data().slow);
        goOn();
        dark();
    }
    void shine() {  // 0xbdbb0
        go(State::Shines, data().attack, data().slow);
        tell(data().begins);
        world.after(data().delay, {[](World&, Object* object, int) { static_cast<Ufo*>(object)->light(); }, this, 0});
    }
    void letGo() {  // 0xbf650
        const Shared& s = data();
        go(State::LetsGo, s.from, s.slow);
        auto* carrier = dynamic_cast<FlagCarrier*>(flags_.get());
        while (carrier && carrier->flagsCarried() >= 1) {
            Pack* flag = carrier->loseFlag(nullptr, false);
            if (!flag) continue;
            world.space->ignore(*flag->body, *pack()->body, s.flagTakes);
            if (beam_.get()) world.space->ignore(*flag->body, *beam_->body, s.flagTakes);
            flights_.push_back({flag, flag->root().place().position, s.to, world.time(), s.flagTakes});
            light();
        }
    }

    void tell(const MessageList& list) { world.send(const_cast<MessageList&>(list), this, topFrame()); }
    Frame* topFrame() const { return static_cast<Frame*>(&pack()->rootPack()->root()); }  // 0x1a5440
    void light() {  // 0xbd440
        if (packInactive) return;
        on_ = true;
        if (beam_.get()) beam_->activate(), beam_->standAside(false);
        tell(data().beamOn);
    }
    void dark() {
        if (on_) off();
    }
    void off() {  // 0xbd4a0
        on_ = false;
        if (beam_.get()) beam_->standAside(true);
        tell(data().beamOff);
    }

    double fly(const V3& to, double thrust) {  // 0xbd9e0: gives back how far it is
        const V3 at = worldPoint();
        const f32 x = to.x - at.x, z = to.z - at.z;
        const double dy = to.y - at.y;
        const f32 away = std::sqrt(dy * dy + z * z + x * x);
        if (away <= 0.0) return 0;
        V3 way{x, dy, z};
        physics::normalize(way);
        way = way * thrust;
        physics::Frame& root = *pack()->root().body;
        world.space->push(root, {way * physics::wholeBody(root).bundledMass, {}});
        funcs::turnUp(*world.space, root, {0, 0, 1}, data().upright);
        funcs::dampen(*world.space, root, data().slows, data().slowsTurning);
        return away;
    }

    void moveFlags() {  // 0xbf7f0
        for (size_t i = flights_.size(); i-- > 0;) {
            const Flight f = flights_[i];
            Pack* flag = f.flag.get();
            bool there = flag && flag->shallBeActive;
            if (there) {
                const f32 part = (static_cast<double>(world.time()) - f.since) / f.takes;
                const double by = part < 1.0 ? part <= 0.0 ? 0.0 : static_cast<double>(part) : 1.0;
                const f32 dx = (f.to.x - f.from.x) * by, dy = (f.to.y - f.from.y) * by, dz = f.to.z - f.from.z;
                flag->setPlace({{dx + f.from.x, dy + f.from.y, dz * by + f.from.z}, flag->root().place().turn}, false);
                funcs::holdStill(*flag);
                there = part < 1.0;
            }
            if (!there) flights_.erase(flights_.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }

    void burn(Pack& car) {  // 0xc0844
        if (car.kind() != 6 || marked<IsBurning>(car.notes)) return;
        const Ref<Pack> cinder = world.makeBatch(data().cinder);
        if (!cinder) return;
        funcs::ignite(car, *cinder, world.notes.get<Attackers>().sentBy.get(), pack()->find("dwKillCommentary", false), {}, false, funcs::pointsFor(data().score));
    }
    void shineOn(Pack& car) {
        if (!world.setup.flags()) return burn(car);
        if (std::ranges::any_of(robbed_, [&](const Robbed& r) { return r.car == &car; })) return;
        auto* carrier = dynamic_cast<FlagCarrier*>(car.find("rh_flagHandler", false));
        if (!carrier || carrier->flagsCarried() <= 0) return;
        Pack* flag = carrier->loseFlag(nullptr, false);
        if (!flag) return;
        const float takes = data().flagTakes;
        world.space->ignore(*flag->body, *car.body, takes);
        flights_.push_back({flag, flag->root().place().position, worldPoint(), world.time(), takes});
        robbed_.push_back({&car, world.time(), kNotTwiceWithin});
    }
    physics::Answer bump(Pack& other) {  // two of them push each other away
        if (other.kind() != pack()->rootPack()->kind()) return physics::Answer::Go;
        const auto* ufo = dynamic_cast<const Ufo*>(other.find("jh_Ufo", false));
        if (!ufo) return physics::Answer::Go;
        V3 way = worldPoint() - ufo->worldPoint();
        physics::normalize(way);
        physics::Frame& root = *topFrame()->body;
        const double times = static_cast<double>(data().bounce) * physics::wholeBody(root).bundledMass;
        world.space->push(root, {way * times, {}});
        return physics::Answer::Go;
    }

    std::vector<float> rings_;      // +1c: when each began
    bool ready_ = false, on_ = false;  // +20, +21
    Weak<Pack> beam_;               // +24
    Weak<PathController> way_;      // +28
    Weak<Func> flags_;              // +2c: its own rh_flagHandler
    std::vector<Flight> flights_;   // +30
    std::vector<Robbed> robbed_;    // +34
    State state_ = State::Wanders;  // +38
    float since_ = 0;               // +3c
    V3 target_;                     // +40
    float thrust_ = 0;              // +4c
};

}  // namespace
RERUN_FUNC(jh_Ufo, Shared, Ufo);
}  // namespace rerun::world

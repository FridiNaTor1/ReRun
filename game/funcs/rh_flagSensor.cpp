// Where four flags must go (0x7d740): one in the middle of the arena's winner's circle ends the match, others open the way there.
// In Overdrive (PS2 0x1fe480) any number may go there: they are points, and rise out of the world
#include <algorithm>
#include <array>
#include <vector>

#include "funcs/dance.h"
#include "funcs/figure.h"
#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/match_castle.h"

namespace rerun::world {
namespace {

using physics::V3;

constexpr int kEnough = 4;
constexpr float kLetsThrough = 3;  // seconds
constexpr uint32_t kRises = 0x300;  // ticks

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    MessageList enough;       // +34
    float ignoreSeconds = 0;  // +3c: what has touched it goes through for so long
    bool passes = false;      // +40: nothing ever hits it
    void load(Fields& f) override {
        if (world.setup.rules.overdrive()) stepList = 1;  // also for the earlier goal
        f("l1_enoughFlagsMessages", enough);
        f("l1_disableCollisionsTime", ignoreSeconds);
        f("l1_cancelCollisions", passes);
    }
};

struct FlagSensor : Func, FlagGoal {
    using Func::Func;
    MessageList enough;  // +14
    bool ends = false;   // +1c
    struct Through {
        Weak<Pack> pack;
        float until;
    };
    std::vector<Through> through;  // who has touched a trigger that shares the later post
    void load(Fields& f) override {
        f("l0_enoughFlagsMessages", enough);
        f("l0_endLevelOnEnough", ends);
    }
    void step() override {  // PS2 0x1fef20
        if (!world.setup.rules.overdrive()) return;
        const float count = world.beat.count();
        const auto whole = static_cast<int>(std::floor(count));
        const float within = std::clamp((count - static_cast<float>(whole) - 0.5f) * 1.125f + 0.5f, 0.0f, 1.0f);
        pack()->setSignal(2, (within + (whole & 7)) * 0.5f);
        funcs::dance(pack()->root());
    }

    bool endsTheLevel() const override { return ends; }
    void drop() override {
        through.clear();
        Func::drop();
    }
    void state(StateHash& h) const override {
        Func::state(h);
        for (const Through& t : through) h.add(t.pack), h.add(t.until);
    }
    bool sharesPost() const {
        const auto& shapes = pack()->root().body->own;
        return shapes && shapes->size() == 2 && shapes->back().radius == 4 && shapes->back().kind != physics::ShapeKind::Hull;
    }

    physics::Answer contact(const physics::Contact& c) override {  // 0x7d3d0
        // When the original trigger shares the later post, only the
        // trigger scores. The post and the wheel remain solid.
        const bool shares = ends && !world.setup.rules.overdrive() && sharesPost();
        if (shares && c.form && c.form->kind == physics::ShapeKind::Hull) return physics::Answer::Go;
        Shared& all = static_cast<Shared&>(*shared);
        // PS2 1fe480 only cancels collisions on the type-4 trigger. The posts stay solid.
        const bool overdrive = world.setup.rules.overdrive();
        auto answer = physics::Answer::Go;
        if (all.passes) {
            if (!overdrive) answer = physics::Answer::Stop;
            else if (c.form && c.form->type == 4) answer = physics::Answer::Ignore;
        }
        Pack& other = *c.other->pack->owner->rootPack();
        // The Xbox's trigger is a pack of its own and lets whoever has touched it through for three seconds, whether with four flags or not
        // (l1_disableCollisionsTime of flagSensor). Who takes his fourth flag in there has to come again
        if (shares) {
            std::erase_if(through, [&](const Through& t) { return t.until <= world.time() || !t.pack || !t.pack->active; });
            if (std::ranges::any_of(through, [&](const Through& t) { return t.pack.get() == &other; })) return physics::Answer::Stop;
            through.push_back({&other, world.time() + kLetsThrough});
        }
        if (all.ignoreSeconds > 0 && !world.setup.rules.overdrive()) world.space->ignore(*pack()->body, *other.body, all.ignoreSeconds);
        if (overdrive && ends && other.kind() == 8) {
            world.space->fade(*other.body, true);
            physics::pushToSpeed(*other.root().body, {}, 8);
            rise(other);
            return physics::Answer::Stop;
        }
        if (!other.active || other.kind() != 6) return answer;
        auto* carrier = dynamic_cast<FlagCarrier*>(other.find("rh_flagHandler", false));
        if (!carrier) return answer;
        const int flags = carrier->flagsCarried();
        if (overdrive ? flags < 1 : flags < kEnough) {
            if (overdrive && c.speed > 12 && (!c.form || !(c.form->flags & physics::Shape::kPlain)))
                world.bursts.star(world, deliveryOf(c).place, 4, 0xff0000);  // HD 0x3619d8, blue
            if (flags > 0) tell(*c.other->pack->owner, flags);
            return answer;
        }
        if (ends && overdrive) return deliver(other, *carrier) ? physics::Answer::Stop : answer;
        if (ends) {
            world.did({.kind = match::Deed::Kind::Delivered, .player = 0, .amount = flags}, other);
            if (WinController* winner = findWinController(world)) winner->won(pita::GameMode::Flags, other);
            return answer;
        }
        const Delivery delivery = deliveryOf(c);
        world.send(all.enough, c.frame->owner, delivery.from, &delivery);
        world.send(enough, c.frame->owner, delivery.from, &delivery);
        return answer;
    }

    // From 0x1fe600 there; whether that wins the match
    bool deliver(Pack& car, FlagCarrier& carrier) {
        if (physics::SoftBody* body = world.space->softBodies().bend(*car.root().body)) {
            physics::SoftPoints points = body->rest({0, physics::SoftForm::Curved});
            points.at[0].y *= 0.5, points.at[1].y *= 0.5;
            points.at[2].z += (points.at[2].z - points.at[0].z) * 2.0;
            body->pullTo(points, 12, 0);
        }
        match::Standing* const standing = world.standingOf(car);
        const int flags = carrier.flagsCarried(), points = pointsForFlags(flags), score = (standing ? standing->score : 0) + points;
        const bool wins = score >= world.setup.rules.goal(pita::GameMode::Flags);
        world.tellPoints(car, points);
        world.did({.kind = match::Deed::Kind::Delivered, .player = 0, .amount = flags}, car);
        uint32_t& cues = car.notes.get<DriverCues>().bits;
        cues = (cues & ~DriverCues::kPleased) | 2u << DriverCues::kPleasedShift | DriverCues::kTookFlag;
        carrier.delivers = wins;
        for (int i = 0; i < flags; i++) {
            Pack* const flag = carrier.loseFlag(nullptr, true);
            if (!flag) continue;
            physics::Motion speed = car.root().speed();
            speed.angular = {0, 0, 4};
            physics::Pose place = flag->root().place();
            place.position = place.position + speed.linear * static_cast<double>(world.stepLength());
            place.position.x += 2.0 * i;
            world.space->fade(*flag->body, true);
            flag->setPlace(place);
            flag->setSpeed(speed);
            rise(*flag);
        }
        if (standing) standing->score = score;
        rank();
        if (WinController* winner = wins ? findWinController(world) : nullptr) {
            winner->won(pita::GameMode::Flags, car);
            pack()->setDamage(5);  // terminal damage on the sensor pack (PS2 0x1fe480, state 4)
            return true;
        }
        balance();
        return false;
    }
    // PS2 0x212520: who has more goes before those with less, the others as they stand in the list
    void rank() {
        std::vector<match::Standing*> order;
        for (match::Standing& s : world.result.standings) order.push_back(&s);
        std::stable_sort(order.begin(), order.end(), [](const match::Standing* a, const match::Standing* b) { return a->score > b->score; });
        for (size_t i = 0; i < order.size(); i++) order[i]->place = static_cast<int>(i);
    }
    // Computers' cars before the best player get a weaker engine, those behind him a stronger one
    void balance() {
        constexpr std::array kFactors = {0.625f, 0.75f, 1.0f, 1.5f, 2.0f};
        const auto count = static_cast<int>(world.matchCars.size());
        int measure = count;
        for (size_t i = 0; i < world.matchCars.size(); i++)
            if (world.matchCars[i]->player) measure = std::min(measure, world.result.standings[i].place);
        // HD 0x3617f4, PS2 0x1fe480. Without a player the middle car sets the pace.
        if (measure == count) measure = count / 2;
        for (size_t i = 0; i < world.matchCars.size(); i++)
            setBalance(*world.matchCars[i], kFactors[static_cast<size_t>(std::clamp(world.result.standings[i].place - measure + 2, 0, 4))]);
    }
    // PS2 0x1fe380
    void rise(Pack& flag) {
        world.eachStep({rising, &flag, static_cast<int>(world.ticks() + kRises)}, World::When::BeforeContacts);
    }
    static void rising(World& all, Object* object, int end) {
        auto& self = static_cast<Pack&>(*object);
        if (self.active && static_cast<uint32_t>(end) > all.ticks()) {
            const V3 speed = self.root().speed().linear;
            physics::pushInWorld(*self.root().body, {{speed.x * -4.0, speed.y * -4.0, 12}, {}}, 7);
            return;
        }
        if (self.active) self.deactivate();
        all.endEachStep(&self, World::When::BeforeContacts);
    }

    // 0x7d52d: the driver of a car with a camera has one to three flags and says so, once for each number (dw_toon_controller_1 +1ac)
    void tell(const Pack& car, int flags) const {
        const funcs::Figure* driver = funcs::figureOn(car);
        const Camera* camera = world.cameraOf(&car);
        if (!driver || driver->nature().character < 0 || !camera) return;
        world.spoken.push_back({static_cast<uint8_t>(driver->nature().character), 6, static_cast<int8_t>(flags - 1), camera->place.position, false, driver->id});
    }
};

}  // namespace

// The SP2 sensor calls the door directly, with no delay.
void blastDoorSensor(Pack& trigger, Func& door) {
    auto& world = trigger.world;
    Ref<Shared> data = new Shared(world);
    data->made = findFuncClass("rh_flagSensor");
    data->contactOrder = 1;
    data->ignoreSeconds = 3;
    data->passes = true;
    Ref<FlagSensor> sensor = new FlagSensor(world);
    sensor->shared = data;
    sensor->frame = &trigger.root();
    Ref<Command> command = new Command(world);
    command->command = 0x02010000;
    command->target = &door;
    sensor->enough.push_back(command);
    trigger.funcs.push_back(sensor);
}

Ref<Message> bridgeSound(const Func& trigger) {
    return dynamic_cast<const Shared&>(*trigger.shared).enough.at(1);
}

void flagTrigger(Pack& bridge, Func& drop, Func& raise, Ref<Message> sound) {
    auto& world = bridge.world;
    Ref<Shared> data = new Shared(world);
    data->made = findFuncClass("rh_flagSensor");
    data->contactOrder = 1;
    data->frame = 1;
    Ref<FlagSensor> sensor = new FlagSensor(world);
    sensor->shared = data;
    sensor->frame = bridge.frames.at(1).get();
    const auto change = [&](Object& target, bool on) {
        Ref<SetSwitch> set = new SetSwitch(world);
        set->target = &target;
        set->value = on;
        return set;
    };
    sensor->enough = {change(*data, false), sound, change(raise, true), change(drop, false)};
    bridge.funcs.push_back(sensor);
}

RERUN_FUNC(rh_flagSensor, Shared, FlagSensor);

}  // namespace rerun::world

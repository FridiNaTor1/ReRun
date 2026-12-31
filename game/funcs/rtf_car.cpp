#include <algorithm>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/driving.h"
#include "funcs/flatten.h"
#include "funcs/moves.h"
#include "funcs/planner.h"
#include "funcs/panels.h"
#include "funcs/weapon.h"
#include "funcs/wound.h"
#include "physics/constraints.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::CarControl;
using physics::CarData;
using physics::CarStep;
using physics::f32;

namespace {

constexpr double kStep = 0.03125;  // 0x27aee8: the original counts 32 steps in a second here
constexpr int kLoudness = 15, kPitch = 16, kTyres = 17, kStart = 18;  // signals that only its sounds follow

// Moves `value` to `goal`, not farther than that
void follow(f32& value, f32 goal, double up, double down) {
    if (value < goal) {
        const double next = up * kStep + value;
        value = goal < next ? static_cast<double>(goal) : next;
    } else if (value > goal) {
        const double next = value - down * kStep;
        value = goal > next ? static_cast<double>(goal) : next;
    }
}

}  // namespace

struct Car::Shared : world::SharedFunc {
    using SharedFunc::SharedFunc;
    CarData car;
    // +e0 to +f0: engine slow and fast, tyres that slip and that spin, starting
    enum Sound { kEngine = 0, kTyre = 2, kStarting = 4, kSounds = 5 };
    std::array<world::Ref<world::Object>, kSounds> sounds;
    world::Ref<world::Object> horn;  // +f4
    std::string carrier;  // +fc

    const pita::Object* sound(size_t i) const {
        const auto* found = static_cast<const world::Resource*>(sounds[i].get());
        return found ? &found->data : nullptr;
    }

    void load(world::Fields& f) override {
        const auto three = [&](uint16_t at) {
            return std::array<f32, 3>{f.number(at), f.number(static_cast<uint16_t>(at + 4)), f.number(static_cast<uint16_t>(at + 8))};
        };
        car = {f.number(0x34), f.number(0x38), f.number(0x40), f.number(0x44), f.number(0x48), f.number(0x4c), f.number(0x50),
               {f.number(0x54), f.number(0x58)}, f.number(0x60), f.number(0x64),
               f.number(0x74), f.number(0x80), f.number(0x98), f.number(0xb0), f.number(0xc8),
               three(0x88), three(0xa0), three(0xb8), {}, f.number(0x68)};
        car.drag = CarData::dragOf(car.engine, car.topSpeed);
        carrier = f.text(0xfc);
        for (size_t i = 0; i < kSounds; i++) sounds[i] = world::as<world::Resource>(f.reference(static_cast<uint16_t>(0xe0 + 4 * i)));
        horn = world::as<world::Resource>(f.reference(0xf4));
    }
    void drop() override {
        sounds = {};
        horn = {};
        SharedFunc::drop();
    }
};

const Car::Shared& Car::data() const { return static_cast<const Shared&>(*shared); }
const std::string& Car::carrier() const { return data().carrier; }

// ---- What it does

// 0x19f8f0
void Car::runs(bool on) {
    sounds_ = {};
    boosted_ = 0;
    bursts_.clear();
    useSlot(0);
    if (!on)
        for (size_t i = 0; i < Shared::kSounds; i++)
            if (const pita::Object* sound = data().sound(i)) {
                world::Heard h{sound};
                h.loop = id | static_cast<uint32_t>(i) << 29;
                h.ended = true;
                world.hear(*this, h, pack());
            }
    car.data = data().car;
    car.frame = frame->body;
    under_ = {};
    car.activate(on);
    if (world.setup.rules.overdrive()) pack()->notes.remove<HasShield>();
}

Car* carOf(const world::Pack& pack) {
    for (const world::Ref<world::Func>& func : pack.funcs)
        if (func->sought == world::Func::Sought::Car) return static_cast<Car*>(func.get());
    return nullptr;
}

bool standsOnGround(const world::Pack& pack) {
    const Car* car = carOf(pack);
    if (!car) return false;
    const physics::V3& ground = car->ground();
    return ground.x * ground.x + ground.y * ground.y + ground.z * ground.z != 0;
}

bool Car::takeOver(double seconds, uint8_t priority, uint8_t flags, float power) {
    CarControl control = CarControl::lasting(seconds, priority, world.setup.rules.overdrive());
    control.flags = flags;
    control.power = power;
    return car.set(control);
}

physics::Answer Car::contact(const physics::Contact& contact) {
    const physics::Answer answer = car.contact(contact, world.up(), world.setup.rules.overdrive());
    if (world.setup.rules.overdrive() && contact.form->type != physics::Car::kWheelShape) {
        if (contact.normal.z > 0.75f) car.stunts.lies = true;
        if (car.stunts.shield ? throwAway(contact) : ram(contact)) return physics::Answer::Stop;
    }
    for (size_t i = 0; i < car.wheels.size(); i++) under_[i] = car.wheels[i].on ? car.wheels[i].on->owner : nullptr;
    return answer;
}

// PS2 0x1bf920, HD 0x288428: whatever bends, flattens or ruins it takes most of the tyres' hold for a few steps, so that it slides away from the blow
void Car::receive(const world::Message& message, const world::Delivery& delivery) {
    Func::receive(message, delivery);
    if (message.kind == world::MessageKind::Damage && world.setup.rules.overdrive() && static_cast<const world::Damage&>(message).newState) car.stunts.hit = physics::Stunts::kHit;
}

uint8_t Car::difficulty() const {  // 0x192700
    for (size_t i = 0; i < world.players.size() && i < world.setup.players.size(); i++)
        if (world.players[i].car.get() == pack()) return static_cast<uint8_t>(world.setup.players[i].difficulty);
    return static_cast<uint8_t>(world.difficulty);
}

// HD 0x288554 to 0x288908: with a shield a car throws away and bends whatever it runs into. True: the contact has done its work
bool Car::throwAway(const physics::Contact& contact) {
    const world::Ref<world::Pack> other = contact.other->owner->pack->rootPack();
    if (!(contact.speed > (other->damage == 2 || other->damage == 3 ? 16.0f : 2.0f))) return false;
    world::Pack& own = *pack();
    const bool fixed = physics::isFixed(*contact.other);
    const physics::Pose met{contact.middle, physics::bringZ(contact.normal)};
    world.bursts.star(world, met, 3, 0xff8000);  // HD 0x2888f4
    if (other->active && !shielded(*other)) {
        const bool harmless = car.stunts.doing;  // in the air it only bends
        // HD 0x2887b0 reports the contact during the stunt, even below the threshold for the flat shape.
        if (harmless && other->kind() == 6) world.did({match::Deed::Kind::Flattened, 0}, own, other.get());
        const int points = harmless || fixed ? 0 : 5;
        world::Object* weapon = nullptr;  // the car's own one
        if (!harmless)
            for (const world::Ref<world::Pack>& child : own.children)
                if (!weapon && child->kind() == 9)
                    for (const world::Ref<world::Func>& func : child->funcs)
                        if (!weapon && dynamic_cast<Weapon*>(func.get())) weapon = func.get();
        // HD 0x28883c, PS2 0x1bf920. Compress straight down for two seconds, then push along the contact.
        if (other->kind() == 6 || other->shared->brittle) {
            const auto squash = [&] { return springInFlight(own) && flattenWreck(*other, own); };
            impact(*other, {harmless ? 0.0 : 0.48f, points, &own, weapon, false, false, met}, {0, 0, -1}, 1, 2, squash);
        }
    }
    if (other->active) {
        physics::V3 way = -contact.normal;
        if (!(way.z > 0.125)) way.z = 0.125;
        physics::normalize(way);
        const physics::V3 speed = physics::speedAt(*frame->body, contact.middle);
        physics::pushTo(*other->root().body, contact.middle, way, speed.x * way.x + speed.y * way.y + speed.z * way.z + 32.0);
    }
    return !fixed;
}

// With the pedal down, and pedal and wheels want into what lies against `normal`
bool Car::pushes(const physics::V3& normal) const {
    if (!(std::abs(car.thrust) > 0.75f)) return false;
    return dot(physics::rotate(frame->body->pose.turn, {car.thrust, car.steer, 0}), normal) < -0.25;
}

// HD 0x288910 to 0x288b28: a player who drives into another car with the pedal down pushes it on, for a point. True: the contact has done its work.
// That the hit bends both of them is what smoosh_handler does here for every hard contact
bool Car::ram(const physics::Contact& contact) {
    if (!(contact.speed > 16)) return false;
    const float hard = static_cast<float>(std::min(contact.speed * 0.020833334, 1.0));
    // PS2 0x1bfae8: whatever it runs into, the car itself takes a blow that costs nothing: bits, a loose part and a dent
    impact(*pack(), {0, 0, nullptr, nullptr, false, false, physics::Pose{contact.point, physics::bringZ(contact.normal)}}, contact.normal, hard, 0);
    if (contact.normal.z <= 0.25f) {
        car.stunts.hit = physics::Stunts::kHit;
        // HD 0x288980, PS2 0x1b0000: yellow, by how hard it was
        world.bursts.star(world, {contact.middle, physics::bringZ(contact.normal)}, std::min(contact.speed * 0.020833334, 1.0) * 0.75 + 0.75, 0x00ffff);
    }
    world::Pack& own = *pack();
    const world::Ref<world::Pack> other = contact.other->owner->pack->rootPack();
    if (!own.player || other == &own || !other->driven) return false;  // its own weapon does not ram it
    if (!pushes(contact.normal)) return false;
    // Ours: both later versions leave the ram to the car that is asked first, however slow it is. Between two players who both push it belongs to the faster one
    if (const Car* rival = other->player ? carOf(*other) : nullptr; rival && !rival->car.stunts.shield && rival->pushes(-contact.normal)) {
        const double mine = -dot(physics::speedAt(*frame->body, contact.middle), contact.normal);
        const double his = dot(physics::speedAt(*rival->frame->body, contact.middle), contact.normal);
        if (his > mine) return false;  // it is asked next
    }
    physics::V3 way = -contact.normal;
    if (!(way.z > 0.25)) way.z = 0.25;
    physics::normalize(way);
    const physics::V3 speed = physics::speedAt(*frame->body, contact.middle);
    physics::pushTo(*other->root().body, contact.middle, way, speed.x * way.x + speed.y * way.y + speed.z * way.z + (other->kind() == 6 ? 8.0 : 32.0));
    impact(*other, {contact.speed * 0.0234375f, physics::isFixed(*contact.other) ? 0 : 1, &own, nullptr, false, false, physics::Pose{contact.otherPoint, physics::bringZ(-contact.normal)}},
           -contact.normal, hard, 0);
    return true;
}

// 0x19fcb0
void Car::step() {
    world::Pack& own = *pack();
    for (size_t i = 0; i < car.wheels.size(); i++)
        if (!under_[i] || !under_[i]->body) car.wheels[i].on = nullptr;
    // Xbox 0x19fcf4. Neither PS2 0x1c0720 nor HD 0x2897e0 heals on the clock.
    if (!world.setup.rules.overdrive() && !(world.ticks() & 0x7f) && own.life < 1)
        own.life = std::min(own.life + 0.03125f, 1.0f);

    CarStep s;
    s.time = {world.stepLength(), static_cast<float>(world::World::kStepsPerSecond)};
    s.ticks = world.ticks();
    s.up = world.up();
    s.gravity = world.level->gravity;
    s.materials = &world.materials;
    s.player = own.player;
    s.difficulty = difficulty();
    s.wheelsLocked = own.damage == 4;
    const Planner* const planner = plannerOf(own);
    s.boss = planner && planner->boss;
    s.stunts = world.setup.rules.overdrive();
    if (s.stunts && !s.player && planner) s.traction = driving::traction(world.eventDifficulty, car.power.value());
    s.shoots = planner && planner->triggers[1];
    const world::Camera* const camera = s.stunts ? world.cameraOf(&own) : nullptr;
    if (camera) s.camera = &camera->place.turn;
    s.beatCount = world.beat.count();
    s.beatStrength = world.beat.strength();
    s.beatPlays = world.beat.playing();
    s.seen = world.onAScreen(frame->place().position, 96);  // PS2 0x240140
    s.beatPulse = world.beat.pulses(), s.beatHalves = world.beat.halves();
    const bool protectedBefore = car.stunts.shield != 0;
    const int before = turbos();
    car.step(s, *this);
    if (s.stunts) {
        // Only the forward flip adds a charge inside car.step. At five it still turns, without event 3.
        if (turbos() > before) world.did({match::Deed::Kind::Flip, 0}, own);
        panels(own, frame->place().position);
        const uint32_t step = world.stepCount();
        std::erase_if(bursts_, [step](const auto& b) { return step - b.born >= 4; });
        if (protectedBefore || car.stunts.shield) world.bursts.shield(*frame);
        if (!car.stunts.shield) own.notes.remove<HasShield>();
        car.noise.silent |= !world.onAScreen(frame->place().position, 96);
        car.noise.slips = car.state == State::Spinout;
        car.noise.spins = car.state == State::Brake;
    }
    sound();
}

// HD 0x28aad0 to 0x28afd4
void Car::did(physics::Stunt what) {
    const uint32_t step = world.stepCount();
    auto& burst = bursts_.emplace_back(world::SeenStunt{step, step ^ (id * 0x343fd), frame->place(), what == physics::Stunt::Boost});
    if (burst.boost) {
        world.did({match::Deed::Kind::Boost, 0}, *pack());
        if (auto* view = world.cameraOf(pack())) view->shock(0.5f);  // PS2 0x1c5480
        boosted_ = step;
        return;
    }
    if (what == physics::Stunt::Dodge) world.did({match::Deed::Kind::Dodge, 0}, *pack());
    burst.place = under();
    if (auto* view = world.cameraOf(pack())) view->shock(1);  // HD 0x27fd30
    if (what == physics::Stunt::Dodge) pack()->notes.get<HasShield>().on = true;
    world::Pack& own = *pack();
    own.notes.get<world::DriverCues>().bits |= world::DriverCues::kThreatened;  // its driver throws up the arms (0x27fed4)
    world::Frame& root = own.root();
    world.raise({0x1a, &own, &root, {root.place(), root.speed(), nullptr, nullptr}, 0});
}

// Where it stands: under its middle, upright on what it stands on
physics::Pose Car::under() const {
    const auto& box = boxOf(*frame);
    const physics::V3 up = physics::squared(car.ground) > 0 ? car.ground : world.up();
    const physics::Pose& at = frame->place();
    return {at.position + up * (box.centre.z - box.half.z), physics::bringZThenX(up, physics::axisX(at.turn))};
}

void Car::throwOver(const physics::V3& way, double seconds, double keeps, bool rolls) {
    if (world.setup.rules.overdrive() && !frame->body->priority) {
        world.bursts.star(world, under(), 1.5, 0xffffff);
        if (auto* view = world.cameraOf(pack())) view->shock(1);
    }
    physics::throwOver(car, way, seconds, keeps, rolls, world.up(), world.gravity().z);
}

void Car::show(world::Picture& out) const {
    out.stunts.insert(out.stunts.end(), bursts_.begin(), bursts_.end());
}

bool shielded(const world::Pack& pack) {
    return world::marked<HasShield>(pack.notes);
}

void Car::protect(double seconds) {
    car.stunts.protect(seconds);
    pack()->notes.get<HasShield>().on = car.stunts.shield != 0;
}

void Car::heal(double part) {
    world::Pack& own = *pack();
    own.life = static_cast<float>(std::min(own.life + part, 1.0));
    panels(own, frame->place().position);
    protect(1.5);
    if (car.stunts.stock < physics::Stunts::kMost) car.stunts.stock++;
}

void Car::skid(const physics::Frame& wheel, const physics::TyrePrint& print) {
    world.bursts.skid(*pack(), *wheel.owner, print);
}

void Car::shake(physics::Pack& pack, float strong, float weak, float seconds, int rank) {
    world.shakePad(pack.owner, strong, weak, seconds, static_cast<uint8_t>(rank));
}

// 0x1a02fa: a flat car that another one drives over is destroyed, and whoever made it flat did it
void Car::stoodOn(physics::Pack& pack, physics::Pack& other) {
    const auto flat = [](const physics::Pack& p) {
        const auto* note = p.owner->notes.find<IsShrunk>();
        return note && note->on;
    };
    if (flat(pack) || !flat(other)) return;
    const world::Ref<world::Pack> own = pack.owner, its = other.owner;
    if (world.setup.rules.overdrive()) {
        if (its->damage == 5 || !vulnerability(*its, own.get())) return;
        its->life = 0;
    }
    if (auto* custom = dynamic_cast<CustomCar*>(its->find("dp_CustomCar", false))) custom->crushed();
    if (!its->lastDamage) its->lastDamage.emplace().when = world.time();
    const world::Ref<world::Object> weapon = its->lastDamage->weapon;
    world.shakePad(own.get(), 0.7f, 0.25f, 0.325f, 5);
    world.shakePad(its.get(), 0.9f, 0.25f, 0.375f, 7);
    its->setDamage(5, own.get(), weapon.get(), 10);
}

// 0x19fb20
void Car::changes(State to) {
    switch (to) {
        case State::FromStop: useSlot(5); break;
        case State::FromCruise: useSlot(0x18); break;
        case State::Turn: useSlot(7); break;
        case State::Brake: useSlot(6); break;
        default: useSlot(0); break;
    }
}

// 0x19f840. From one number to another only by way of 0
void Car::useSlot(uint8_t to) {
    if (slot_ && to) return;
    const auto turnAll = [this](world::Pack* in, Switch how) {
        if (!in || !slot_) return;
        std::vector<world::Pack*> packs;
        in->allPacks(packs);
        std::vector<world::Ref<world::Func>> all;
        for (const world::Pack* p : packs)
            for (const world::Ref<world::Func>& func : p->funcs)
                if (func->slot == slot_) all.push_back(func);
        for (const world::Ref<world::Func>& func : all) func->turn(how);
    };
    const world::Ref<world::Pack> own = pack(), figure = driver && driver->acts() ? driver->pack() : nullptr;  // 0x19f750
    turnAll(own.get(), Switch::Off);
    turnAll(figure.get(), Switch::Off);
    slot_ = to;
    turnAll(own.get(), Switch::On);
    turnAll(figure.get(), Switch::On);
}

// ---- What it sounds like

void Car::honk() {
    if (const auto* horn = static_cast<const world::Resource*>(data().horn.get()); horn && acts())
        world.hear(*this, {&horn->data, worldPoint(), {}});
}

void CarSounds::engine(const physics::Car& car, bool later) {
    constexpr float kSlow = 20, kFast = 58;                                // 0x280d04, 0x280d08: the wheels' speed
    constexpr float kLeast = 0.375f;                                       // 0x280d00
    constexpr float kHigher[2][2] = {{10.5f, 48.5f}, {29.5f, 67.5f}};      // 0x2bffe0
    constexpr float kIdle[2] = {0.75f, 0.5f};                              // 0x280cf0
    f32 drive = car.noise.drive;
    if (drive < 0) drive = 0;
    else if (drive > 1) drive = 1;
    f32 fastest, loudest = 0.875;
    if (later) {
        fastest = std::abs(dot(physics::axisX(car.frame->pose.turn), car.frame->speed.linear));
    } else {
        for (const physics::Car::Wheel& w : car.wheels)
            if (std::abs(w.speed) > fastest) fastest = std::abs(w.speed);
    }
    if (car.state == physics::CarState::FromStop || car.state == physics::CarState::FromCruise) {
        if (fastest < 16) fastest = 16;
        loudest = 1.5;
    }
    f32 part[2] = {0, 0};
    if (car.noise.silent) {
    } else if (fastest <= kSlow) {
        part[0] = 1;
    } else if (fastest >= kFast) {
        part[0] = kLeast, part[1] = 1;
    } else {
        const double r = (fastest - kSlow) / (kFast - kSlow);
        part[0] = (1.0 - r * r) * (1.0 - kLeast) + kLeast;
        part[1] = r;
    }
    for (size_t i = 0; i < 2; i++) {
        const auto& [from, to] = kHigher[i];
        const double load = drive * 0.75 + 0.25;
        const double x = fastest <= from ? 0.0 : fastest >= to ? load : (fastest - from) / (static_cast<double>(to) - from) * load;
        follow(enginePitch[i], (1.125 - 0.75) * x + 0.75, 0.5, (0.125 - 0.375) * drive + 0.375);
        follow(engineVolume[i], ((loudest - kIdle[i]) * drive + kIdle[i]) * part[i], 4, (0.5 - 2.0) * drive + 2.0);
    }
}

void CarSounds::tyre(size_t which, const physics::Car& car) {
    const bool heard = which == 0 ? car.noise.slips : car.noise.spins;
    follow(tyres[which], heard && !car.noise.silent ? 1.0 : 0.0, 3, 3);
}

void CarSounds::starting(const physics::Car& car, bool later, bool boost) {
    if (later && car.noise.silent) {
        start = 0;
        return;
    }
    const double next = start - (later ? 2.0 : 1.0) * kStep;
    const f32 goal = boost ? 3.0 : car.noise.starts ? 1.0 : 0.0;
    start = goal > next ? static_cast<double>(goal) : next;
}

void Car::sound() {
    const bool later = world.setup.rules.overdrive();
    const double all = later ? (world.setup.viewsOnScreen < 3 ? 1.0 : 0.75) : (world.setup.viewsOnScreen == 1 ? 1.0 : 0.625);
    const Shared& has = data();
    const auto play = [&](size_t i) {
        world::Heard h{has.sound(i), frame->place().position, frame->speed().linear};
        h.loop = id | static_cast<uint32_t>(i) << 29;
        world.hear(*this, h, pack());
    };
    if (has.sound(Shared::kEngine)) {
        sounds_.engine(car, later);
        for (size_t i = 0; i < 2; i++) {
            if (!has.sound(Shared::kEngine + i)) continue;
            world.setSignal(kLoudness, static_cast<float>(all * sounds_.engineVolume[i]));
            world.setSignal(kPitch, static_cast<float>(all * sounds_.enginePitch[i]));
            play(Shared::kEngine + i);
        }
    }
    constexpr double kLoud[2] = {1.0, 0.75};  // 0x280d20
    for (size_t i = 0; i < 2; i++) {
        if (!has.sound(Shared::kTyre + i)) continue;
        sounds_.tyre(i, car);
        world.setSignal(kTyres, static_cast<float>(sounds_.tyres[i] * (later ? 1.5 : kLoud[i]) * all));
        play(Shared::kTyre + i);
    }
    if (has.sound(Shared::kStarting)) {
        sounds_.starting(car, later, boosted_ == world.stepCount() && later);
        world.setSignal(kStart, car.noise.silent ? 0.0f : static_cast<float>(all * sounds_.start));
        play(Shared::kStarting);
    }
}

void Car::state(world::StateHash& h) const {
    Func::state(h);
    for (const f32 v : {car.power, car.steer, car.thrust, car.reverse, car.tilt, car.steering, car.control.power}) h.add(v);
    for (const physics::Car::Wheel& w : car.wheels) h.add(w.height), h.add(w.angle), h.add(w.speed), h.add(w.mark);
    h.add(car.ground);
    for (const uint8_t v : {static_cast<uint8_t>(car.state), car.since, car.sliding, car.braking, car.control.priority, car.control.time, car.control.passed,
                            car.control.flags, slot_})
        h.add(v);
    h.add(car.touches);
    if (world.setup.rules.overdrive()) {
        h.add(boosted_);
        for (const physics::Car::Wheel& w : car.wheels) h.add(w.edge);
        const physics::Stunts& t = car.stunts;
        for (const int v : {t.up + 0, t.left + 0}) h.add(static_cast<uint32_t>(v));
        for (const bool v : {t.boost, t.doing, t.stood, t.backs}) h.add(v);
        for (const uint8_t v : {t.stock, t.shield, t.shoulder}) h.add(v);
    }
    h.add(driver);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(rtf_car, rerun::funcs::Car::Shared, rerun::funcs::Car);
}

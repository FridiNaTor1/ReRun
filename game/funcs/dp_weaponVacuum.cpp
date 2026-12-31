// The vacuum: draws in whoever comes to its mouth, squeezes them through and spits them out behind its car
#include <algorithm>
#include <vector>

#include "data/disc.h"
#include "funcs/ai.h"
#include "funcs/car.h"
#include "funcs/match_parts.h"
#include "funcs/mount.h"
#include "funcs/pull.h"
#include "funcs/vacuum.h"
#include "funcs/wound.h"
#include "physics/constraints.h"
#include "physics/soft_body.h"
#include "physics/swing.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"
#include "world/match_body.h"
#include "world/picture.h"

namespace rerun::funcs {

void VacuumShared::load(world::Fields& f) {
    Weapon::Shared::load(f);
    f("m1_rearTube", rearTube), f("m1_shrinkTime", shrinkTime), f("m1_startingChipTime", time), f("m1_minChipTime", least), f("m1_pullTime", pullTime);
    f("m1_pullCarMsgs", drawnIn), f("m1_spitCarMsgs", spatOut), f("m1_startChipMsgs", started), f("m1_stopChipMsgs", stopped);
}

namespace {

using physics::CarControl;
using physics::f32;
using physics::SoftBody;
using physics::SoftForm;
using physics::SoftPoints;
using physics::V3;

constexpr uint8_t kPlace = 11;  // rtf_mount: where the tube goes behind a car, and what comes out of it
constexpr float kPi = 3.1415927f, kQuarter = 1.5707964f;

class Vacuum final : public Weapon {
public:
    using Weapon::Weapon;

    void restoreAmmo(float value) override { left_ = value; }
    float capacity() const {
        // HD 0x724a0 and 0x72550, PS2 0x28b0f0. Activation overrides the six seconds in both packs.
        if (world.setup.rules.overdrive()) return common().name == 11 ? 10.0f : 7.0f;
        return data().time;
    }
    Ammo ammo() const override { return {Ammo::Time, left_, capacity()}; }  // 0x98c20
    int killLine() override { return 0x107; }                                // 0x98c40

    void packActive(bool active) override {  // 0x9b290
        if (active) {
            begin();
        } else {
            if (sucks_) stop();
            if (tube_ && tube_->active) tube_->detachLater(true);  // 0x99a60
            car_ = {};
            victims_.clear();
            tube_ = {};
        }
        Weapon::packActive(active);
    }
    void linksChanged() override {
        begin();
        Weapon::linksChanged();
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0x9b180
        if (message.kind == world::MessageKind::SetSwitch) {
            held_ = static_cast<const world::SetSwitch&>(message).value == 1;
            return;
        }
        if (message.kind == world::MessageKind::Damage) {
            const int state = static_cast<const world::Damage&>(message).newState;
            if (!broken_ && (state == 4 || state == 2)) {  // 0x98f80
                broken_ = true;
                if (sucks_) world.send(data().stopped, this, &pack()->rootPack()->root());
            } else if (broken_ && state == 0) {  // 0x98fc0
                broken_ = false;
                if (sucks_) world.send(data().started, this, &pack()->rootPack()->root());
            }
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& contact) override {
        if (contact.otherShape->byte(0x0f) & 0x11 || broken_) return physics::Answer::Ignore;
        world::Pack& whom = *contact.other->owner->pack->rootPack();
        const physics::Frame& root = *whom.root().body;
        using physics::JointKind;
        const JointKind kind = physics::jointOf(root).kind();
        if (kind != JointKind::Free && kind != JointKind::Led && kind != JointKind::FreePoint && kind != JointKind::Player) return physics::Answer::Ignore;
        if (whom.kind() == 8) return physics::Answer::Go;
        // A weapon on its way down to its shelf
        if (!(whom.kind() == 1 && root.body->gravity == 5.0 && root.body->mass == 1024.0)) suck(whom);
        return physics::Answer::Stop;
    }

    void step() override {  // 0x9b100
        if (!sucks_) {
            if (!held_) return;
            start();
        }
        advance();
        if (broken_) return;
        const double left = static_cast<double>(left_) - world.stepLength();
        left_ = static_cast<float>(left);
        // PS2 0x28e0b0 compares the stored counter and includes equality on release.
        const bool minimumSpent = world.setup.rules.overdrive() ? left_ <= until_ : left < until_;
        if (victims_.empty() && ((!held_ && minimumSpent) || left <= 0)) stop();
    }

    void show(world::Picture& picture) const override {  // 0x99610
        if (!sucks_ || broken_) return;
        world::SeenSuction& seen = picture.suctions.emplace_back();
        seen.pack = pack()->id;
        const V3 back = shared->place.position - V3{1, 0, 0};
        const auto see = [&](const auto& in) {
            physics::Axes axes;
            const V3 from = in(back);
            axes[0] = in(back + V3{1, 0, 0}) - from, axes[2] = in(back + V3{0, 0, 1}) - from;
            straighten(axes, 0, 2);
            return world::SeenSuction::Mouth{from, axes[0], axes[1]};
        };
        seen.now = see([&](const V3& p) { return softPoint(*frame->body, p); });
        seen.before = see([&](const V3& p) { return softPointBefore(*frame->body, p); });
    }

    void drop() override {
        Weapon::drop();
        victims_.clear();
        car_ = {}, tube_ = {};
    }
    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(sucks_), h.add(held_), h.add(folds_), h.add(broken_), h.add(left_), h.add(until_), h.add(mount_.position), h.add(mount_.turn), h.add(car_), h.add(tube_);
        for (const Victim& v : victims_) h.add(v.who), h.add(v.since), h.add(v.shotAt), h.add(v.backwards), h.add(v.within), h.add(v.out);
    }

private:
    struct Victim {
        world::Ref<world::Pack> who;
        float since = 0, shotAt = 0;  // +4, +8
        bool backwards = false;       // +c: its back comes first
        bool within = false;          // +d: not seen
        bool out = false;             // +10: on its way out
    };
    // How far everything in it is, for the shapes of the vacuum and its car: 0 or 1
    struct Bulge {
        bool any = false;
        double front = 0, middle = 0, back = 0;
    };
    VacuumShared& data() const { return static_cast<VacuumShared&>(*shared); }
    void tell(world::MessageList& list) {
        const world::Delivery delivery{pack()->root().place(), pack()->root().speed()};
        world.send(list, this, &pack()->rootPack()->root(), &delivery);
    }

    void begin();
    void start();
    void stop();
    void fold();
    void suck(world::Pack& whom);
    void advance();
    void drawIn(Victim& victim, Bulge& bulge);
    void sprayChips(const world::Pack& who);
    bool spitOut(Victim& victim, Bulge& bulge);  // false: it is through
    void blowOut(Victim& victim, double part);   // the same in the later versions, but for the end
    void letGo(world::Pack& whom);

    bool sucks_ = false, held_ = false, folds_ = false, broken_ = false;  // +1c to +1f
    float left_ = 0, until_ = 0;    // +20, +24: seconds that it has; it runs until so many are left
    physics::Pose mount_;           // +28: on the car
    world::Ref<world::Pack> car_;   // +44
    world::Ref<world::Pack> tube_;  // +48
    std::vector<Victim> victims_;   // +4c
};

void Vacuum::begin() {
    if (pack()->isRoot() || car_) return;
    left_ = capacity();  // 0x99d60
    sucks_ = false;
    car_ = pack()->rootPack();
    mount_ = {};
    const bool later = world.setup.rules.overdrive();
    for (const world::Ref<world::Func>& func : car_->funcs) {
        const auto* mount = dynamic_cast<const Mount*>(func.get());
        if (!mount || mount->data().place != kPlace) continue;
        mount_ = mount->shared->place;
        if (later && mount->data().hold == 0)
            if (const auto tube = world::overdriveTube(car_->shared->name())) mount_.position = *tube;
        if (later && data().rearTube.empty()) break;
        if (const world::Ref<world::Pack> made = world.makeBatch(data().rearTube)) {
            tube_ = made;
            made->setPlace(worldPlace());
            made->attachLater(car_->root(), mount_);
        }
        // Its x axis is the way out: PS2 0x28b0f0
        if (later) turnAbout(mount_.turn, 2, kPi), turnAbout(mount_.turn, 1, -kQuarter);
        break;
    }
    // The woodchipper has no tube: out of its own top
    if (later && common().name == 11) mount_ = {pack()->body->place.position + V3{0.68f, 1.1f, 1}, physics::along({0, 1, 2})};
    comeOut(*pack());
    stop();
}

void Vacuum::start() {  // 0x98ea0
    if (!(left_ > 0)) return;
    pack()->standAside(false);
    sucks_ = true;
    until_ = static_cast<float>(static_cast<double>(left_) - data().least);
    tell(data().started);
}

void Vacuum::stop() {  // 0x9afc0
    sucks_ = false;
    pack()->standAside(true);
    if (left_ <= 0) fold();
    tell(data().stopped);
    for (size_t i = 0; i < victims_.size(); i++)
        if (victims_[i].who->active) letGo(*victims_[i].who);
    victims_.clear();
}

void Vacuum::fold() {  // 0x99b30
    if (folds_) return;
    folds_ = true;
    const auto shrinks = [&](world::Pack& what) {
        SoftBody* body = world.space->softBodies().bend(*what.root().body);
        if (!body) return;
        pullToSize(world, *body, {0.01f, 0.01f, 0.01f}, data().shrinkTime, 1, 4);
        spring(*body, {15, 11});
    };
    shrinks(*pack());
    if (tube_ && tube_->active) shrinks(*tube_);
    world.after(data().shrinkTime, {[](world::World&, Object* self, int) {  // 0x99aa0
                                        const auto& vacuum = *static_cast<Vacuum*>(self);
                                        if (vacuum.packInactive || !vacuum.pack()) return;
                                        vacuum.pack()->detachLater(true);
                                        if (vacuum.tube_ && vacuum.tube_->active) vacuum.tube_->detachLater(true);
                                    },
                                    this, 0});
}

void Vacuum::suck(world::Pack& whom) {  // 0x9add0
    if (!sucks_ || !(left_ > 0)) return;
    if (world.setup.rules.overdrive() && (world.inhibitDamage || shielded(whom))) return;
    world.space->softBodies().bendAsOne(*whom.root().body);
    whom.standAside(true);
    whom.setDamage(2);
    if (Car* car = carOf(whom)) car->takeOver(1e6, 2, CarControl::kStiff | CarControl::kDisableDriving | CarControl::kDisableStickiness | CarControl::kDisableFlightStabilizer);
    tell(data().drawnIn);
    Victim& victim = victims_.emplace_back();
    victim.who = &whom;
    victim.since = world.time();
    const V3 mine = physics::axisX(pack()->root().place().turn), its = physics::axisX(whom.root().place().turn);
    victim.backwards = static_cast<double>(its.x) * mine.x + static_cast<double>(its.y) * mine.y + static_cast<double>(its.z) * mine.z < 0;
    world.shakePad(&whom, 0.5f, 0.2f, 0.25f, 8);
}

void Vacuum::letGo(world::Pack& whom) {  // 0x98bc0
    whom.setDamage(0);
    whom.standAside(false);
    whom.hidden = false;
    world.space->softBodies().bendAsData(*whom.root().body);
    if (Car* car = carOf(whom)) car->takeOver(0, 2, 0);
}

// Into the mouth: narrow as this, and whole the nearer it is. The later versions' is half as narrow and sooner so (PS2 0x28d390)
void squash(world::World& world, const world::Pack& who, bool backwards, double part) {  // 0x99170
    SoftBody& body = world.space->softBodies().force(*who.root().body);
    SoftPoints points = body.rest({0, SoftForm::Curved});
    const V3& half = world.space->softBodies().shape(*who.root().body)->half;
    const bool later = world.setup.rules.overdrive();
    const f32 high = std::min({static_cast<double>(half.y), static_cast<double>(half.z), later ? 0.25 : 0.5});
    double wide = std::min(static_cast<double>(half.x), 1.0);
    if (!backwards) wide = -wide;
    std::array<V3, 7> to;
    const size_t first = backwards ? 4 : 0, last = 4 - first;
    for (size_t i = 0; i < 3; i++) to[first + i] = {wide, 0, 0};
    to[3] = {wide * 0.75, 0, 0};
    to[last] = {wide * 0.5, -high, -high}, to[last + 1] = {wide * 0.5, high, -high}, to[last + 2] = {wide * 0.5, 0, high};
    const f32 left = 1.0 - (later ? part * 1.25 : part);
    const double rest = later ? static_cast<double>(left) * left : (1.0 - f32(part)) * (1.0 - f32(part));
    for (size_t i = 0; i < 7; i++) {
        const V3 &from = points.at[i], &end = to[i];
        const f32 z = static_cast<double>(from.z) - end.z;
        const f32 x = (static_cast<double>(from.x) - end.x) * rest, y = (static_cast<double>(from.y) - end.y) * rest;
        points.at[i] = {static_cast<double>(x) + end.x, static_cast<double>(y) + end.y, z * rest + end.z};
    }
    if (!later) swell(body, 4, 4, 1);
    body.pullTo(points, later ? 12 : 9, 1);
}

// Out of the tube: one end after the other gets its size
void unroll(world::World& world, const world::Pack& who, float part) {  // 0x98d20
    SoftBody& body = world.space->softBodies().force(*who.root().body);
    SoftPoints points = body.rest({0, SoftForm::Curved});
    for (size_t i = 0; i < 7; i++) {
        V3& p = points.at[i];
        if (i < 3) p = {p.x * 0.125, 0, 0};
        if (i > 3) p = {p.x * 0.125, static_cast<double>(part) * p.y * 0.25, static_cast<double>(part) * p.z * 0.25};
    }
    swell(body, 4, 4, 1);
    body.pullTo(points, 18, 1);
}

// PS2 0x28b850: while the woodchipper feeds, four bits a step of whoever is in it. Only for the eye: the match's dice stay out of it
void Vacuum::sprayChips(const world::Pack& who) {
    constexpr V3 kOutlet{0.68f, 1.1f, 1};
    constexpr world::Bursts::Sizes kSizes{1, 3, 3, 2};
    const physics::Frame& root = *frame->body;
    if (std::ranges::none_of(world.cameras, [&](const auto& c) { return c->sees(root.pose.position, 64, world.cameraNearness()); })) return;
    std::vector<std::string> own;
    if (const auto* car = dynamic_cast<const world::CarParts*>(who.kind() == 6 ? who.find("dp_CustomCar", false) : nullptr)) car->chips(own);
    const pita::Pack* chip = own.empty() ? nullptr : world.data().shownBy(own.front());
    if (!chip) chip = world.data().shownBy("dw_WoodchipFowlMouth");
    if (!chip) return;
    world::Random& dice = world.bursts.dice();
    const auto between = [&](double least, double most) { return dice.next() * static_cast<double>(3.051851e-05f) * (most - least) + least; };
    const physics::Pose from{softPoint(root, kOutlet), multiply(root.pose.turn, mount_.turn)};
    for (int i = 0; i < 4; i++) {
        const double ahead = between(3, 4), aside = between(-1.5, 1.5), up = between(-1.5, 1.5);
        const double x = between(-2, 2), y = between(-2, 2), z = between(-2, 2);
        world.bursts.debris(world, *chip, from, {rotate(from.turn, V3{ahead, aside, up}) + root.speed.linear, {x, y, z}}, 1, kSizes);
    }
}

void Vacuum::drawIn(Victim& victim, Bulge& bulge) {
    world::Pack& who = *victim.who;
    bulge.any = true;
    const f32 part = (static_cast<double>(world.time()) - victim.since) / data().pullTime;
    if (part > 0.375) bulge.front = 1;
    if (part > 0.625) bulge.middle = 1;
    physics::Pose to = worldPlace();
    const f32 far = (1.0 - part) * 1.75;
    const V3 ahead = axisX(to.turn);
    const f32 up = ahead.z * far;
    to.position = {ahead.x * far + to.position.x, ahead.y * far + to.position.y, static_cast<double>(up) + to.position.z};
    if (victim.backwards) turnAbout(to.turn, 2, kPi);
    const physics::Motion with = worldSpeed();
    physics::Frame& root = *who.root().body;
    const double frequency = world.setup.rules.overdrive() ? 12 : 8;  // PS2 0x28b850, HD 0x733d0
    const V3 turn = axisAngle(turnOver(root.pose.turn, to.turn));
    physics::pushInWorld(root, {physics::springPull(to.position - root.pose.position, root.speed.linear - with.linear, frequency, 1), physics::springPull(turn, root.speed.angular - with.angular, frequency, 1)}, 4);
    squash(world, who, victim.backwards, part);
    if (world.setup.rules.overdrive() && common().name == 11) sprayChips(who);
    if (!(part >= 1)) return;

    victim.shotAt = world.time();
    if (world.setup.rules.overdrive()) victim.shotAt += world.stepLength();  // the first step out is its start
    victim.out = true;
    who.hidden = true;
    victim.within = true;
    const bool chips = world.setup.rules.overdrive() && common().name == 11;
    if (!chips) {
        auto* mine = dynamic_cast<world::FlagCarrier*>(car_->find("rh_flagHandler", false));
        if (auto* flags = dynamic_cast<world::FlagCarrier*>(who.find("rh_flagHandler", false)))
            for (int count = std::min(flags->flagsCarried(), world.setup.rules.overdrive() ? 1 : 4); count > 0; count--) flags->loseFlag(mine, false);  // later versions: one each time
    }
    if (world.setup.rules.overdrive()) {  // HD 0x74458, PS2 0x28b850
        const auto finish = [&] {
            if (!chips || !chipCar(*this, who)) return false;
            wreckEvent(who, car_.get());
            return true;
        };
        if (!wound(who, {chips ? 0.8 : 0, 4, car_.get(), this}, finish)) who.hidden = false;
        else if (!chips) who.throwOff(true, false);  // its weapon goes, too; the woodchipper leaves it
    } else {
        who.setDamage(0);
        who.setDamage(3, car_.get(), this, 10);
        who.throwOff(true, false);
    }
    tell(data().spatOut);
}

// PS2 0x28b850 and 0x28d6e0, HD 0x733d0: the tube points up however its car leans. Set down once inside its mouth, all of it at its rear end,
// it is pushed out along the tube and unrolls from there
void Vacuum::blowOut(Victim& victim, double part) {
    world::Pack& who = *victim.who;
    physics::Frame& root = *who.root().body;
    const world::Frame& car = car_->root();
    const auto shape = world.space->softBodies().shape(root);
    const double rear = static_cast<double>(shape->centre.x) - shape->half.x;
    physics::Pose to = car.place();
    to.position = rotate(to.turn, mount_.position) + to.position;
    swingUp(to.turn, {0, 0, 1});
    to.turn = multiply(to.turn, mount_.turn);
    to.position = to.position + axisX(to.turn) * ((victim.within ? -0.25 : part * 3.0) - world::overdriveRear(who.shared->name(), rear));
    const physics::Motion with{physics::speedAt(*car.body, to.position), car.speed().angular};
    SoftBody& body = world.space->softBodies().force(root);
    if (victim.within) {
        victim.within = false;
        who.setSpeed(with);  // before the place: that settles both
        who.setPlace(to);
        who.standAside(false);
        world.space->ignore(*who.body, *car_->body, 0.75);
        who.hidden = false;
        body.scale({1.0 / 256, 1.0 / 256, 1.0 / 256}, {rear, 0, 0});
    } else {
        const V3 turn = axisAngle(turnOver(root.pose.turn, to.turn));
        const physics::FrameData& whole = physics::wholeBody(root);
        physics::Motion pull{physics::springPull(to.position - root.pose.position, root.speed.linear - with.linear, 8, 1), physics::springPull(turn, root.speed.angular - with.angular, 8, 1)};
        pull.linear = (pull.linear - world.gravity()) * static_cast<double>(whole.bundledMass), pull.angular = pull.angular * static_cast<double>(whole.bundledInertia);
        world.space->push(root, pull);
    }
    if (part >= 1) return;
    SoftPoints points = body.rest({0, SoftForm::Curved});
    const f32 from = points.at[0].x;
    for (size_t i = 0; i < 7; i++) {
        V3& p = points.at[i];
        if (i < 3) p = {p.x, 0, 0};
        else p.x = from + part * (p.x - from);
        if (i > 3) p.y = part * p.y * 0.25, p.z = part * p.z * 0.25;
    }
    body.pullTo(points, 18, 1);
}

bool Vacuum::spitOut(Victim& victim, Bulge& bulge) {
    world::Pack& who = *victim.who;
    const bool later = world.setup.rules.overdrive();
    const f32 part = (static_cast<double>(world.time()) - victim.shotAt) / (later ? 0.25 : data().pullTime);  // PS2 0x28b850
    if (part < 0.5) bulge.back = 1, bulge.any = true;
    if (later) {
        blowOut(victim, part);
        if (part < 1) return true;
        if (who.player)
            if (auto* ai = dynamic_cast<Ai*>(car_->find("rtf_ai", false))) ai->giveUp(who);
        letGo(who);
        return false;
    }
    if (part >= 0.175f && victim.within) {
        victim.within = false;
        who.standAside(false);
        world.space->ignore(*who.body, *car_->body, data().pullTime + 0.5);
        who.hidden = false;
    }
    physics::Pose to = multiply(car_->root().place(), mount_);
    to.position = rotate(to.turn, {0, 0, part * 3.0 + 0.75}) + to.position;
    turnAbout(to.turn, 2, kPi);
    turnAbout(to.turn, 1, -kQuarter);
    const V3 turning = car_->root().speed().angular;
    const V3 moving = physics::speedAt(*car_->root().body, to.position);
    physics::Frame& root = *who.root().body;
    const double frequency = victim.within ? 24 : 8;
    const V3 turn = axisAngle(turnOver(root.pose.turn, to.turn));
    physics::Motion pull{physics::springPull(to.position - root.pose.position, root.speed.linear - moving, frequency, 1), physics::springPull(turn, root.speed.angular - turning, frequency, 1)};
    if (victim.within) {
        physics::pushInWorld(root, pull, 4);
    } else {
        const physics::FrameData& whole = physics::wholeBody(root);
        pull.linear = (pull.linear - world.gravity()) * static_cast<double>(whole.bundledMass), pull.angular = pull.angular * static_cast<double>(whole.bundledInertia);
        world.space->push(root, pull);
    }
    if (part < 1) {
        unroll(world, who, part);
        return true;
    }
    if (who.player)
        if (auto* ai = dynamic_cast<Ai*>(car_->find("rtf_ai", false))) ai->giveUp(who);
    letGo(who);
    return false;
}

void Vacuum::advance() {  // 0x9a0b0
    Bulge bulge;
    for (size_t i = victims_.size(); i-- > 0;) {
        Victim& victim = victims_[i];
        bool stays = victim.who->active && !(world.setup.rules.overdrive() && victim.who->damage == 5);
        if (stays) {
            if (world::Camera* camera = world.cameraOf(victim.who.get())) camera->standStill(2);
            if (victim.out) stays = spitOut(victim, bulge);
            else drawIn(victim, bulge);
        }
        if (!stays) victims_.erase(victims_.begin() + static_cast<std::ptrdiff_t>(i));
    }
    physics::SoftBodies& soft = world.space->softBodies();
    physics::Frame& under = *car_->root().body;
    SoftPoints by{{0, SoftForm::Curved}, std::vector<V3>(7)};
    const bool later = world.setup.rules.overdrive(), chips = later && common().name == 11;
    if (bulge.any && !chips) {
        if (SoftBody* car = soft.bend(under)) {
            const f32 much = soft.shape(under)->half.x * 0.25;
            swell(*car, 2, 6, 1);
            const double back = much * bulge.back, front = much * bulge.front;
            by.at[2].z = back, by.at[0].y = -back * 0.325f, by.at[1].y = back * 0.325f;
            by.at[3].z = much * bulge.middle;
            by.at[6].z = front, by.at[4].y = -front * 0.325f, by.at[5].y = front * 0.325f;
            push(*car, by);
        }
        if (SoftBody* own = soft.bend(*frame->body)) {
            swell(*own, 4, 6, 0.75);
            own->grow({1, 1.75f, 1.25f});
        }
        world.shakePad(pack(), 0.75f, 0.5f, 0.125f, 6);
        return;
    }
    if (!sucks_ || broken_ || !(victims_.empty() || (later && bulge.any))) return;
    world.shakePad(pack(), 0, 0.4f, 0.125f, 5);
    if (later) {  // PS2 0x28b850: three times to and fro in a beat, longer as it gets thinner, and its car more while the woodchipper has something
        const auto sixth = static_cast<uint32_t>(static_cast<int32_t>(static_cast<double>(world.beat.count()) * 6.0 + 0.5));
        const double beat = (sixth & 1) - 0.5;
        if (SoftBody* car = soft.bend(under)) {
            const f32 much = (bulge.any ? 1.5 : 1.0) * soft.shape(under)->half.x * 0.125;
            swell(*car, 2, 10, 0.5);
            const f32 up = much * beat, aside = beat * much * (static_cast<double>(((sixth >> 3) * 0x343fd + 0x269ec3) >> 3 & 3) - 1.5) * 0.25;
            by.at[6].z = up, by.at[3].z = -up, by.at[6].y = aside, by.at[3].y = -aside;
            push(*car, by);
        }
        if (SoftBody* own = soft.bend(*frame->body)) {
            const f32 size = sixth & 1 ? 1.375 : 0.875, thin = 1.0 / size;
            swell(*own, 4, 10, 0.75);
            own->grow({thin, thin, size * size});
        }
        return;
    }
    const f32 beat = static_cast<double>(world.ticks() >> 3 & 1);
    if (SoftBody* car = soft.bend(under)) {
        const f32 much = soft.shape(under)->half.x * static_cast<double>(0.2f);
        swell(*car, 2, 8, 1);
        const double way = (beat - 0.5) * much;
        by.at[6].z = way * 0.5, by.at[3].z = -way;
        push(*car, by);
    }
    if (SoftBody* own = soft.bend(*frame->body)) {
        const f32 size = beat * 0.5 + 1.0;
        swell(*own, 4, 8, 1);
        own->grow({1, size, size});
    }
}

}  // namespace
world::Func* makeVacuum(world::World& world) { return new Vacuum(world); }

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_weaponVacuum, rerun::funcs::VacuumShared, rerun::funcs::Vacuum);
}

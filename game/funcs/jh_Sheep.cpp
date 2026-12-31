// The sheep of the pens in SP2 and DS2. Inside their pen they keep apart, flee from cars and go for the gap as soon as a fence is gone; outside
// they follow the paths of their pack in flocks. They hop now and then, and a hard hit sends them flying, with a cry or without.
#include <algorithm>
#include <cmath>
#include <vector>

#include "funcs/arena.h"
#include "funcs/chance.h"
#include "funcs/corral.h"
#include "funcs/match_parts.h"
#include "funcs/path_controller.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/note.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Around {
    float middle = 0, spread = 0;
};
struct Range {
    float least = 0, most = 0;
};

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    Range speed, turning;                                                   // +34, +3c: calm, and in fear
    float upright = 0;                                                      // +44
    V3 damping, turnDamping;                                                // +48, +54
    float climbs = 0;                                                       // +60: degrees; what is steeper is no ground
    float toPath = 0, toFlock = 0, apart = 0, fromCars = 0, toGap = 0;      // +64 to +74: how much each way counts
    float gathered = 0, flock = 0, crowd = 0, fear = 0;                     // +78 to +84: distances
    float stuns = 0, punts = 0;                                             // +88: an acceleration; +8c: a speed
    float controlAfter = 0;                                                 // +90: on the ground, or without it
    float jumpChance = 0;                                                   // +94: in a second
    Around jumpSpeed;                                                       // +98
    int32_t jumps = 0, jumpsLess = 0;                                       // +a0, +a4
    float jumpDelay = 0;                                                    // +a8
    struct Motion {
        int32_t keyFrames = 0;
        float scale = 0, length = 0;
    } walk, jump, fly;                                                      // +ac to +d0
    int32_t signal = 0;                                                     // +b8
    Around bleats;                                                          // +d4
    float cries = 0;                                                        // +dc: a chance
    Ref<Object> bleat[3], hitCar, cry;                                      // +e0 to +100
    void load(Fields& f) override {
        f("m1_minForwardSpeed", speed.least), f("m1_maxForwardSpeed", speed.most);
        f("m1_minTurnSpeed", turning.least), f("m1_maxTurnSpeed", turning.most), f("m1_stabilizeSpeed", upright);
        f("m1_linDamping", damping), f("m1_angDamping", turnDamping), f("m1_maxClimbAngle", climbs);
        f("m1_pathScale", toPath), f("m1_flockScale", toFlock), f("m1_decrowdScale", apart), f("m1_fleeScale", fromCars), f("m1_escapeScale", toGap);
        f("m1_minFlockRadius", gathered), f("m1_maxFlockRadius", flock), f("m1_decrowdRadius", crowd), f("m1_fleeRadius", fear);
        f("m1_stunThreshold", stuns), f("m1_puntThreshold", punts), f("m1_controlChangeTime", controlAfter);
        f("m1_jumpChance", jumpChance), f("m1_jumpSpeed", jumpSpeed.middle), f("m1_jumpSpeedOffset", jumpSpeed.spread);
        f("m1_jumpCount", jumps), f("m1_jumpCountOffset", jumpsLess), f("m1_jumpDelay", jumpDelay);
        f("m1_walkAnimKeyFrameId", walk.keyFrames), f("m1_jumpAnimKeyFrameId", jump.keyFrames), f("m1_flyAnimKeyFrameId", fly.keyFrames);
        f("m1_animSignalId", signal);
        f("m1_walkAnimGsvScale", walk.scale), f("m1_jumpAnimTimeScale", jump.scale), f("m1_flyAnimTimeScale", fly.scale);
        f("m1_walkAnimTime", walk.length), f("m1_jumpAnimTime", jump.length), f("m1_flyAnimTime", fly.length);
        f("m1_bleetDelay", bleats.middle), f("m1_bleetDelayOffset", bleats.spread), f("m1_cryChance", cries);
        f("m1_bleetSound", bleat[0]), f("m1_bleetSoundB", bleat[1]), f("m1_bleetSoundC", bleat[2]), f("m1_hitCarSound", hitCar), f("m1_crySound", cry);
    }
};

class Sheep;

// What all sheep know together (0x296184, 0x296188, 0x2babb4, 0x2babb0)
struct Herd final : Note {
    std::vector<Sheep*> sheep;     // in the order in which they came; each takes itself off
    std::vector<Weak<Pack>> cars;  // those that were there when the first sheep came
    Weak<Func> corral;
    bool begun = false;
    void state(StateHash& h) const override {
        h.add(static_cast<uint32_t>(sheep.size())), h.add(begun);
        for (const Weak<Pack>& car : cars) h.add(car ? car->id : 0u);
    }
};

class Sheep final : public Func, public Herded {
public:
    using Func::Func;

    bool stands() const override { return on_ && onGround_ && !stunned_; }
    V3 ground() const override { return up_; }

    void drop() override { leave(), paths_ = {}, Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on_), h.add(control_), h.add(onGround_), h.add(touched_), h.add(jumping_), h.add(stunned_);
        h.add(static_cast<uint32_t>(motion_)), h.add(left_), h.add(landed_), h.add(jumps_), h.add(jumped_);
        h.add(way_), h.add(fear_), h.add(up_), h.add(ground_), h.add(phase_), h.add(length_);
    }

    void packActive(bool active) override {  // 0xd96b0
        if (active) world.after(0.1f, {[](World&, Object* self, int) { static_cast<Sheep*>(self)->begin(); }, this, 0});
        else leave();
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Damage) {
            const int state = static_cast<const Damage&>(message).newState;
            if (!stunned_ && state == 4) control_ = false, stunned_ = true;
            else if (stunned_ && state == 0) stunned_ = false;
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {  // 0xd7900
        if (c.otherShape->byte(0x0f) & 0x10) return physics::Answer::Go;
        const Pack& other = *c.other->pack->owner->rootPack();
        const Shared& s = data();
        if (c.speed > s.punts) {
            if (other.kind() == 6) play(s.hitCar);
            if (funcs::part(world.random) <= s.cries) play(s.cry);
            leap();
        }
        const double z = c.normal.y * 0.0 + c.normal.x * 0.0 + c.normal.z;
        if (other.body->contactClass == 3 && physics::arcTangent(std::sqrt((1.0 + z) * (1.0 - z)), z) < s.climbs * static_cast<double>(0.017453292f)) {
            ground_ = c.normal + ground_;
            touched_ = true;
        }
        return Func::contact(c);
    }

    void step() override {  // 0xd8e00
        if (!on_ || stunned_) return;
        const Shared& s = data();
        physics::Frame& body = *frame->body;
        if (touched_) {
            if (!onGround_) landed_ = world.time(), onGround_ = true;
            if (!control_) {
                funcs::dampen(*world.space, body, s.damping, s.turnDamping);
                if (s.controlAfter <= static_cast<double>(world.time()) - landed_) control_ = true;
            }
            touched_ = false;
        } else {
            if (onGround_) left_ = world.time(), onGround_ = false;
            if (control_ && s.controlAfter <= static_cast<double>(world.time()) - left_) control_ = false;
        }
        animate();
        if (!control_) return;
        const V3 pushed = physics::jointOf(root()).acceleration().linear;
        if (pushed.x * pushed.x + pushed.y * pushed.y + pushed.z * pushed.z >= stuns_) {
            control_ = false;
            return;
        }
        const Herd& herd = world.notes.get<Herd>();
        const auto* corral = dynamic_cast<const Corral*>(herd.corral.get());
        if (corral && corral->acts() && corral->inside(worldPoint())) choosePenned(herd, *corral);
        else chooseFree(herd);
        if (!jumping_ && onGround_) {
            const double chance = funcs::part(world.random);
            if (1.0 - static_cast<double>(world.stepLength()) * s.jumpChance <= chance) {
                jumping_ = true;
                jumps_ = s.jumps - funcs::whole((world.random.next() * static_cast<double>(-6.103702e-05f) + 1.0) * s.jumpsLess);
            }
        }
        go();
        standUp();
        funcs::dampen(*world.space, body, s.damping, s.turnDamping);
    }

private:
    enum class Motion : uint32_t { None, Walk, Jump, Fly };

    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    physics::Frame& root() const { return *pack()->root().body; }
    void play(const Ref<Object>& sound) {
        if (const auto* one = dynamic_cast<const Resource*>(sound.get())) world.hear(*this, {&one->data, worldPoint(), {}});
    }

    void begin() {  // 0xd9350
        if (packInactive) return;
        Herd& herd = world.notes.get<Herd>();
        if (!herd.begun) {
            herd.begun = true;
            for (const Ref<Pack>& each : world.active) {
                Pack* pack = each->rootPack();
                if (pack->kind() == 6) herd.cars.push_back(pack);
                else if (Func* corral = pack->find("jh_KOCorralController", false)) herd.corral = corral;
            }
        }
        on_ = true;
        play(Motion::Fly);
        control_ = touched_ = onGround_ = jumping_ = false;
        left_ = landed_ = jumped_ = 0;
        up_ = {0, 0, 1};
        ground_ = {};
        paths_ = dynamic_cast<PathController*>(pack()->find("jh_PathController", false));
        herd.sheep.push_back(this);
        const Shared& s = data();
        bleatLater();
        stunned_ = false;
        gathered_ = square(s.gathered), flock_ = square(s.flock), crowd_ = square(s.crowd), feared_ = square(s.fear), stuns_ = square(s.stuns);
    }
    static f32 square(float x) { return static_cast<double>(x) * x; }

    void leave() {  // 0xd95d0
        on_ = false;
        Herd& herd = world.notes.get<Herd>();
        if (const auto at = std::find(herd.sheep.begin(), herd.sheep.end(), this); at != herd.sheep.end()) herd.sheep.erase(at);
        if (herd.sheep.empty()) herd.begun = false, herd.cars.clear();
    }

    void bleatLater() {
        const Shared& s = data();
        world.after(static_cast<float>(funcs::aside(world.random) * s.bleats.spread + s.bleats.middle),
                    {[](World&, Object* self, int) { static_cast<Sheep*>(self)->bleat(); }, this, 0});
    }
    void bleat() {  // 0xd7360
        if (packInactive) return;
        const Shared& s = data();
        const int which = funcs::whole(world.random.next() * static_cast<double>(9.155553e-05f));
        if (which == 0) play(s.bleat[0]);  // and the third as well
        play(s.bleat[which == 1 ? 1 : 2]);
        bleatLater();
    }

    void play(Motion motion) {  // 0xd7490, 0xd74c0, 0xd74f0
        const Shared& s = data();
        const Shared::Motion& to = motion == Motion::Walk ? s.walk : motion == Motion::Jump ? s.jump : s.fly;
        motion_ = motion;
        phase_ = 0;
        length_ = to.length;
        funcs::showKeyFrames(*pack(), to.keyFrames);
    }
    void turnRound(double phase) {
        phase_ = static_cast<float>(phase - static_cast<double>(funcs::whole(phase / length_ - 0.5)) * length_);
    }
    void animate() {  // 0xd76c0
        const Shared& s = data();
        if (!control_) {
            if (motion_ != Motion::Fly) play(Motion::Fly);
            turnRound(static_cast<double>(world.time()) * s.fly.scale);
        } else if (onGround_) {
            if (motion_ != Motion::Walk) play(Motion::Walk);
            const V3 v = worldSpeed().linear;
            turnRound(std::sqrt(v.y * v.y + v.x * v.x) * s.walk.scale + phase_);
        }
        if (motion_ == Motion::Jump) {
            const double phase = (static_cast<double>(world.time()) - jumped_) * s.jump.scale;
            phase_ = static_cast<float>(phase);
            if (phase > length_) play(Motion::Walk);
        }
        pack()->setSignal(s.signal >= 0 && s.signal <= 3 ? s.signal + 1 : 0, phase_);
    }

    // Away from the cars that are near; `fear_` counts how near
    V3 flee(const Herd& herd) {
        const Shared& s = data();
        V3 away;
        fear_ = 0;
        for (const Weak<Pack>& car : herd.cars) {
            if (!car) continue;  // the original keeps cars that are gone
            const V3 own = worldPoint(), at = car->root().place().position;
            const double y = static_cast<double>(at.y) - own.y;
            const f32 x = at.x - own.x, z = at.z - own.z;
            const double far = y * y + z * z + x * x;
            if (!(far <= feared_)) continue;
            const f32 near = 1.0 - far / feared_;
            V3 way(x, y, z);
            physics::normalize(way);
            const f32 up = way.z * s.fromCars;
            away.x = away.x - f32(way.x * s.fromCars * near);
            away.y = away.y - way.y * s.fromCars * near;
            away.z = away.z - up * near;
            fear_ = static_cast<float>(static_cast<double>(near) + fear_);
        }
        return away;
    }

    void choosePenned(const Herd& herd, const Corral& corral) {  // 0xd8a00
        const Shared& s = data();
        const V3 away = flee(herd);
        V3 apart;
        for (const Sheep* other : herd.sheep) {
            if (other == this) continue;
            const V3 own = worldPoint(), at = other->worldPoint();
            const double x = static_cast<double>(at.x) - own.x, z = static_cast<double>(at.z) - own.z;
            const f32 y = at.y - own.y, up = z;
            if (x * x + y * y + z * z <= crowd_) apart = {apart.x - x, apart.y - y, apart.z - up};
        }
        if (apart.z * apart.z + apart.y * apart.y + apart.x * apart.x > 0.0) physics::normalize(apart);
        V3 out;
        if (!corral.whole) {
            const V3 own = worldPoint();
            out = corral.gap(own) - own;
            fear_ = 1;
        }
        const f32 y = out.y * s.toGap, besideX = apart.x * s.apart + away.x, besideY = apart.y * s.apart + away.y;
        way_ = {out.x * s.toGap + besideX, static_cast<double>(besideY) + y, 0};
    }

    void chooseFree(const Herd& herd) {  // 0xd83d0
        const Shared& s = data();
        const V3 away = flee(herd);
        V3 apart, together, middle;
        int near = 0;
        for (const Sheep* other : herd.sheep) {
            if (other == this) continue;
            const V3 own = worldPoint(), at = other->worldPoint();
            const double x = static_cast<double>(at.x) - own.x, z = static_cast<double>(at.z) - own.z;
            const f32 y = at.y - own.y;
            const double far = y * y + z * z + x * x;
            if (far <= crowd_) apart = apart - V3(x, y, z);
            if (far <= flock_) middle = middle + at, near++;
        }
        if (near > 0) {
            middle = middle * (1.0 / near);
            const V3 own = worldPoint();
            const double y = static_cast<double>(middle.y) - own.y;
            const f32 x = middle.x - own.x, z = middle.z - own.z;
            if (!(x * x + y * y + z * z < gathered_)) together = {x, y, z}, physics::normalize(together);
        }
        if (apart.y * apart.y + apart.z * apart.z + apart.x * apart.x > 0.0) physics::normalize(apart);
        V3 on;
        if (paths_) {
            const V3 soon = worldSpeed().linear + worldPoint();
            const PathController::Nearest nearest = paths_->nearest(soon);
            paths_->index = nearest.index, paths_->part = nearest.part;
            const Path& path = *paths_->paths[static_cast<size_t>(nearest.index)];
            const double from = path.from->data().halfWidth;
            const f32 wide = (path.to->data().halfWidth - from) * nearest.part + from;
            const V3& at = nearest.place.position;
            V3 off(soon.x - at.x, soon.y - at.y, 0);
            if (static_cast<double>(wide) * wide < off.x * off.x + off.y * off.y + off.z * off.z) {  // beside it: back to its edge
                physics::normalize(off);
                const V3 edge(wide * off.x + at.x, wide * off.y + at.y, static_cast<double>(f32(wide * off.z)) + at.z);
                on = edge - worldPoint();
                physics::normalize(on);
            }
        }
        const f32 pathY = on.y * s.toPath, x = f32(together.x * s.toFlock + away.x) + apart.x * s.apart;
        const f32 y = (together.y * s.toFlock + away.y) + apart.y * s.apart;
        way_ = {on.x * s.toPath + x, static_cast<double>(y) + pathY, 0};
    }

    void go() {  // 0xd7f80
        const Shared& s = data();
        V3 way = way_;
        if (way.x * way.x + way.y * way.y + way.z * way.z <= 0.0) {
            jumping_ = false;
            return;
        }
        physics::normalize(way);
        const float fear = std::clamp(fear_, 0.0f, 1.0f);
        const physics::Q4 now = worldPlace().turn, to = physics::bringZThenX(up_, way);
        f32 speed = (static_cast<double>(s.speed.most) - s.speed.least) * fear + s.speed.least;
        const V3 ahead = physics::axisX(now);
        if (onGround_) speed = speed - frame->body->body->gravity * std::max<double>(ahead.z, 0.0) * world.gravity().z;  // uphill it pushes harder
        const f32 turning = (static_cast<double>(s.turning.most) - s.turning.least) * fear_ + s.turning.least;
        const V3 turn = physics::axisAngle(physics::turnOver(now, to));
        const physics::FrameData& whole = physics::wholeBody(root());
        const double force = static_cast<double>(speed) * whole.bundledMass, twist = static_cast<double>(whole.bundledInertia) * turning;
        world.space->push(root(), {ahead * force, turn * twist});
        if (!jumping_ || !onGround_) return;
        if (jumps_ < 0) {
            jumping_ = false;
        } else if (s.jumpDelay <= static_cast<double>(world.time()) - jumped_) {
            jumps_--;
            leap();
            jumped_ = world.time();
            play(Motion::Jump);
        }
    }
    void leap() {
        const Shared& s = data();
        const f32 speed = funcs::aside(world.random) * s.jumpSpeed.spread + s.jumpSpeed.middle;
        world.space->push(root(), {{0, 0, static_cast<double>(physics::wholeBody(root()).bundledMass) * speed * frame->body->body->gravity}, {}});
    }

    void standUp() {  // 0xd8200
        if (ground_.x * ground_.x + ground_.y * ground_.y + ground_.z * ground_.z > 0.0) up_ = ground_, physics::normalize(up_);
        ground_ = {};
        funcs::turnUp(*world.space, root(), up_, data().upright);
    }

    Weak<PathController> paths_;        // +14
    bool on_ = false;                   // +18
    Motion motion_ = Motion::None;      // +1c
    bool control_ = false;              // +22: else it is thrown about
    float left_ = 0, landed_ = 0;       // +24, +28: the ground, when
    bool onGround_ = false;             // +2c
    bool touched_ = false;              // +2d: ground in this step
    bool jumping_ = false;              // +2e
    int32_t jumps_ = 0;                 // +30: still to do
    float jumped_ = 0;                  // +34: when
    V3 way_;                            // +38: where it wants to go
    float fear_ = 0;                    // +44
    V3 up_{0, 0, 1};                    // +48
    V3 ground_;                         // +54: normals of what it stands on, together
    float phase_ = 0, length_ = 0;      // +60, +64: seconds of the motion
    bool stunned_ = false;              // +68
    f32 gathered_, flock_, crowd_, feared_, stuns_;  // +6c to +78, +80: squared
};

}  // namespace

RERUN_FUNC(jh_Sheep, Shared, Sheep);

}  // namespace rerun::world

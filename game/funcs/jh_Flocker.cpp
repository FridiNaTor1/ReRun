// Wisps (0x102f60): each flies away from cars, to its goal or after the one that it chases, with the others and not too near to them.
#include "funcs/flocker.h"

#include <algorithm>
#include <cmath>

#include "funcs/arena.h"
#include "physics/constraints.h"
#include "physics/space.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {

using physics::f32;
using physics::V3;

namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float slowest = 0, fastest = 0, turnsSlowest = 0, turnsFastest = 0;                             // +34 to +40
    float target = 0, flee = 0, flock = 0, decrowd = 0, align = 0, track = 0;                       // +44 to +58
    float targetFrom = 0, targetTo = 0, fleeFrom = 0, crowdedNear = 0, crowded = 0;                 // +5c, +60, +64, +70, +74
    float targetUrgency = 0, trackUrgency = 0;                                                      // +78, +80
    bool fromCars = false;                                                                          // +84
    V3 beside;                                                                                      // +88
    float ahead = 0;                                                                                // +94: of the chased one's speed
    void load(Fields& f) override {
        float flockFrom = 0, flockTo = 0, threat = 0;  // +68, +6c, +7c: nothing uses them
        f("m1_forwardMinSpeed", slowest), f("m1_forwardMaxSpeed", fastest), f("m1_turnMinSpeed", turnsSlowest), f("m1_turnMaxSpeed", turnsFastest);
        f("m1_targetScale", target), f("m1_fleeScale", flee), f("m1_flockScale", flock), f("m1_decrowdScale", decrowd), f("m1_alignmentScale", align);
        f("m1_trackingScale", track), f("m1_targetMinRadius", targetFrom), f("m1_targetMaxRadius", targetTo), f("m1_fleeMinRadius", fleeFrom);
        f("m1_flockMinRadius", flockFrom), f("m1_flockMaxRadius", flockTo), f("m1_decrowdMinRadius", crowdedNear), f("m1_decrowdMaxRadius", crowded);
        f("m1_targetUrgencyScale", targetUrgency), f("m1_threatUrgencyScale", threat), f("m1_trackingUrgencyScale", trackUrgency);
        f("m1_fleeFromCars", fromCars), f("m1_trackingOffset", beside), f("m1_trackingGsvScale", ahead);
    }
};

double square(const V3& v) { return static_cast<double>(v.x) * v.x + static_cast<double>(v.z) * v.z + static_cast<double>(v.y) * v.y; }
double square(float r) { return static_cast<double>(r) * r; }
bool there(const Weak<Pack>& pack) { return pack && pack->active; }

}  // namespace

void Flocker::drop() { swarm.clear(), cars_.clear(), Func::drop(); }

void Flocker::state(StateHash& h) const {
    Func::state(h);
    h.add(on_), h.add(chased), h.add(goal), h.add(middle);
    for (const Weak<Pack>& one : swarm) h.add(one);
    for (const Weak<Pack>& one : cars_) h.add(one);
}

void Flocker::packActive(bool active) {
    if (active) return (void)world.after(0, {[](World&, Object* self, int) { static_cast<Flocker*>(self)->begin(); }, this, 0});
    on_ = false, swarm.clear();
}

void Flocker::begin() {  // 0x103a00
    if (packInactive) return;
    const auto& s = static_cast<const Shared&>(*shared);
    on_ = true;
    goal = {}, chased = {};
    if (const auto numbers = funcs::targetNumbers(*pack()))
        for (Pack* one : funcs::findTargets(world, numbers->first, numbers->second)) swarm.emplace_back(one);
    // Those that were there before learn of it
    for (const Weak<Pack>& one : swarm)
        if (auto* other = one ? dynamic_cast<Flocker*>(one->find("jh_Flocker", false)) : nullptr)
            if (std::none_of(other->swarm.begin(), other->swarm.end(), [&](const Weak<Pack>& p) { return p.get() == pack(); })) other->swarm.emplace_back(pack());
    if (s.fromCars)
        for (const Ref<Pack>& one : world.active)
            if (one->kind() == 6) cars_.emplace_back(one.get());
    targetFrom_ = static_cast<float>(square(s.targetFrom)), targetTo_ = static_cast<float>(square(s.targetTo)), flees_ = static_cast<float>(square(s.fleeFrom));
    crowded_ = static_cast<float>(square(s.crowded)), crowdedNear_ = static_cast<float>(square(s.crowdedNear));
}

void Flocker::step() {
    if (!on_) return;
    const auto& s = static_cast<const Shared&>(*shared);
    const V3 at = pack()->root().place().position;
    f32 urgency;
    V3 flees, wants, tracks;
    float crowded = crowded_;
    if (there(chased)) {
        const V3 speed = chased->root().speed().linear;
        const V3 ahead{speed.x * static_cast<double>(s.ahead), speed.y * static_cast<double>(s.ahead), speed.z * static_cast<double>(s.ahead)};
        const V3 own = worldPoint(), other = chased->root().place().position;
        const f32 z = static_cast<double>(other.z) - own.z;
        const V3 off{static_cast<double>(other.x) - own.x + s.beside.x, static_cast<double>(other.y) - own.y + s.beside.y, static_cast<double>(z) + s.beside.z};
        tracks = off + ahead;
        const double y = static_cast<double>(off.y) + ahead.y;
        urgency = std::sqrt(y * y + static_cast<double>(tracks.z) * tracks.z + static_cast<double>(tracks.x) * tracks.x) * s.trackUrgency;
        crowded = crowdedNear_;
    } else {
        int count = 0;
        for (const Weak<Pack>& car : cars_) {
            if (!there(car) || car.get() == chased.get()) continue;
            const V3 off = at - car->root().place().position;
            if (!(square(off) <= flees_)) continue;
            V3 way = off;
            physics::normalize(way);
            flees = flees + way;
            count++;
            urgency = std::sqrt(square(off)) * s.targetUrgency + urgency;
        }
        flees = flees * (count ? 1.0 / count : 0.0);
        const V3 off = goal - at;
        const double far = square(off);
        if (far >= targetFrom_ && far <= targetTo_) {
            wants = off;
            physics::normalize(wants);
            urgency = std::sqrt(square(off)) * s.targetUrgency + urgency;
        }
    }

    V3 apart, along, sum;
    int count = 0;
    for (const Weak<Pack>& one : swarm) {
        if (!there(one) || one.get() == pack()) continue;
        const physics::Pose place = one->root().place();
        along = along + physics::axisX(place.turn);
        sum = sum + place.position;
        count++;
        if (!(square(place.position - at) <= crowded)) continue;
        const f32 z = static_cast<double>(at.z) - place.position.z;
        apart = {static_cast<double>(at.x) - place.position.x + apart.x, static_cast<double>(at.y) - place.position.y + apart.y, static_cast<double>(z) + apart.z};
    }
    const double part = count ? 1.0 / count : 0.0;
    along = along * part;
    middle = sum * part;
    V3 together = middle - at;
    for (V3* way : {&flees, &together, &along, &apart, &wants, &tracks})
        if (square(*way) > 0) physics::normalize(*way);

    const auto of = [](const f32& v, float scale) { return static_cast<double>(v) * scale; };
    const V3 f{of(flees.x, s.flee), of(flees.y, s.flee), of(flees.z, s.flee)}, c{of(together.x, s.flock), of(together.y, s.flock), of(together.z, s.flock)};
    const V3 near{0, of(apart.y, s.decrowd), of(apart.z, s.decrowd)};
    const f32 x1 = static_cast<double>(f.x) + c.x, y1 = static_cast<double>(f.y) + c.y, z1 = static_cast<double>(f.z) + c.z;
    const f32 x2 = static_cast<double>(x1) + of(apart.x, s.decrowd), z2 = static_cast<double>(z1) + near.z;
    const f32 x3 = static_cast<double>(x2) + of(along.x, s.align), y3 = static_cast<double>(y1) + near.y + of(along.y, s.align), z3 = static_cast<double>(z2) + f32(of(along.z, s.align));
    const f32 x4 = static_cast<double>(x3) + of(wants.x, s.target), z4 = static_cast<double>(z3) + f32(of(wants.z, s.target));
    const V3 way{static_cast<double>(x4) + of(tracks.x, s.track), static_cast<double>(y3) + of(wants.y, s.target) + of(tracks.y, s.track), static_cast<double>(z4) + f32(of(tracks.z, s.track))};
    go(way, urgency);
}

void Flocker::go(const V3& to, float urgency) {  // 0x102de0
    const auto& s = static_cast<const Shared&>(*shared);
    V3 way = to;
    if (square(way) > 0) physics::normalize(way);
    const physics::Q4 turn = worldPlace().turn;
    physics::Frame& root = *pack()->root().body;
    const physics::FrameData& whole = physics::wholeBody(root);
    const double push = ((static_cast<double>(s.fastest) - s.slowest) * urgency + s.slowest) * whole.bundledMass;
    const double twist = whole.bundledInertia * ((static_cast<double>(s.turnsFastest) - s.turnsSlowest) * urgency + s.turnsSlowest);
    world.space->push(root, {physics::axisX(turn) * push, physics::axisAngle(physics::turnOver(turn, physics::along(way))) * twist});
}

RERUN_FUNC(jh_Flocker, Shared, Flocker);

}  // namespace rerun::world

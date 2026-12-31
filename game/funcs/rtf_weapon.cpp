#include "funcs/weapon.h"

#include <cmath>

#include "funcs/later_aim.h"
#include "funcs/pull.h"
#include "physics/constraints.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

constexpr float kHeld = 1e12f, kHeldTooEarly = 2e12f;  // 0x5368d4a5, 0x53e8d4a5

// 0x1ac7f0: how well something lies at `at`, as seen by who shoots: less is better
double distance(const V3& at, const Weapon::Shared& w, double reach) {
    double least = 1.5 - reach * 0.5;
    if (least < 0.0625) least = 0.0625;
    const double x = at.x, y = at.y, z = at.z;
    const double up = w.above * z, side = w.aside * y;
    if (least * w.nearest > x || reach * w.farthest < x || up * up + side * side > reach * w.tolerance * 1.5 + x * x) return 1048576.0;
    return y * 8.0 * (y * 8.0) + y * 4.0 * (y * 4.0) + x * x;
}

}  // namespace

void Weapon::Shared::load(world::Fields& f) {
    between = f.number(0x34);
    nearest = f.number(0x38);
    farthest = f.number(0x3c);
    aside = f.number(0x40);
    above = f.number(0x44);
    tolerance = f.number(0x48);
    shotSpeed = f.number(0x4c);
    automatic = f.byte(0x50);
    aims = f.byte(0x51);
    name = f.byte(0x52);
    picture = f.reference(0x54);
    whenFired = f.messages(0x58);
    more = f.messages(0x5c);
}

void Weapon::state(world::StateHash& h) const {
    Func::state(h);
    h.add(slot);
    h.add(next);
}

float Weapon::part() const {
    const Ammo a = ammo();
    if (a.kind == Ammo::None) return -1;
    return a.start == 0 ? 0 : a.left / a.start;
}

// 0x1944f0
int Weapon::killLine() { return slot == 2 ? 5 : static_cast<int>(world.random.next() & 3) + 1; }

double Weapon::score(world::Pack* at, float wish, float reach) {
    if (!at) return 0;
    const physics::Pose& from = holder()->root().place();
    const physics::Motion& own = frame->speed();
    const V3 way = at->middle() - from.position;
    const V3 now = rotateBack(from.turn, way);
    // And in a quarter of a second, when it has turned a little
    physics::Q4 turn = from.turn;
    turnBy(turn, own.angular * 0.125);
    const V3& other = at->root().speed().linear;
    const f32 x = (static_cast<double>(other.x) - own.linear.x) * 0.25, z = static_cast<double>(other.z) - own.linear.z;
    const V3 soon = rotateBack(turn, {x + way.x, (static_cast<double>(other.y) - own.linear.y) * 0.25 + way.y, z * 0.25 + way.z});
    const f32 first = distance(now, common(), reach);
    double best = distance(soon, common(), reach);
    if (first < best) best = first;
    return 65536.0 - best + static_cast<double>(wish) * 1024.0;
}

void Weapon::runs(bool on) {
    const Shared& w = common();
    if (!w.automatic) {
        if (on) next = 0;
    } else if (!on) {
        // vtable +24 when it was held; no weapon does anything there
        next = static_cast<float>(static_cast<double>(world.time()) + w.between);
    } else if (world.time() <= next) {
        next = kHeldTooEarly;
    } else {
        next = kHeld;
        fire();
    }
}

void Weapon::step() {
    if (!(next < world.time())) return;
    next = static_cast<float>(static_cast<double>(world.time()) + common().between);
    fire();
}

void Weapon::fire() { send(static_cast<Shared&>(*shared).whenFired, frame.get()); }

// A weapon with the slot 13 takes the first of 2 to 5 that nothing else on the car has
void Weapon::chooseSlot() {
    if (slot != 13 || !pack() || pack()->isRoot()) return;
    std::vector<world::Pack*> all;
    pack()->rootPack()->allPacks(all);
    std::array<bool, 4> taken{};
    for (const world::Pack* one : all)
        for (const world::Ref<world::Func>& func : one->funcs)
            if (func->slot > 1 && func->slot < 5) taken[func->slot - 2u] = true;
    for (uint8_t i = 0; i < taken.size(); i++)
        if (!taken[i]) {
            slot = static_cast<uint8_t>(2 + i);
            return;
        }
}

world::Pack* Weapon::holder() const {
    world::Pack* on = pack();
    while (on->kind() != 6 && !on->driven) {
        world::Pack* above = on->holder();
        if (!above) break;
        on = above;
    }
    return on;
}

world::Pack* Weapon::target() const {
    std::vector<world::Pack*> all;
    pack()->rootPack()->allPacks(all);
    for (const world::Pack* one : all)
        for (const world::Ref<world::Func>& func : one->funcs) {
            const auto* aimer = dynamic_cast<const Aimer*>(func.get());
            if (!aimer || func->switchedOff) continue;
            return slot == 2 || slot == 3 ? aimer->targetOf(slot) : nullptr;
        }
    return nullptr;
}

V3 Weapon::aim(const V3& from, const world::Pack& at, float speed) const {
    if (speed == 0) speed = common().shotSpeed;
    const V3 middle = at.middle();
    const V3 theirs = physics::speedAt(*at.root().body, middle), own = physics::speedAt(*frame->body, from);
    const double x = static_cast<double>(middle.x) - from.x;
    const f32 y = static_cast<double>(middle.y) - from.y, z = static_cast<double>(middle.z) - from.z;
    const V3 v = theirs - own;
    // When a shot that leaves now is as far as the target is then
    const f32 perSpeed = 1.0 / (static_cast<double>(speed) * speed);
    const double square = (v.x * v.x + v.y * v.y + v.z * v.z) * perSpeed - 1.0;
    const double half = (v.y * y + v.z * z + v.x * x) * perSpeed;
    const f32 a = square, b = half + half;
    double t = 0;
    if (square < 0) {
        t = (-static_cast<double>(b) - std::sqrt(b * b - (x * x + z * z + y * y) * perSpeed * a * 4.0)) / (static_cast<double>(a) + a);
        if (!(t >= 0)) t = 0;
    }
    const f32 byX = v.x * t, byY = v.y * t;
    V3 way{byX + x, byY + y, t * v.z + z};
    if (world.setup.rules.overdrive() && at.player)
        if (world::Pack* source = holder()) adjustAim(way, *source, at);
    normalize(way);
    return way;
}

void growOut(world::Pack& pack, float seconds) {
    physics::SoftBody* body = pack.world.space->softBodies().bend(*pack.root().body);
    if (!body) return;
    body->scale({0, 0, 0});
    swing(*body, seconds, 1);
    pullToSize(pack.world, *body, {1, 1, 1}, seconds, 1, 4);
}

void shrink(world::Pack& pack, const V3& size, float seconds) {
    physics::SoftBody* body = pack.world.space->softBodies().bend(*pack.root().body);
    if (!body) return;
    swing(*body, seconds, 1);
    pullToSize(pack.world, *body, size, seconds, 1, 4);
}

world::Ref<world::Pack> throwBatch(world::World& world, std::string_view batch, const physics::Pose& place, const physics::Motion& speed, bool active) {
    const world::Ref<world::Pack> made = world.makeBatch(batch);
    if (!made) return {};
    made->setPlace(place);
    made->setSpeed(speed);
    if (active) made->activate();
    return made;
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(rtf_weapon, rerun::funcs::Weapon::Shared, rerun::funcs::Weapon);
}

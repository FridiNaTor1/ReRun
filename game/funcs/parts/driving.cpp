// How the computer finds its way through an arena: along the paths, from gate to gate
#include <algorithm>
#include <cmath>

#include "funcs/ai.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;
using world::CheckPoint;
using world::Pack;
using world::Path;
using world::Way;

namespace {

double between(float from, float to, f32 part) { return (static_cast<double>(to) - from) * part + from; }

// 0x1aa010: where a pack is on the paths: the gate at which it stands, or the path
world::Func* placeOn(const Way& way) {
    Path* path = way.path.get();
    if (!path) return nullptr;
    return way.side == Way::From ? path->from.get() : way.side == Way::To ? path->to.get() : static_cast<world::Func*>(path);
}

// 0x1aa2d0: how far a pack is from the edge of its path
double offPath(const Way& way, const Pack& pack) {
    const Path* path = way.path.get();
    if (!path) return 0;
    const V3 on = path->curve().place(way.part.value());
    const f32 half = between(path->from->data().halfWidth, path->to->data().halfWidth, way.part);
    const V3& at = pack.root().place().position;
    const double x = on.x - at.x, y = on.y - at.y, z = on.z - at.z;
    return std::sqrt(z * z + y * y + x * x) - half;
}

// 0x1ab5a0: how far to the right of its path a pack is
double aside(Pack& pack) {
    V3 place, way;
    world::wayOf(pack).at(place, way);
    const V3& at = pack.root().place().position;
    return (at.x - place.x) * way.y - way.x * (at.y - place.y);
}

// 0x1e3540
void clamp(f32& x, f32 most) {
    if (x > most) x = most;
    else if (x < -most) x = -most;
}

struct Search {
    struct Step {
        Path* path;
        world::Func* first;  // where the way begins that led here
        bool leaves;         // through its first gate, so it ends at the second
        uint32_t cost;
    };
    uint8_t may;
    bool ahead = false;  // the first paths cost more, the more they lead back
    V3 direction;
    std::vector<Step> steps;  // the best one last; of equal ones the newest
    std::vector<const CheckPoint*> seen;

    // 0x1aaa90: all paths on from a gate
    void on(CheckPoint* gate, const Path* but, world::Func* first, uint32_t cost) {
        if (std::find(seen.begin(), seen.end(), gate) != seen.end()) return;
        seen.push_back(gate);
        for (const world::Weak<world::Object>& p : gate->pathsOut) {
            auto* path = world::as<Path>(p.get());
            if (!path || !path->from || !path->to || path == but) continue;
            const bool leaves = path->from == gate;
            const auto& flags = path->data().flags;
            if ((may & flags[3]) != flags[3] || (flags[0] && !leaves)) continue;
            uint32_t sum = path->data().cost + cost;
            if (ahead) {
                const V3 from = path->from->worldPoint(), to = path->to->worldPoint();
                const double x = to.x - from.x, y = to.y - from.y, z = to.z - from.z;
                const f32 length2 = y * y + z * z + x * x;
                if (length2 > 0.0) {
                    double same = (direction.z * z + direction.y * y + direction.x * x) / std::sqrt(static_cast<double>(length2));
                    if (leaves) same = -same;
                    sum += static_cast<uint32_t>(std::llrint((same + 1.0) * 90.0));
                }
            }
            const Step step{path, first ? first : path, leaves, sum};
            steps.insert(std::find_if(steps.begin(), steps.end(), [&](const Step& s) { return s.cost < sum; }), step);
        }
    }
};

}  // namespace

uint8_t may(Pack& pack) {
    constexpr uint8_t kRich = 1, kFlies = 2, kCar = 8, kSwims = 16;
    const auto* flies = pack.notes.find<world::CanFly>();
    // PS2 0x183be0 always grants bit 0. On Xbox the routes to some
    // circles are reserved for a car carrying all four flags.
    const bool later = pack.world.setup.rules.overdrive();
    const auto* swims = later ? pack.notes.find<world::CanSwim>() : nullptr;
    const bool allowed = later || worthOf(pack) >= 16.0;
    return static_cast<uint8_t>((allowed ? kRich : 0) | (flies && flies->on ? kFlies : 0) | (pack.kind() == 6 ? kCar : 0) | (swims && swims->on ? kSwims : 0));
}

bool route(Way& way, Pack& pack, world::Func* to) {
    if (!to) return false;
    way.changed = false;
    Path* const path = way.path.get();
    if (!path) return false;
    const bool oneWay = path->data().flags[0];
    if (path == to || (path->from.get() == to && !oneWay) || path->to.get() == to) {
        way.aim = to;
        return true;
    }
    Search search;
    search.may = pack.active ? may(pack) : 0;
    if (const uint8_t needs = path->data().flags[3]; (needs & search.may) != needs) search.may = 0xff;
    const V3 ahead = physics::axisX(pack.root().place().turn);
    if (way.side == Way::Between) {
        // Both ways, but one of them is longer
        bool forward = way.part > 0.5;
        if (pack.active) {
            const V3 from = path->from->worldPoint(), end = path->to->worldPoint();
            const V3 d = end - from;
            forward = ahead.z * d.z + ahead.y * d.y + d.x * ahead.x > 0;
        }
        for (const bool toEnd : {forward, !forward}) {
            if (!toEnd && oneWay) continue;
            CheckPoint* gate = toEnd ? path->to.get() : path->from.get();
            search.on(gate, path, gate, toEnd == forward ? 0 : 0x80);
        }
    } else {
        search.ahead = pack.active;
        search.direction = ahead;
        search.on(way.side == Way::From ? path->from.get() : path->to.get(), nullptr, nullptr, 0);
        search.ahead = false;
    }
    while (!search.steps.empty()) {
        const Search::Step step = search.steps.back();
        search.steps.pop_back();
        CheckPoint* gate = step.leaves ? step.path->to.get() : step.path->from.get();
        if (gate == to || step.path == to) {
            way.aim = step.first;
            return true;
        }
        search.on(gate, step.path, step.first, step.cost);
    }
    return false;
}

void follow(Way& way, Order& o) {
    Path* path = way.path.get();
    if (!path) return;
    world::Func* const aim = way.aim.get();
    if (!aim) {
        way.misses = Way::kLost;
        return;
    }
    o.goal = o.target;
    // How far ahead it looks, in lengths of a path
    constexpr double kFast = 0.75f, kSlow = 0.0625f;
    f32 look = kFast;
    if (o.speed < 8.0) look = kSlow;
    else if (!(o.speed > 64.0)) look = (o.speed - 8.0) * 0.017857144f * (kFast - kSlow) + kSlow;
    const auto forward = [&] {
        const double t = look / path->length + way.part;
        return f32(1.0 < t ? 1.0 : t);
    };
    const auto backward = [&] {
        const double t = way.part - look / path->length;
        return f32(0.0 > t ? 0.0 : t);
    };
    f32 there;
    if (way.side == Way::Between) {
        if (aim == path) {
            way.changed = true;
            return;
        }
        if (aim == path->to.get()) {
            there = forward();
        } else if (aim == path->from.get()) {
            there = backward();
        } else {
            there = way.part;
            way.misses = Way::kLost;
        }
    } else if (aim == path->from.get() || aim == path->to.get()) {
        there = aim == path->to.get() ? forward() : backward();
    } else {
        const CheckPoint* gate = way.side == Way::To ? path->to.get() : path->from.get();
        const auto found = std::find_if(gate->pathsOut.begin(), gate->pathsOut.end(), [&](const world::Weak<world::Object>& p) { return p == aim; });
        Path* const next = found == gate->pathsOut.end() ? nullptr : world::as<Path>(aim);
        if (!next) {
            way.misses++;
            way.changed = true;
            return;
        }
        const bool leaves = next->from == gate;
        if (next != path) {
            way.path = path = next;
            way.part = leaves ? 0 : 1;
            way.side = leaves ? Way::From : Way::To;
            way.changed = true;
        }
        there = leaves ? forward() : backward();
    }

    const world::Curve curve = path->curve();
    o.goal = curve.place(there.value());
    V3 on, along;
    curve.at(way.part.value(), on, along);
    const auto &from = path->from->data(), &to = path->to->data();
    const f32 half = between(from.halfWidth, to.halfWidth, way.part);
    V3 d = o.goal - o.from;
    physics::normalizeFlat(d);
    const V3 right{d.y, -d.x, 0};
    f32 off = (o.from.y - on.y) * right.y + d.y * (o.from.x - on.x);
    const double left = half - between(from.free, to.free, way.part);
    f32 room = 0.0 > left ? 0.0 : left;

    const auto shift = [&](f32 by) {
        clamp(by, room);
        const double x = right.x * by, y = right.y * by;
        o.goal.x = x + o.goal.x;
        o.goal.y = y + o.goal.y;
    };
    Ai& ai = o.ai;
    if (ai.hazard && !ai.hazard->active) ai.hazard = {};
    if (ai.hazard) {
        // Around what is ahead of it, on the side that is nearer unless the road ends there; and with a hazard in mind the road counts as wider
        const V3& at = ai.hazard->root().place().position;
        const double x = at.x - o.from.x, y = at.y - o.from.y, ahead = y * d.y + x * d.x;
        room = static_cast<double>(room) * 1.25;
        if (ahead > 0) {
            const double side = aside(*ai.hazard), by = side - off;
            const f32 its = side, berth = static_cast<double>(o.pack.shared->berth) + ai.hazard->shared->berth;
            if (std::abs(by) < berth) {
                bool goesLeft;
                if (by > 0) goesLeft = !(its < 0.0) || !(static_cast<double>(berth) - its > room);
                else goesLeft = its > 0.0 && static_cast<double>(berth) + its > room;
                return shift(goesLeft ? off - 1.0 : off + 1.0);
            }
        }
    }
    if (ai.prize && !ai.prize->active) ai.prize = {};
    if (ai.prize) {
        const V3& at = ai.prize->root().place().position;
        const double x = at.x - o.from.x, y = at.y - o.from.y, ahead = y * d.y + x * d.x;
        if (ahead > 0 && ahead < 48.0) {
            const double by = aside(*ai.prize) - off;
            if (std::abs(by) < 12.0) return shift(by * 0.125 + off);
        }
    }
    if (ai.enemy && !ai.enemy->active) ai.enemy = {};
    if (ai.enemy) {
        const Weapon* weapon = nullptr;
        for (const world::Weak<Weapon>& w : ai.weapons)
            if (w && (w->slot == 2 || w->slot == 3)) weapon = w.get();
        if (weapon) {
            const V3& at = ai.enemy->root().place().position;
            const double x = at.x - o.from.x, y = at.y - o.from.y;
            const f32 ahead = d.y * y + x * d.x, across = x * right.x + y * right.y;
            if (!(ahead > 64.0) && !(ahead < 0.0)) {
                if (ai.superior) {
                    if (ahead > weapon->common().farthest) o.wanted = o.wanted * 1.5;
                    else if (ahead < weapon->common().nearest) o.wanted = o.wanted * 0.75;
                    off = across * 0.25 + off;
                } else {
                    off = off - across * 0.25;
                }
            }
        }
    }
    shift(0.125 * off);
}

bool State::driveTo(Way& way, world::Func* target, Order& o) {
    Path* const path = way.path.get();
    if (!target || !path) return false;
    o.wanted = between(path->from->data().pull, path->to->data().pull, way.part) * o.wanted;
    world::Func* const own = placeOn(way);
    bool found = true;
    if (way.changed || !(toward_ == target)) {
        found = route(way, o.pack, target);
        if (found) toward_ = target;
        else toward_ = {}, way.misses += 2;
    }
    // On the same path, or at one of its gates
    const auto leadsTo = [](const Path& p, const world::Func* gate) { return (!p.data().flags[0] && p.from.get() == gate) || p.to.get() == gate; };
    const auto *targetPath = dynamic_cast<const Path*>(target), *ownPath = dynamic_cast<const Path*>(own);
    if (!(target == own || (ownPath && !targetPath && leadsTo(*ownPath, target)) || (targetPath && !ownPath && leadsTo(*targetPath, own)))) {
        if (found) follow(way, o);
        return found;
    }
    const world::Curve curve = path->curve();
    if (path->data().flags[0]) {
        const double t = 0.5 / path->length + way.part;
        o.goal = curve.place(1.0 < t ? 1.0f : static_cast<float>(t));
        return found;
    }
    o.goal = o.target;
    if (path->data().flags[2]) return found;
    const world::Curve::Spot nearest = curve.nearest(o.target, 3);
    const f32 reach = between(path->from->data().halfWidth, path->to->data().halfWidth, nearest.part) * 0.875;
    const double x = o.from.x - o.target.x, y = o.from.y - o.target.y, z = o.from.z - o.target.z, far = reach * 3.0;
    if (far * far < z * z + y * y + x * x) o.goal = nearest.place;
    return found;
}

bool State::driveTo(Pack* target, Order& o) {
    if (world.setup.rules.overdrive()) {
        if (!target || !target->active) return false;
        return o.ai.navigation.toward(o, target->root().place().position);
    }
    Way& way = world::wayOf(o.pack);
    if (!target || !target->active) return false;
    o.target = target->root().place().position;
    Way& its = world::wayOf(*target);
    bool good = true;
    if (const double off = offPath(its, *target); off > 8.0) {
        const V3& v = target->root().speed().linear;
        if (off > 16.0 || !(v.x * v.x + v.y * v.y + v.z * v.z > 1.0)) good = false;
    }
    return driveTo(way, placeOn(its), o) && good;
}

bool State::driveTo(const V3& place, Order& o) {
    if (world.setup.rules.overdrive()) return o.ai.navigation.toward(o, place);
    o.goal = o.target = place;
    Way& way = world::wayOf(o.pack);
    if (!way.path) return false;
    Way its;
    its.search(place, world);
    const bool near = its.path && physics::squared(its.path->curve().place(its.part.value()) - place) <= 16.0 * 16.0;
    if (driveTo(way, placeOn(its), o)) return near;
    return driveAlong(place - o.from, o, true) && near;
}

bool State::driveAlong(const V3& direction, Order& o, bool freely) {
    if (world.setup.rules.overdrive()) return o.ai.navigation.along(o, direction, freely);
    Way& way = world::wayOf(o.pack);
    Path* const path = way.path.get();
    if (!path) {
        const double x = direction.x * 4.0;
        const f32 y = direction.y * 4.0, z = direction.z * 4.0;
        o.target = {x + o.from.x, y + o.from.y, z + o.from.z};
        return false;
    }
    CheckPoint* aim;
    if (way.side == Way::Between) {
        aim = path->to.get();
        o.target = aim->worldPoint();
        if (!path->data().flags[0]) {
            const V3 a = path->from->worldPoint(), b = o.target;
            const f32 z = b.z - o.from.z;
            const double toFrom = (a.x - o.from.x) * direction.x + (a.y - o.from.y) * direction.y + (a.z - o.from.z) * direction.z;
            const double toEnd = (b.x - o.from.x) * direction.x + (b.y - o.from.y) * direction.y + z * direction.z;
            if (toEnd < toFrom) aim = path->from.get(), o.target = a;
        }
    } else {
        const uint8_t can = may(o.pack);
        CheckPoint* const gate = way.side == Way::To ? path->to.get() : path->from.get();
        aim = gate;
        o.target = gate->worldPoint();
        f32 best = -3.4028235e38f;
        for (const world::Weak<world::Object>& p : gate->pathsOut) {
            const auto* on = world::as<Path>(p.get());
            if (!on) continue;
            const bool leaves = on->from == gate;
            const auto& flags = on->data().flags;
            if ((!leaves && flags[0]) || (can & flags[3]) != flags[3]) continue;
            CheckPoint* const end = leaves ? on->to.get() : on->from.get();
            if (!end) continue;
            const V3 at = end->worldPoint();
            const double x = at.x - o.from.x, y = at.y - o.from.y, z = at.z - o.from.z;
            const double far = direction.z * z + direction.y * y + x * direction.x;
            if (far > best) best = far, aim = end, o.target = at;
        }
    }
    if (freely) {
        V3 d = direction;
        physics::normalize(d);
        const double x = d.x * 16.0;
        const f32 y = d.y * 16.0, z = d.z * 16.0;
        o.target = {x + o.from.x, y + o.from.y, z + o.from.z};
    }
    return driveTo(way, aim, o);
}

}  // namespace rerun::funcs

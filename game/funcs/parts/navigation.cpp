// Overdrive routes between positions on two paths. PS2 SLES-51554.
#include <algorithm>
#include <cmath>
#include <limits>

#include "funcs/ai.h"

namespace rerun::funcs {
namespace {

using physics::V3;
using world::CheckPoint;
using world::Path;

float blend(float a, float b, float t) { return a + t * (b - a); }
float width(const Path& p, float t) { return blend(p.from->data().halfWidth, p.to->data().halfWidth, t); }

bool accepts(const Path& path, uint8_t mask) {
    const uint8_t needs = path.data().flags[3];
    return (needs & mask) == needs;
}

// 184400. Project onto the chord, then correct twice along the tangent.
// Inside both limits a wide road competes by fraction of its width.
float distance(const Path& path, const V3& point, float& part) {
    const auto curve = path.curve();
    const bool straight = path.data().flags[2] != 0;
    const V3 a = straight ? path.from->worldPoint() : curve.place(0);
    const V3 b = straight ? path.to->worldPoint() : curve.place(1);
    const V3 chord = b - a;
    const double along = dot(chord, point - a), length2 = squared(chord);
    part = along <= 0 ? 0 : along >= length2 ? 1 : static_cast<float>(along / length2);
    V3 on = a + chord * static_cast<double>(part);
    if (!straight) {
        for (int i = 0; i < 2; ++i) {
            V3 tangent;
            curve.at(part, on, tangent);
            const double step = dot(point - on, tangent) / std::max(squared(tangent), 1.0 / 1024);
            part = std::clamp(part + static_cast<float>(step), 0.0f, 1.0f);
        }
        on = curve.place(part);
    }
    const V3 d = point - on;
    const float side = static_cast<float>(std::sqrt(d.x * d.x + d.y * d.y));
    const float half = width(path, part);
    const float above = std::abs(d.z.value()) - blend(path.from->data().height, path.to->data().height, part);
    if (side < half && above < 0) return side / half - 1;
    return std::max(side - half, above);
}

bool connected(const CheckPoint& gate, const Path* path) {
    return std::any_of(gate.pathsOut.begin(), gate.pathsOut.end(), [path](const auto& p) { return p == path; });
}

uint32_t cost(const Path& path, float part) {
    return static_cast<uint32_t>(std::round(static_cast<float>(path.data().cost) * part));
}

}  // namespace

// 1847e0. Keep the previous projection up to one unit outside the road.
float Navigation::project(Position& pos, world::World& world, uint8_t mask, const V3& at) {
    const auto usable = [mask](Path* path) { return path && path->acts() && path->from && path->to && accepts(*path, mask); };
    if (usable(pos.path.get())) {
        const float off = distance(*pos.path, at, pos.part);
        if (off <= 1) return off;
    }
    float best = std::numeric_limits<float>::max();
    Path* found = nullptr;
    pos.part = 0;
    for (const auto& f : world.paths) {
        auto* path = world::as<Path>(f.get());
        if (!usable(path)) continue;
        float t;
        const float off = distance(*path, at, t);
        if (off < best) best = off, pos.part = t, found = path;
    }
    if (pos.path != found) pos.path = found, changed = true;
    return best;
}

// 184ad0. Change roads when the chosen turn meets either end.
void Navigation::enter(const V3& at) {
    if (!here.path || !next || here.path == next.get() || !next->from || !next->to) return;
    const float t = here.part;
    for (const CheckPoint* gate : {here.path->from.get(), here.path->to.get()}) {
        const auto d = gate->worldPoint() - at;
        const double w = gate->data().halfWidth;
        if ((here.path->from == gate ? t : 1 - t) > 0.015625f && d.x * d.x + d.y * d.y > w * w) continue;
        if (!connected(*gate, next.get())) continue;
        here = {next, next->from == gate ? 0.0f : 1.0f};
        changed = true;
        break;
    }
}

// 184de0
float Navigation::locate(world::Pack& pack) {
    return locate(pack.world, may(pack), pack.root().place().position);
}

float Navigation::locate(world::World& world, uint8_t mask, const V3& at) {
    if (misses >= 8) here = {}, misses = 0;
    const float off = project(here, world, mask, at);
    enter(at);
    if (here.path && off > 0) {
        if (off > 2 * width(*here.path, here.part) + 8) misses = 8;
        else if (world.random.below(4) == 0) ++misses;
    }
    return off;
}

// 183d60, 1836a0. Expand each junction once. Equal costs leave the queue
// in insertion order. Only the part of the last path up to the target counts.
bool Navigation::search(uint8_t allowed) {
    if (!target.path) return false;
    changed = false;
    if (here.path == target.path.get()) {
        next = here.path;
        return true;
    }
    if (!accepts(*here.path, allowed)) allowed = 0xff;
    struct Step {
        Path* path;
        Path* first;
        CheckPoint* end;
        uint32_t total;
    };
    std::vector<Step> queue;
    std::vector<CheckPoint*> seen;
    const auto expand = [&](CheckPoint* gate, Path* incoming, Path* first, uint32_t total) {
        if (std::find(seen.begin(), seen.end(), gate) != seen.end()) return;
        seen.push_back(gate);
        for (const auto& f : gate->pathsOut) {
            auto* path = world::as<Path>(f.get());
            if (!path || !path->from || !path->to || path == incoming) continue;
            const bool forward = path->from == gate;
            uint32_t extra = path->data().cost;
            if (target.path == path) extra = cost(*path, forward ? target.part : 1 - target.part);
            else if (!accepts(*path, allowed) || (!forward && path->data().flags[0])) continue;
            const Step step{path, first ? first : path, forward ? path->to.get() : path->from.get(), total + extra};
            queue.insert(std::find_if(queue.begin(), queue.end(), [&](const Step& s) { return s.total <= step.total; }), step);
        }
    };
    const uint32_t back = cost(*here.path, here.part);
    if (!here.path->data().flags[0]) expand(here.path->from.get(), here.path.get(), nullptr, back + 1);
    expand(here.path->to.get(), here.path.get(), nullptr, here.path->data().cost - back + 1);
    while (!queue.empty()) {
        const Step step = queue.back();
        queue.pop_back();
        if (target.path == step.path) {
            next = step.first;
            return true;
        }
        expand(step.end, step.path, step.first, step.total);
    }
    return false;
}

// The opening sends a path request with no planner, vehicle or diversions.
// The target and steering point are outputs for the ordinary driving states.
struct Navigation::Trip {
    world::World& world;
    uint8_t mask;
    const V3& from;
    float speed;
    V3& target;
    V3& goal;
    float clearance;
    Order* driver;

    static Trip driving(Order& o) {
        return {o.pack.world, may(o.pack), o.from, o.speed.value(), o.target, o.goal, o.ai.clearance(), &o};
    }
};

// HD 0x24d91c, PS2 0x1877d0. The flag has its own projections.
bool Navigation::guideFlag(world::World& world, const V3& from, const V3& to, V3& goal) {
    constexpr uint8_t mask = 9;
    locate(world, mask, from);
    V3 destination = to;
    return toward({world, mask, from, 16, destination, goal, 1, nullptr}, false);
}

// 1db220
bool Navigation::steer(Trip o, bool unrestricted) {
    o.goal = o.target;
    if (!here.path || !here.path->from || !here.path->to) return false;
    if (o.driver) o.driver->wanted *= blend(here.path->from->data().pull, here.path->to->data().pull, here.part);
    for (int i = 0; changed && i < 9; ++i) {
        const bool found = search(o.mask);
        enter(o.from);
        if (!found) {
            misses += 2;
            return false;
        }
    }
    if (!next || !next->from || !next->to) {
        misses = 8;
        return false;
    }
    const Path& path = *here.path;
    const bool same = next == &path;
    if (same && target.path != &path) changed = true;
    const bool forward = same ? here.part < target.part : !connected(*path.from, next.get());
    auto curve = path.curve();
    const V3 on = curve.place(here.part);
    const float half = width(path, here.part);
    const float room = std::max(0.0f, half - o.clearance * blend(path.from->data().free, path.to->data().free, here.part));
    const bool direct = next == target.path.get() && squared(o.from - o.target) < 4 * half * half;
    float t = -1;
    if (!direct) {
        if (path.length <= 0 || next->length <= 0) return false;
        const float look = blend(0.0625f, 0.375f, std::clamp((o.speed - 4) / 60, 0.0f, 1.0f));
        t = here.part + (forward ? look : -look) / path.length;
        if (!same && (t < 0 || t > 1)) {
            const float rest = (forward ? t - 1 : -t) * path.length / next->length;
            if (next->from == (forward ? path.to : path.from).get()) t = std::min(0.125f, rest);
            else t = std::max(0.875f, forward ? 1 - rest : rest);
            curve = next->curve();
        } else t = std::clamp(t, 0.0f, 1.0f);
        o.goal = curve.place(t);
        o.goal.x += (o.from.x - on.x) * 0.75;
        o.goal.y += (o.from.y - on.y) * 0.75;
    }

    o.world.random.next();  // 1db220 samples the avoidance timer even when clear
    V3 heading = o.goal - o.from;
    physics::normalizeFlat(heading);
    const auto divert = [&](const world::Pack* pack, bool enemy) {
        if (!pack || !pack->active) return false;
        const auto& pose = pack->root().place();
        const V3 d = pose.position - o.from;
        const double ahead = dot(d, heading);
        if (ahead >= 48 || std::abs(d.x * heading.y - d.y * heading.x) >= ahead) return false;
        if (enemy && pack->player) {
            const auto facing = physics::axisX(pose.turn);
            if (d.x * facing.x + d.y * facing.y >= 0) return false;
        }
        t = -1;
        o.goal.x = pose.position.x;
        o.goal.y = pose.position.y;
        return true;
    };
    if (!direct && o.driver) {
        const Ai& ai = o.driver->ai;
        if (!divert(ai.prize.get(), false) && ai.superior) divert(ai.enemy.get(), true);
    }
    if (!unrestricted) {
        if (t < 0) distance(path, o.goal, t);
        const V3 middle = curve.place(t);
        V3 d = o.goal - middle;
        if (d.x * d.x + d.y * d.y > room * room) {
            physics::normalizeFlat(d);
            o.goal.x = middle.x + d.x * room;
            o.goal.y = middle.y + d.y * room;
        }
    }
    return true;
}

// 1da8e0, 1dade0
bool Navigation::toward(Order& o, const V3& at, bool unrestricted) {
    o.target = at;
    return toward(Trip::driving(o), unrestricted);
}

bool Navigation::toward(Trip o, bool unrestricted) {
    if (!here.path) return false;
    const float off = project(target, o.world, o.mask, o.target);
    const bool found = steer(o, unrestricted);
    const bool close = unrestricted || off <= 16;
    if (!found) return along(o, o.target - o.from, true) && close;
    return close;
}

// 1daa50. Choose the best exit in the requested direction, aiming halfway along it.
bool Navigation::along(Order& o, const V3& d, bool freely) {
    return along(Trip::driving(o), d, freely);
}

bool Navigation::along(Trip o, const V3& d, bool freely) {
    if (!here.path) {
        o.target = o.from + d;
        return false;
    }
    const CheckPoint* gate = here.path->to.get();
    if (!here.path->data().flags[0] && dot(gate->worldPoint() - here.path->from->worldPoint(), d) < 0) gate = here.path->from.get();
    const uint8_t allowed = o.mask;
    Path* bestPath = nullptr;
    double best = -std::numeric_limits<double>::max();
    for (const auto& f : gate->pathsOut) {
        auto* path = world::as<Path>(f.get());
        if (!path || !path->from || !path->to || !accepts(*path, allowed)) continue;
        const bool forward = path->from == gate;
        if (!forward && path->data().flags[0]) continue;
        const double score = dot((forward ? path->to : path->from)->worldPoint() - o.from, d);
        if (score <= best) continue;
        best = score;
        bestPath = path;
    }
    if (bestPath) {
        if (target.path != bestPath) changed = true;
        target = {bestPath, 0.5f};
    }
    if (freely) o.clearance = 16;
    return steer(o, false);
}

// 1dd0f0. Prefer the first incoming path, even at a repeated gate.
void Navigation::race(Order& o, const CheckPoint& gate) {
    if (gate.pathsOut.empty()) return;
    o.target = gate.worldPoint();
    auto* path = world::as<Path>(gate.pathsOut.front().get());
    for (const auto& f : gate.pathsOut) {
        auto* candidate = world::as<Path>(f.get());
        if (candidate && candidate->to == &gate) {
            path = candidate;
            break;
        }
    }
    if (!path) return;
    if (target.path != path) changed = true;
    target = {path, path->to == &gate ? 1.0f : 0.0f};
    steer(Trip::driving(o), false);
}

void Navigation::state(world::StateHash& h) const {
    h.add(here.path), h.add(here.part), h.add(changed), h.add(misses);
    h.add(next), h.add(target.path), h.add(target.part);
}

}  // namespace rerun::funcs

#include "world/way.h"

#include "world/world.h"

namespace rerun::world {

using physics::f32;
using physics::V3;

namespace {

bool usable(const Path& path) { return path.acts() && path.from && path.to; }

// 0x1aa5a0: how far from the path's edge, height counted twice; and where along it. A bent path counts as three straight pieces
float distance(const Path& path, const V3& point, f32& outPart) {
    static constexpr float kParts[4] = {0, 0.33333334f, 0.6666667f, 1};
    float parts[4] = {0, 1};
    V3 places[4];
    int pieces = 1;
    if (path.data().flags[2]) {
        places[0] = path.from->worldPoint();
        places[1] = path.to->worldPoint();
    } else {
        const Curve curve = path.curve();
        pieces = 3;
        for (int i = 0; i < 4; i++) parts[i] = kParts[i], places[i] = curve.place(kParts[i]);
    }
    const double w0 = static_cast<double>(path.from->data().halfWidth), wider = static_cast<double>(path.to->data().halfWidth) - w0;
    f32 best = 3.4028235e38f, bestPart = 0;
    for (int i = 0; i < pieces; i++) {
        const V3 way = places[i + 1] - places[i], d = point - places[i];
        const double height = point.z - places[i].z;  // only here before it is rounded
        const f32 along = height * way.z + d.y * way.y + d.x * way.x;
        const f32 length2 = way.x * way.x + way.y * way.y + way.z * way.z;
        double part = 0, square = 0;
        if (along <= 0.0) {
            part = static_cast<double>(parts[i]);
            const double z = d.z * 2.0;
            square = d.x * d.x + d.y * d.y + z * z;
        } else if (along >= length2) {
            part = static_cast<double>(parts[i + 1]);
            const double x = point.x - places[i + 1].x, y = point.y - places[i + 1].y, z = (point.z - places[i + 1].z) * 2.0;
            square = x * x + y * y + z * z;
        } else {
            // The place is a part of the piece, but the original takes the part of the whole path
            const double t0 = static_cast<double>(parts[i]);
            part = (static_cast<double>(parts[i + 1]) - t0) * (along / length2) + t0;
            const f32 x = d.x - way.x * part;
            const double y = d.y - way.y * part, z = (d.z - f32(way.z * part)) * 2.0;
            square = y * y + z * z + x * x;
        }
        const double off = std::sqrt(square) - (wider * part + w0);
        if (off < best) best = off, bestPart = part;
    }
    outPart = bestPart;
    return best.value();
}

// 0x1aa370
uint8_t sideOf(const Path* path, const V3& point, float part) {
    if (!path || !path->from || !path->to) return Way::From;
    constexpr double kNear = 0.015625;
    const auto in = [&](const CheckPoint& gate) {
        const V3 p = gate.worldPoint();
        const double x = p.x - point.x, y = p.y - point.y, w = static_cast<double>(gate.data().halfWidth);
        return !(w * w < x * x + y * y);
    };
    const bool from = in(*path->from) || static_cast<double>(part) <= kNear;
    const bool to = in(*path->to) || 1.0 - kNear <= static_cast<double>(part);
    // In both gates at once it asks which is nearer, and says `to` either way
    return to ? Way::To : from ? Way::From : Way::Between;
}

}  // namespace

// PS2 0x1838e0 and 0x1847e0. Only paths open to a car with mask 9. Where both gates are
// marked, land at the nearer end, otherwise at the nearest place along the curve.
V3 landingOnPath(World& world, const V3& point) {
    const Path* best = nullptr;
    f32 least = 3.4028235e38f, part = 0;
    for (const auto& one : world.paths) {
        const auto* path = as<Path>(one.get());
        if (!path || !usable(*path) || (path->data().flags[3] & ~9)) continue;
        f32 there;
        const float off = distance(*path, point, there);
        if (off < least) best = path, least = off, part = there;
    }
    if (!best) return point;
    if (best->from->data().flags[1] && best->to->data().flags[1])
        return part > 0.5 ? best->to->worldPoint() : best->from->worldPoint();
    return best->curve().place(part.value());
}

void Way::find(const std::vector<Path*>& among, const V3& point) {
    f32 best = 3.4028235e38f;
    Path* found = nullptr;
    part = 0;
    for (Path* p : among) {
        // The original falls over a path without its gates
        if (!p || !usable(*p) || (onlyOpen && p->data().flags[1])) continue;
        f32 there = 0;
        const float off = distance(*p, point, there);
        if (static_cast<double>(off) < best) best = off, found = p, part = there;
    }
    if (!(path == found)) changed = true, path = found;
    const uint8_t now = sideOf(found, point, part.value());
    if (now != side) side = now, changed = true;
}

void Way::search(const V3& point, World& world) {
    changed = true;
    misses = 0;
    time = world.time();
    // The gates of a path found here must act, or the original searches without an end
    std::vector<Path*> all;
    for (const Weak<Func>& p : world.paths) all.push_back(as<Path>(p.get()));
    find(all, point);
    if (path && path->from->acts() && path->to->acts()) follow(point, world);
}

void Way::follow(const V3& point, World& world) {
    time = world.time();
    Path* const on = path.get();
    if (!on || !on->acts() || misses >= kLost || !on->from || !on->from->acts() || !on->to || !on->to->acts()) return search(point, world);
    const Curve curve = on->curve();
    V3 d;
    for (int i = 0; i < 4; i++) {
        V3 place, way;
        curve.at(part.value(), place, way);
        d = place - point;
        const double step = (way.z * d.z + way.y * d.y + way.x * d.x) / (way.x * way.x + way.y * way.y + way.z * way.z);
        const double next = part - step;
        part = next;
        if (next < 0.0) part = 0;
        else if (next > 1.0) part = 1;
        if (std::abs(step) <= 0.125) break;
    }
    if (const uint8_t there = sideOf(on, point, part.value()); there != side) side = there, changed = true;
    const CheckPoint &from = *on->from, &to = *on->to;
    if (side != Between) {
        std::vector<Path*> next;
        for (const Weak<Object>& p : (side == From ? from : to).pathsOut) next.push_back(as<Path>(p.get()));
        find(next, point);
    }
    const double w0 = static_cast<double>(from.data().halfWidth);
    const f32 width = (static_cast<double>(to.data().halfWidth) - w0) * part + w0;
    const double off = d.x * d.x + d.y * d.y + d.z * d.z;
    if (off <= width * width) return;
    const double wide = width + width + 8.0;
    if (off > wide * wide) misses = kLost;
    else if (((world.ticks() + turnOf * 4) & 31) == 0) misses++;
}

void Way::at(V3& place, V3& way) const {
    place = way = {};
    const Path* on = path.get();
    if (!on || !on->from || !on->to) return;
    on->curve().at(part.value(), place, way);
    if (side == To ? aim == on : side == From ? !(aim == on) : aim == on->from.get()) way = {-way.x, -way.y, -way.z};
    physics::normalize(way);
}

void Way::state(StateHash& h) const {
    h.add(path), h.add(part), h.add(changed), h.add(side), h.add(misses);
    h.add(aim), h.add(time), h.add(turnOf);
}

void Ways::state(StateHash& h) const {
    for (size_t i = 0; i < of.size(); i++) {
        h.add(known[i]);
        if (known[i]) of[i].state(h);
    }
}

Way& wayOf(Pack& pack, bool onlyOpen) {
    Ways& ways = pack.notes.get<Ways>();
    Way& way = ways.of[onlyOpen];
    World& world = pack.world;
    const V3 point = pack.root().place().position;
    if (!ways.known[onlyOpen]) {
        ways.known[onlyOpen] = true;
        way.onlyOpen = onlyOpen;
        way.turnOf = pack.id & 7;
        way.search(point, world);
    } else if (way.time != world.time()) {
        if (static_cast<double>(way.time) + 0.5 < static_cast<double>(world.time())) {
            way.search(point, world);
        } else {
            way.follow(point, world);
            if (way.misses >= Way::kLost) way.search(point, world);
        }
    }
    return way;
}

}  // namespace rerun::world

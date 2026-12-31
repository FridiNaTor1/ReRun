#include "physics/contact.h"

#include <algorithm>

#include "physics/nearest.h"

namespace rerun::physics {
namespace {

constexpr float kNearlyEighth = 0.3926991f;  // 0x27b8c0: of the way round, from here on two edges are two
constexpr float kTurn = 6.2831855f, kHalfTurn = 3.1415927f, kQuarterTurn = 1.5707964f;
constexpr double kLean = double{0.2f};  // how far off the contact's way the corners are looked for
constexpr double kLeastWide = 0.25;     // 0x280fd0
constexpr double kHard = 12.0;          // faster than this it is a hit
constexpr double kFast = 6.0;           // 0x280fc4
constexpr double kOnePointFrom = 8.0;   // faster than this only one point counts
constexpr double kLeastDepth = 0.015625;

// PS2 0x168820 and HD 0x221be0, 0x3f95f0. Start along the widest
// gap on the three world axes, pointing from the first solid to the second.
V3 firstAxis(const Extent& a, const Extent& b) {
    V3 axis;
    double best = 0;
    for (size_t i = 0; i < 3; ++i) {
        const f32 forward = b.low[i] - a.high[i], back = a.low[i] - b.high[i];
        const double gap = std::max(forward, back);
        if (i && gap <= best) continue;
        best = gap;
        axis = {};
        axis[i] = forward > back ? 1 : -1;
    }
    return axis;
}

// PS2 0x19b7d0, HD 0x263da0: the way out for two whose hulls overlap. The widest gap on the three world axes, and from there eight
// ways that lean, each measured on the points themselves. Points from the first one to the second, and is as long as it leans
Parting partingLater(const Solid& from, const Solid& to) {
    V3 way;
    int axis = 0;
    double best = 0;
    for (int i = 0; i < 3; i++) {
        const f32 back = from.extent.low[size_t(i)] - to.extent.high[size_t(i)], ahead = to.extent.low[size_t(i)] - from.extent.high[size_t(i)];
        if (!i || back > best) best = back, axis = i, way = {}, way[i] = -1;
        if (i ? ahead > best : ahead >= best) best = ahead, axis = i, way = {}, way[i] = 1;
    }
    const f32 margins = from.margin + to.margin;
    f32 gap = best + margins;
    constexpr float kEdge = 0.70710677f, kCorner = 0.57735026f;
    constexpr float kLeaning[8][3] = {{1, 0, kEdge}, {-1, 0, kEdge}, {0, 1, kEdge}, {0, -1, kEdge}, {1, 1, kCorner}, {-1, 1, kCorner}, {1, -1, kCorner}, {-1, -1, kCorner}};
    V3 leaning = way;
    for (const auto& [u, v, scale] : kLeaning) {
        leaning[(axis + 1) % 3] = u, leaning[(axis + 2) % 3] = v;
        const V3 &a = from.points[support(from.points, leaning.x, leaning.y, leaning.z)], &b = to.points[support(to.points, -leaning.x, -leaning.y, -leaning.z)];
        const f32 there = dot(leaning, b - a) * scale;
        if (there > gap) gap = there, way = leaning;
    }
    return {way, gap - margins};
}

// How a body lies on another, seen along the contact: a corner of its edge
struct Corner {
    f32 out;    // how steeply it turns away there
    f32 wide;   // how far from the contact
    f32 angle;  // in which direction, about the normal
};
constexpr f32 kNoAngle = 16.0;

struct Corners {  // 0x1b1d10
    std::array<Corner, 4> list;
    size_t count = 0;

    void add(const Corner& c) { list[count++] = c; }
};

Corners cornersOf(const Solid& solid, const Axes& axes, const V3& origin, const V3& down) {
    Corners out;
    f32 last = -16.0;
    if (solid.shape->flags & Shape::kRound) {
        double angle = 0;
        for (int i = 0; i < 4; i++) {
            out.add({0.0, 1.0, angle});
            angle += kQuarterTurn;
        }
    } else {
        constexpr double kSides[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
        for (const auto& [along, across] : kSides) {
            const f32 ay = axes[0].y * across, az = axes[0].z * across, bz = axes[1].z * along;
            const f32 x = axes[1].x * along + axes[0].x * across;
            const double y = ay + axes[1].y * along, z = bz + az;
            const f32 leanX = x * kLean, leanY = y * kLean;
            const f32 downZ = down.z + z * kLean;
            const V3& p = solid.points[support(solid.points, down.x + leanX, down.y + leanY, downZ)];
            const V3 local = intoAxes(axes, p - origin);
            const double squares = local.y * local.y + local.x * local.x;
            double steep = 8.0, wide = 0, angle = kNoAngle;
            if (squares > 0.00024414062f) {
                angle = arcTangent(local.x, local.y);
                wide = std::sqrt(static_cast<double>(f32(squares)));
                steep = local.z / wide;
            }
            if (std::fabs(angle - last) > kNearlyEighth) {
                last = angle;
                out.add({steep, wide, angle});
            }
        }
    }
    size_t& n = out.count;
    if (n > 1 && std::fabs(out.list[0].angle - last) <= kNearlyEighth) n--;
    if (n > 1)
        for (size_t i = 0; i < n; i++) {
            if (static_cast<double>(out.list[i].angle) != kNoAngle) continue;
            const double before = out.list[(i + n - 1) % n].angle;
            double wide = out.list[(i + 1) % n].angle - before;
            if (wide <= 0) wide += kTurn;
            double angle = wide * 0.5 + before;
            if (angle > kHalfTurn) angle -= kTurn;
            out.list[i].angle = angle;
        }
    return out;
}

// Of a body that moves: as it stands now. Normals only count for those that stand still.
Solid now(const Solid& solid) {
    if (!solid.moves) return solid;
    Solid out;
    out.from(solid, 0);
    return out;
}

Meeting::Face faceOf(const Nearest& found) { return found.onFace ? Meeting::Second : found.onFirstFace ? Meeting::First : Meeting::Neither; }

double lengthSquared(const V3& v) { return v.z * v.z + v.y * v.y + v.x * v.x; }

// How fast a's point moves along the normal against b's
double closing(const Frame& a, const Frame& b, const V3& normal, const V3& armA, const V3& armB) {
    const V3 one = cross(a.speed.angular, armA) + a.speed.linear, two = cross(b.speed.angular, armB) + b.speed.linear;
    return normal.x * (one.x - two.x) + normal.z * (one.z - two.z) + normal.y * (one.y - two.y);
}

// The size of what a hit does: the speed times the mass that takes part
double partInHit(const Frame& a, const Frame& b) {
    const double one = wholeBody(a).bundledMass;
    if (isFixed(b)) return one;
    const double two = wholeBody(b).bundledMass;
    return one * two / (two + one);
}

}  // namespace

bool Contacts::classesMeet(uint8_t a, uint8_t b) {
    // From, to: nothing, led, moving, fixed (0x280fb4)
    static constexpr bool kApart[4][4] = {{true, true, true, true}, {true, true, false, false}, {true, false, false, false}, {true, false, false, true}};
    return !kApart[a & 3][b & 3];
}

bool Contacts::mayTouch(const Pack& a, const Pack& b) {
    return a.added && a.wanted && b.added && b.wanted && !a.gone && !b.gone && classesMeet(a.contactClass, b.contactClass);
}

bool stillMeet(const Pack& a, const Pack& b) { return Contacts::mayTouch(a, b) && a.solidsMade && b.solidsMade; }

void Contacts::start(double now) {
    now_ = now;
    std::erase_if(ignored_, [&](const Ignored& i) { return i.until <= now_ || !i.a->added || !i.b->added || !i.a->isRoot() || !i.b->isRoot(); });
    for (Ignored& i : ignored_) i.begun = true;
}

void Contacts::tidy() {
    const f32 before = now_ - 0.125;
    std::erase_if(axes_, [&](const auto& entry) { return entry.second.used < before; });
}

void Contacts::ignore(Pack& a, Pack& b, double until) {
    if (a.gone || b.gone || !classesMeet(a.contactClass, b.contactClass)) return;
    ignored_.push_back({&a, &b, until});
}

bool Contacts::ignored(const Pack& a, const Pack& b) const {
    return std::any_of(ignored_.begin(), ignored_.end(), [&](const Ignored& i) { return (i.begun || !laterRules) && ((i.a == &a && i.b == &b) || (i.a == &b && i.b == &a)); });
}

void Contacts::forget(const Pack& pack) {
    std::erase_if(ignored_, [&](const Ignored& i) { return i.a == &pack || i.b == &pack; });
}

void Contacts::pair(Pack& a, Pack& b) { pair(a, b, 3); }
void Contacts::pairGround(Pack& a, Solid& ground) { pairGroundWith(a, ground); }

// The later versions ask what hangs on a pack from the last one that came to the first (PS2 0x16ade0, 0x16af80)
Pack& Contacts::child(const Pack& of, size_t i) const { return *of.children[laterRules ? of.children.size() - 1 - i : i]; }

bool Contacts::pair(Pack& a, Pack& b, unsigned with) {
    // The lists may be emptied by what a contact sets off; then the contact says that the two are through
    for (size_t i = 0; i < a.solids.size(); i++)
        for (size_t k = 0; k < b.solids.size(); k++)
            if (a.solids[i]->meets(*b.solids[k]) && touch(*a.solids[i], *b.solids[k]) == After::PacksEnd) return false;
    const auto below = [this](Pack& one, Pack& two, unsigned part) {
        return one.gone || two.gone || !classesMeet(one.contactClass, two.contactClass) || !one.extent.meets(two.extent) || pair(one, two, part);
    };
    if (with & 1)
        for (size_t i = 0; i < a.children.size(); i++)
            if (!below(child(a, i), b, 1)) return false;
    if (with & 2)
        for (size_t i = 0; i < b.children.size(); i++)
            if (!below(a, child(b, i), 2)) return false;
    if (with == 3)
        for (size_t i = 0; i < a.children.size(); i++)
            for (size_t k = 0; k < b.children.size(); k++)
                if (!below(child(a, i), child(b, k), 3)) return false;
    return true;
}

bool Contacts::pairGroundWith(Pack& a, Solid& ground) {
    for (size_t i = 0; i < a.solids.size(); i++)
        if (a.solids[i]->meets(ground) && touch(*a.solids[i], ground) == After::PacksEnd) return false;
    for (size_t i = 0; i < a.children.size(); i++) {
        Pack& part = child(a, i);
        if (classesMeet(part.contactClass, ground.contactClass) && part.extent.meets(ground.extent) && !pairGroundWith(part, ground)) return false;
    }
    return true;
}

// PS2 0x168820, HD 0x221a30. Plain shapes are searched like all others, only without an axis from the last time, and the normals of
// round hulls count for nothing
bool Contacts::meetLater(const Solid& a, const Solid& b, Meeting& out) {
    const Shape &shapeA = *a.shape, &shapeB = *b.shape;
    V3 own;
    V3* axis = &own;
    if ((shapeA.flags | shapeB.flags) & Shape::kPlain) {
        own = firstAxis(a.extent, b.extent);
    } else {
        const auto [entry, fresh] = axes_.try_emplace((uint64_t{a.serial} << 32) | b.serial);
        if (fresh) entry->second.way = firstAxis(a.extent, b.extent);
        entry->second.used = now_;
        axis = &entry->second.way;
    }

    Nearest found;
    Nearness how = nearest(a, b, *axis, found, true);
    if (how == Nearness::Apart) return false;
    const bool inside = how == Nearness::Inside;
    f32 depth = found.depth;
    out.face = inside ? Meeting::Neither : faceOf(found);
    const auto part = [&](const Solid& one, const Solid& two) {
        const Parting p = partingLater(two, one);
        *axis = p.way;
        if (depth <= -p.gap) depth = -p.gap;
    };
    const auto car = [](const Solid& solid) { return solid.frame->pack->kind == static_cast<uint8_t>(PackKind::Car); };
    const auto enough = [&] { return (shapeA.flags & shapeB.flags & Shape::kSolid && !(car(a) && car(b))) || shapeA.type == 3 || shapeB.type == 3; };
    if (!(a.moves || b.moves) || (!inside && enough())) {
        if (inside) part(a, b);
    } else {
        // They would meet within the step: where are they now? With margins so wide that the answer is exact
        Solid nowA = now(a), nowB = now(b);
        if (inside) part(nowA, nowB);
        const f32 margins = a.margin + b.margin;
        nowA.margin = 256.0, nowB.margin = 0;
        how = nearest(nowA, nowB, *axis, found, true);
        if (how == Nearness::Touching) {
            out.face = faceOf(found);
            depth = found.depth + (margins - 256.0);
            if (depth < 0) depth = 0.00390625;  // not yet: the points stay where they are now
        }
    }
    normalize(*axis);
    out.axes[2] = *axis;
    axesAboutZ(out.axes);
    out.a = found.a;
    out.b = found.b;
    out.depth = depth;
    return true;
}

bool Contacts::meet(const Solid& a, const Solid& b, Meeting& out) {
    if (laterRules) return meetLater(a, b, out);
    const Shape &shapeA = *a.shape, &shapeB = *b.shape;
    V3& normal = out.axes[2];
    if ((shapeA.flags | shapeB.flags) & Shape::kPlain) {
        const Solid nowA = now(a), nowB = now(b);
        Parting apart;
        if (shapeA.flags & Shape::kPlain) {
            apart = parting(nowA.extent, nowB.extent, out.a);
            normal = -apart.way;
        } else {
            apart = parting(nowB.extent, nowA.extent, out.a);
            normal = apart.way;
        }
        out.b = out.a;
        out.depth = -apart.gap;
        if (out.depth < 0) out.depth = 0;
        axesAboutZ(out.axes);
        return true;
    }

    const auto [entry, fresh] = axes_.try_emplace((uint64_t{a.serial} << 32) | b.serial);
    if (fresh) entry->second.way = parting(b.extent, a.extent).way;
    entry->second.used = now_;
    V3& axis = entry->second.way;

    Nearest found;
    const Nearness how = nearest(a, b, axis, found);
    if (how == Nearness::Apart) return false;
    const bool inside = how == Nearness::Inside;
    f32 depth = found.depth;
    const auto part = [&](const Solid& one, const Solid& two) {
        const Parting p = parting(two.extent, one.extent);
        axis = p.way;
        if (depth < -p.gap) depth = -p.gap;
    };
    if ((a.moves || b.moves) && lengthSquared(found.round) == 0) {
        const bool cars = a.frame->pack->kind == static_cast<uint8_t>(PackKind::Car) && b.frame->pack->kind == static_cast<uint8_t>(PackKind::Car);
        const bool again = (!(shapeA.flags & Shape::kSolid) || !(shapeB.flags & Shape::kSolid) || cars) && shapeA.type != 3 && shapeB.type != 3;
        if (inside || again) {
            // They would meet within the step: where are they now? With margins so wide that the answer is exact
            Solid nowA = now(a);
            const Solid nowB = now(b);
            if (inside) part(nowA, nowB);
            const V3 laterA = found.a, laterB = found.b;
            const double margin = nowA.margin;
            nowA.margin = 256.0;
            found.depth = 0;
            nearest(nowA, nowB, axis, found);
            if (!inside) {
                const double reach = margin - 256.0 + found.depth;
                if (reach < 0) {
                    // Not yet: the points at the moment of touching
                    const f32 t = depth / (depth - reach);
                    found.a = between(laterA, t, found.a);
                    found.b = between(laterB, t, found.b);
                    depth = kLeastDepth;
                } else {
                    depth = reach;
                }
            }
        }
    } else if (inside) {
        part(a, b);
    }
    normalize(axis);
    normal = axis;
    if (const V3& r = found.round; lengthSquared(r) != 0) {
        const f32 z = r.z * 2.0;
        normal = {r.x * 2.0 + normal.x, r.y * 2.0 + normal.y, normal.z + z};
        normalize(normal);
    }
    axesAboutZ(out.axes);
    out.a = found.a;
    out.b = found.b;
    out.depth = depth;
    return true;
}

bool Contacts::ask(const Solid& a, const Solid& b, const Meeting& meeting, const std::array<V3, 2>& points, const V3& middle, double speed, After& after) {
    const V3& n = meeting.axes[2];
    Contact sides[2];
    const Solid* solids[2] = {&a, &b};
    for (size_t i = 0; i < 2; i++) {
        const Solid &own = *solids[i], &other = *solids[i ^ 1];
        Contact& c = sides[i];
        c.frame = own.frame;
        c.other = other.frame;
        c.shape = own.shape->source;
        c.otherShape = other.shape->source;
        c.form = own.shape;
        c.otherForm = other.shape;
        c.material = own.shape->material;
        c.otherMaterial = other.shape->material;
        c.speed = speed;
        c.depth = meeting.depth;
        c.normal = i ? -n : n;
        c.point = points[i];
        c.otherPoint = points[i ^ 1];
        c.middle = middle;
        c.edge = meeting.face == Meeting::Neither;
    }
    Pack &packA = *a.frame->pack, &packB = *b.frame->pack;
    size_t side = a.shape->priority <= b.shape->priority ? 1 : 0;
    for (int i = 0; i < 2; i++, side ^= 1) {
        const Answer answer = host_.contact(*sides[side].frame->pack, sides[side]);
        if (answer == Answer::Go) continue;
        after = answer == Answer::Ignore ? After::GoOn : After::PacksEnd;
        return false;
    }
    if (speed > kHard) {
        host_.impact(sides[0], f32(partInHit(*a.frame, *b.frame) * speed).value());
        if (!mayTouch(packA, packB)) {
            after = After::PacksEnd;
            return false;
        }
    }
    return true;
}

// PS2 0x168820, HD 0x221a30: the corners of the one that stands on the other's face, in four ways that lean from the normal, are looked at.
// Of them the one furthest away counts and the one furthest beside it
void Contacts::pointsLater(const Solid& a, const Solid& b, const Meeting& meeting, std::vector<ContactPoint>& out) {
    if (meeting.face == Meeting::Neither) return;
    const V3 middle = out.front().place;
    const Axes& m = meeting.axes;
    const bool first = meeting.face == Meeting::Second;
    const Solid& on = first ? a : b;
    const V3 origin = first ? meeting.a : meeting.b, down = first ? -m[2] : m[2];
    const f32 half = meeting.depth * 0.5;
    constexpr double kNear = 0.00390625;
    constexpr float kLeaning = 0.2f;
    std::array<V3, 4> corner;
    size_t count = 0;
    const V3* last = nullptr;
    for (size_t i = 0; i < 4; i++) {
        const V3 way = down + m[i & 1u ? 1 : 0] * (i < 2 ? kLeaning : -kLeaning);
        const V3* p = &on.points[support(on.points, way.x, way.y, way.z)];
        if (p == last) continue;
        last = p;
        V3 local = intoAxes(m, *p - origin);
        if (local.x * local.x + local.y * local.y <= kNear) continue;
        local.z = std::fabs(local.z);
        if (local.z > half) {
            const f32 part = half / local.z;
            local = {local.x * part, local.y * part, half};
            if (local.x * local.x + local.y * local.y <= kNear) continue;
        }
        corner[count++] = local;
    }
    if (count > 1) {
        const f32 x = corner[0].x - corner[count - 1].x, y = corner[0].y - corner[count - 1].y;
        if (x * x + y * y <= 0.00024414062f) count--;
    }
    if (!count) return;
    const V3* best[2] = {&corner[0], nullptr};
    if (count == 2) {
        best[1] = &corner[1];
    } else if (count > 2) {
        for (size_t i = 1; i < count; i++)
            if (best[0]->y * best[0]->y + best[0]->x * best[0]->x < corner[i].y * corner[i].y + corner[i].x * corner[i].x) best[0] = &corner[i];
        f32 beside = 0;
        for (size_t i = 0; i < count; i++) {
            const f32 across = std::fabs(corner[i].x * best[0]->y - corner[i].y * best[0]->x);
            if (beside < across) beside = across, best[1] = &corner[i];
        }
    }
    for (const V3* c : best) {
        if (!c) break;
        const f32 depth = meeting.depth - c->z;
        out.push_back({middle + m[0] * c->x + m[1] * c->y, depth < 0 ? f32(0) : depth, 0.0});
    }
}

void Contacts::points(const Solid& a, const Solid& b, const Meeting& meeting, std::vector<ContactPoint>& out) {
    const V3 middle = out.front().place;
    const Axes& m = meeting.axes;
    const V3& n = m[2];
    const Corners sides[2] = {cornersOf(a, m, meeting.a, -n), cornersOf(b, m, meeting.b, n)};
    if (sides[0].count < 2 || sides[1].count < 2) return;

    // Where a corner of one lies over the edge of the other, not further away than the depth allows
    std::array<Corner, 8> over;
    size_t count = 0;
    const f32 half = meeting.depth * 0.5;
    for (size_t s = 0; s < 2; s++) {
        const Corners &own = sides[s], &other = sides[s ^ 1];
        for (size_t i = 0; i < own.count; i++) {
            const Corner& c = own.list[i];
            if (c.wide == 0.0) continue;
            for (size_t k = 0; k < other.count; k++) {
                const Corner &from = other.list[(k + other.count - 1) % other.count], &to = other.list[k];
                const f32 before = angleBetween(c.angle, from.angle, kTurn), behind = angleBetween(c.angle, to.angle, kTurn);
                if (!(before < 0 && behind > 0)) continue;
                const f32 t = before / (before - behind);
                double wide = (to.wide - from.wide) * t + from.wide;
                if (c.wide < wide) wide = c.wide;
                const double gap = std::fabs(c.out - ((to.out - from.out) * t + from.out));
                const f32 stored = gap;
                if (gap * wide > half) wide = half / stored;
                if (wide > kLeastWide) over[count++] = {stored, wide, c.angle};
                break;
            }
        }
    }

    const Corner* best[2] = {};
    f32 widest = kLeastWide;
    for (size_t i = 0; i < count; i++)
        if (over[i].wide > widest) widest = over[i].wide, best[0] = &over[i];
    if (!best[0]) return;
    f32 furthest = 0.0;
    for (size_t i = 0; i < count; i++) {
        const double angle = angleBetween(best[0]->angle, over[i].angle, kTurn);
        if (std::fabs(angle) <= kNearlyEighth) continue;
        const double across = std::fabs(sine(angle)) * over[i].wide;
        if (across > furthest) furthest = across, best[1] = &over[i];
    }
    for (const Corner* corner : best) {
        if (!corner) break;
        const double wide = corner->wide;
        const auto [s, c] = sineCosine(corner->angle);
        const f32 hx = c * m[1].x, hy = c * m[1].y, hz = c * m[1].z, kx = s * m[0].x, ky = s * m[0].y;
        const f32 wayY = ky + hy, wayZ = s * m[0].z + hz;
        const f32 y = wayY * wide, z = wayZ * wide;
        const double depth = meeting.depth - wide * corner->out;
        out.push_back({{(kx + hx) * wide + middle.x, middle.y + y, middle.z + z}, 0.0 > depth ? 0.0 : depth, 0.0});
    }
}

Contacts::After Contacts::touch(Solid& a, Solid& b) {
    Frame &frameA = *a.frame, &frameB = *b.frame;
    if (frameA.still && frameB.still) return After::GoOn;
    if (!frameA.pack->solidsMade || !frameB.pack->solidsMade) return After::PacksEnd;
    const Shape &shapeA = *a.shape, &shapeB = *b.shape;
    Meeting meeting;
    if (!meet(a, b, meeting)) return After::GoOn;

    // The later versions take the points on the surfaces, and for the speed the shortened arms that the force will have too (PS2 0x168820, HD 0x221be0).
    // With the full ones something small that whirls comes back faster from each contact than it went in
    const V3& n = meeting.axes[2];
    const V3 onA = laterRules ? meeting.a - n * shapeA.radius : meeting.a, onB = laterRules ? meeting.b + n * shapeB.radius : meeting.b;
    const f32 z = onB.z + onA.z;
    const V3 middle{(onB.x + onA.x) * 0.5, (onB.y + onA.y) * 0.5, z * 0.5};
    const auto shortened = [&](const Frame& frame, V3 arm) {
        if (laterRules && !isFixed(frame)) shortenArm(frame, arm);
        return arm;
    };
    const V3 armA = shortened(frameA, (laterRules ? onA : middle) - frameA.pose.position), armB = shortened(frameB, (laterRules ? onB : middle) - frameB.pose.position);
    const f32 speed = closing(frameB, frameA, n, armB, armA);
    After after = After::GoOn;
    std::array<V3, 2> places;
    if (laterRules) {
        places = {frameA.pose.position + armA, frameB.pose.position + armB};
    } else {
        const f32 za = n.z * shapeA.radius, zb = n.z * shapeB.radius;
        places[0] = {meeting.a.x - n.x * shapeA.radius, meeting.a.y - n.y * shapeA.radius, meeting.a.z - za};
        places[1] = {n.x * shapeB.radius + meeting.b.x, n.y * shapeB.radius + meeting.b.y, zb + meeting.b.z};
    }
    if (!ask(a, b, meeting, places, middle, speed, after)) return after;

    std::vector<ContactPoint> all{{middle, meeting.depth, 0.0}};
    if (shapeA.flags & shapeB.flags & Shape::kManyPoints && meeting.depth > kLeastDepth && speed <= kOnePointFrom) {
        if (laterRules) pointsLater(a, b, meeting, all);
        else points(a, b, meeting, all);
    }

    bool anyFast = false;
    std::array<f32, ContactForce::kMost> speeds;
    std::array<bool, ContactForce::kMost> fast{};
    for (size_t i = 0; i < all.size(); i++) {
        ContactPoint& p = all[i];
        if (!laterRules) {
            p.armA = p.place - frameA.pose.position, p.armB = p.place - frameB.pose.position;
        } else if (!i) {
            p.armA = armA, p.armB = armB;
        } else {
            const V3 aside = p.place - middle;
            p.armA = shortened(frameA, armA + aside), p.armB = shortened(frameB, armB + aside);
        }
        const double s = closing(frameB, frameA, n, p.armB, p.armA);
        speeds[i] = s;
        fast[i] = !laterRules && s > kFast;
        anyFast |= fast[i];
    }
    const Materials::Material &one = materials_.list.at(shapeA.material), &two = materials_.list.at(shapeB.material);
    const double bounce = materials_.bounce[one.bounce][two.bounce];
    std::array<ContactPoint, ContactForce::kMost> kept;
    size_t count = 0;
    for (size_t i = 0; i < all.size(); i++) {
        if (fast[i] != anyFast) continue;
        ContactPoint& p = kept[count++] = all[i];
        const double out = (p.depth < 1.0 ? static_cast<double>(p.depth) : 1.0) * 2.0;
        const f32 back = bounce * speeds[i];
        p.target = out > back ? out : static_cast<double>(back);
    }
    ContactForce::add(frameA, frameB, {kept.data(), count}, meeting.axes, materials_.friction[one.friction][two.friction], anyFast, laterRules);
    return After::GoOn;
}

}  // namespace rerun::physics

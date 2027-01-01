#include "world/bursts.h"

#include <algorithm>
#include <cmath>

#include "data/disc.h"
#include "funcs/arena.h"
#include "funcs/panels.h"
#include "physics/car.h"
#include "physics/soft_body.h"
#include "world/camera.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::Pose;
using physics::V3;

constexpr double kGlows = 0.075, kShines = 0.11666667;  // seconds
constexpr float kStarSeen = 128;
constexpr size_t kInitialTracks = 16;  // reachable slots at HD 0x1b47d4
constexpr size_t kMostTracks = 1024;    // ours. Among dozens of cars somebody always sees every strip, and none would be free again

double since(const World& world, uint32_t born) { return (world.ticks() - born) / 120.0; }

double part(Random& random) { return random.next() * static_cast<double>(3.051851e-05f); }
double aside(Random& random) { return random.next() * static_cast<double>(6.103702e-05f) - 1.0; }

}  // namespace

void Bursts::step(const World& world) {
    if (!world.setup.rules.overdrive() && pieces_.empty()) return;
    stepTracks(world);
    std::erase_if(shields_, [&](const SeenShield& arc) { return world.stepCount() - arc.born >= arc.seconds * World::kStepsPerSecond; });
    std::erase_if(pieces_, [&](const Piece& p) {
        return p.panelExpiry ? world.time() >= p.panelExpiry : since(world, p.born) >= p.lasts;
    });
    std::erase_if(glows_, [&](const Glow& g) { return since(world, g.born) >= (g.size > 0 ? kGlows : kShines); });
    pulseStrength_ = {world.beat.pulse() ? world.beat.strength() : 0, pulseStrength_[0]};

    // 0x1abc80. Even the first picture shows the end of one step.
    const double step = world.stepLength();
    const V3 pull = world.gravity();
    for (Piece& p : pieces_) {
        const pita::Object& root = p.pack->objects.at(p.pack->frames.at(0).object);
        // HD 0x1abdf0 and 0x1abe84. All three HD smoke roots have drag
        // 256, mass 128 and zero gravity. Xbox smoke rises without drag.
        const bool hdSmoke = p.xboxSmokeInHD();
        const double drag = hdSmoke ? 2.0 : static_cast<double>(root.number(0x64)) / root.number(0x14);
        const double slows = drag / (drag * step + 1.0);
        // As for every other frame, the later versions make no more than one of its gravity (match_body.cpp)
        const float weight = world.setup.rules.overdrive() ? std::min(root.number(0x24), 1.0f) : root.number(0x24);
        const double falls = hdSmoke ? 0.0 : weight * (1.0 - slows * step);
        p.speed.linear += (pull * falls - p.speed.linear * slows) * step;
        p.speed.angular = p.speed.angular * (1.0 - slows * 0.5 * step);
        p.place.position += p.speed.linear * step;
        physics::turnBy(p.place.turn, p.speed.angular * step);
    }
}

// Share the launch and all random draws. When the two versions differ,
// each needs a stable identity for interpolation across a live switch.
void Bursts::addSmoke(Piece puff, const pita::Pack* hdBall) {
    if (puff.pack != hdBall || puff.pack->layout == pita::Layout::Xbox) {
        puff.smoke = Piece::Smoke::Original;
        pieces_.push_back(puff);
        if (!hdBall) return;
        puff.smoke = Piece::Smoke::HD;
        puff.number = ++made_;
        puff.pack = hdBall;
    }
    pieces_.push_back(puff);
}

// PS2 0x230330, also used by shocks. Begin below the source by the
// first step of upward travel. The first picture follows that step.
void Bursts::flame(const World& world, const pita::Pack* mesh, const V3& at, const V3& speed, double scale) {
    Piece p{};
    const double size = (part(random_) * 0.5 + 0.75) * scale;
    p.speed.angular = {0, 0, aside(random_) * 5.0};
    p.speed.linear = {speed.x, speed.y, (part(random_) * 4.0 + 8.0) * size + speed.z};
    const double z = aside(random_);
    p.place.turn = {std::sqrt(std::max(0.0, 1.0 - z * z)), 0, 0, z};
    const double x = aside(random_) * 0.125 * size, y = aside(random_) * 0.125 * size;
    p.place.position = {x + at.x, y + at.y, static_cast<double>(at.z) - p.speed.linear.z * world.stepLength()};
    p.sizes = {static_cast<float>(size * 0.875), static_cast<float>(size * 1.25), static_cast<float>(size * 0.625), static_cast<float>(size * 0.125)};
    p.lasts = part(random_) * 0.1 + 0.15;
    if (!mesh) return;
    p.pack = mesh, p.number = ++made_, p.born = world.ticks();
    pieces_.push_back(p);
}

// PS2 0x2986c0. A wide source has a row along the frame's Y axis,
// with a slower row of grey smoke one scale behind it.
void Bursts::fire(const World& world, const physics::Pose& source, const V3& speed, float scale, float width, bool smoke) {
    const LevelData& pictures = world.data().laterPictures();
    const auto* mesh = pictures.pack("dwFlameMesh");
    if (!width) return flame(world, mesh, source.position, speed, scale);

    const int count = static_cast<int>(width * 4 / scale) + 1;
    const V3 across = physics::axisY(source.turn);
    const auto offset = [&](int i) { return across * (width * ((2.0 * i + part(random_) + 0.5 - count) / count)); };
    for (int i = 0; i < count; ++i) flame(world, mesh, source.position + offset(i), speed, scale);
    if (!smoke) return;
    const auto* grey = pictures.pack("dwBubble0");  // pidSmokeGrey, PS2 0x2ade40
    if (!grey) return;
    const V3 behind = source.position - physics::axisX(source.turn) * static_cast<double>(scale);
    for (int i = 0; i < count; ++i) {
        Piece p{grey, ++made_, world.ticks(), 0, {}, {}, {}};
        p.place.position = behind + offset(i);
        const double chance = part(random_);
        const float size = static_cast<float>((0.875 + chance * 0.25) * 24);
        p.sizes = {size * 1.5f, size * 1.5f, size * 0.375f, size * 0.125f};
        p.lasts = 2 + chance * 0.5;
        const double x = aside(random_), y = aside(random_), z = aside(random_), whole = std::sqrt(0.25 + x * x + y * y + z * z);
        p.place.turn = {0.5 / whole, x / whole, y / whole, z / whole};
        p.speed.linear.z = size * 8 * (1 + part(random_) * 0.125);
        addSmoke(p, grey);
    }
}

void Bursts::shock(const World& world, const V3& at, const V3& speed, double strength) {
    glows_.push_back({++made_, world.ticks(), at, static_cast<float>(strength * 1.5 + 1.5), {}});
    const double step = world.stepLength();
    // pidFlame and pidSmokeWhite of the later smoosh_handler. The Xbox's
    // dwBubble2 rises on its own and has no damping.
    const LevelData& pictures = world.data().laterPictures();
    const auto* fireMesh = pictures.pack("dwFlameMesh");
    const auto* smoke = pictures.pack("dwBubble2");
    // Flames (0x1b1758, numbers from 0x1b1728)
    for (int i = static_cast<int>(strength * 4 + 0.5) + 1; i > 0; i--) flame(world, fireMesh, at, speed, strength + 1);
    // Smoke (0x244270, numbers from 0x244230)
    for (int i = static_cast<int>(strength * 2 + 0.5) + 1; i > 0; i--) {
        Piece p{};
        const double chance = part(random_), size = chance * 0.75 + 0.75, fast = size * 4.0;
        const double x = aside(random_), y = aside(random_), z = aside(random_), whole = std::sqrt(0.25 + x * x + y * y + z * z);
        p.place.turn = {0.5 / whole, x / whole, y / whole, z / whole};
        const double aheadX = aside(random_) * fast, aheadY = aside(random_) * fast;
        p.speed.linear = {aheadX + speed.x, aheadY + speed.y, (part(random_) + 0.5) * fast + speed.z};
        p.speed.angular = p.speed.linear * 0.25;
        p.place.position = at + p.speed.linear * step;
        p.sizes = {static_cast<float>(size * 0.5), static_cast<float>(size * 1.5), static_cast<float>(size * 0.375), static_cast<float>(size * 0.0625)};
        p.lasts = chance * 0.25 + 0.2;
        if (!smoke) continue;
        p.pack = smoke, p.number = ++made_, p.born = world.ticks();
        addSmoke(p, smoke);
    }
}

// PS2 0x2c22b0, 0x230750. Empty sprite batch: two sparks at most, along the fuse's X axis.
void Bursts::fuse(const World& world, const physics::Pose& place, const V3& speed, int count) {
    const auto* spark = world.data().laterPictures().pack("dwSpark");
    if (!spark) return;
    for (int i = 0; i < std::min(2, count); ++i) {
        Piece p{spark, ++made_, world.ticks(), 0, {}, {}, {}};
        p.place.position = place.position - speed * (part(random_) * world.stepLength());
        const V3 way = rotate(place.turn, {13 + part(random_) * 3, aside(random_) * 8, aside(random_) * 8});
        p.place.turn = physics::along(way);
        p.speed.linear = speed + way;
        p.lasts = 0.15 + part(random_) * 0.1;
        p.sizes = {0.375f, 0.75f, 0.375f, 0.046875f};
        pieces_.push_back(p);
    }
}

// PS2 0x235d00, HD 0x1c2b54. The first ring rolls out from a flash lying on the ground.
// The second either spreads flat or rises through the middle.
void Bursts::explosion(const World& world, const V3& at, const pita::Pack& ball, const pita::Pack* hdBall, double scale, bool stalk) {
    physics::Ray ray{{at.x, at.y, at.z + 2}, {0, 0, -1}, 4.5};
    ray.meets = {false, false, false, true};
    ray.later = true, ray.thick = 0.5;
    physics::RayHit hit;
    const bool ground = world.space->ray(ray, hit);
    const V3 middle = ground ? hit.point : at;
    physics::Axes axes;
    if (ground) axes[2] = hit.normal, physics::axesAboutZ(axes);
    star(world, {middle, physics::bringZ(axes[2])}, 3 * scale, 0xc8ffff);
    const auto puff = [&](double angle, double out, double high, double turn, double size, double lasts, bool second) {
        const auto a = physics::sineCosine(angle);
        Piece p{&ball, ++made_, world.ticks(), lasts, {}, {}, {}};
        p.speed.linear = physics::fromAxes(axes, {a.cosine * out, a.sine * out, high});
        p.speed.angular = physics::fromAxes(axes, {-a.sine * turn, a.cosine * turn, 0});
        p.place.position = middle;
        if (second) p.place.position += p.speed.linear * static_cast<double>(world.stepLength());
        const float s = static_cast<float>(size);
        p.sizes = {0.25f * s, s, second && !stalk ? s : 0.75f * s, 0.0625f * s};
        addSmoke(p, hdBall);
    };
    for (int i = 0; i < 12; ++i) {
        const double size = 1 + aside(random_) * 0.25, radius = size * scale;
        puff(i * 0.5235987902, radius * 8, ground ? radius * 18 : 0, (2 - size) * 5, radius * (stalk ? 3 : 4), size * 0.75, false);
    }
    for (int i = 0; i < 14; ++i) {
        const double angle = i * 0.4487989545;
        if (stalk) {
            const double rise = part(random_) * 0.875, size = rise + 0.125;
            const double high = rise * scale * 18 * (ground ? 1.0 : (i & 1) ? -0.75 : 0.75);
            puff(angle, rise * scale * 2, high, (size + 0.75) * 5, size * scale * 3, 0.625 + rise * 0.25, true);
        } else {
            const double direction = angle + part(random_) * 0.35;
            const double size = 1 + aside(random_) * 0.25, radius = size * scale;
            puff(direction, radius * 8, radius * 4 * (1 + aside(random_) * 0.25), (size - 2) * 4, radius * 2.25, size * 0.75, true);
        }
    }
}

namespace {
physics::Q4 anyTurn(Random& random) {
    const double x = aside(random), y = aside(random), z = aside(random), whole = std::sqrt(0.25 + x * x + y * y + z * z);
    return {0.5 / whole, x / whole, y / whole, z / whole};
}
std::array<float, 4> sized(double size, std::array<double, 4> by) {
    return {static_cast<float>(size * by[0]), static_cast<float>(size * by[1]), static_cast<float>(size * by[2]), static_cast<float>(size * by[3])};
}
}  // namespace

// HD 0xae4a8, 0x1fd70: grey smoke away from a surface that looks along the z axis
void Bursts::puffs(const World& world, int count, const Pose& from, double fast, double spin) {
    const auto* grey = world.data().laterPictures().pack("dwBubble0");
    if (!grey) return;
    for (count = std::min(count, 8); count > 0; --count) {
        const double chance = part(random_), size = std::min(fast, 2.0) * (chance * 0.5 + 0.75);
        Piece p{grey, ++made_, world.ticks(), chance * 0.25 + 0.2, {}, {}, sized(size, {0.5, 1.5, 0.375, 0.0625})};
        p.place.turn = anyTurn(random_);
        const double x = aside(random_), y = aside(random_), z = part(random_) + 0.5;
        p.speed.linear = rotate(from.turn, V3{x, y, z} * (size * 1.5));
        p.speed.angular = p.speed.linear * spin;
        p.place.position = from.position + p.speed.linear * (2.0 * world.stepLength());
        addSmoke(p, grey);
    }
}

// HD 0xaeaa0: bits of what was hit, thrown up
void Bursts::chips(const World& world, int count, const Pose& from, const pita::Pack* mesh) {
    if (!mesh) return;
    for (; count > 0; --count) {
        const double chance = part(random_), size = (chance * 0.5 + 0.75) * 1.25;
        Piece p{mesh, ++made_, world.ticks(), chance * 0.5 + 0.5, {}, {}, sized(size, {0.75, 1.5, 2.5, 2.5})};
        p.place.turn = anyTurn(random_);
        const double x = aside(random_), y = aside(random_), z = part(random_) * 0.25 + 0.125;
        p.speed.linear = rotate(from.turn, V3{x, y, z} * size);
        p.place.position = from.position + p.speed.linear * double(world.stepLength());
        p.speed.linear.z = p.speed.linear.z + 7;
        pieces_.push_back(p);
    }
}

// HD 0x1b1a60
void Bursts::spark(const World& world, const V3& at, const V3& speed) {
    const auto* mesh = world.data().laterPictures().pack("dwSpark");
    if (!mesh) return;
    Piece p{mesh, ++made_, world.ticks(), part(random_) * 0.1 + 0.15, {at, physics::along(speed)}, {speed, {}}, {0.375f, 0.75f, 0.375f, 0.046875f}};
    pieces_.push_back(p);
}

// HD 0x1861f8: the burning fuse of a small bomb
void Bursts::topSpark(const World& world, const Pose& place, const V3& speed) {
    const double up = part(random_) * 4 + 12, y = aside(random_) * 6, x = aside(random_) * 6;
    spark(world, place.position + rotate(place.turn, {0, 0, 0.625f}), speed + rotate(place.turn, V3{x, y, up}));
}

// HD 0xae8a0: 1 to 8 of them, none into the surface
void Bursts::sparks(const World& world, int count, const Pose& from) {
    const V3 up = axisZ(from.turn);
    for (count = std::clamp(count, 1, 8); count > 0; --count) {
        const double x = aside(random_), y = aside(random_), z = aside(random_);
        V3 speed = V3{x, y, z} * 22.0;
        speed = speed - up * (2.0 * std::min(0.0, static_cast<double>(dot(up, speed))));
        spark(world, from.position, speed);
    }
}

// HD 0x1b1288
void Bursts::flash(const World& world, const V3& at, double size) { glows_.push_back({++made_, world.ticks(), at, static_cast<float>(size), {}}); }

// HD 0xafbc8: what a blade leaves in the air for a moment
void Bursts::cut(const World& world, const Pose& from) {
    const auto* mesh = world.data().laterPictures().shownBy("dw_pinkstar");
    if (!mesh) return;
    const V3 way = axisX(from.turn) * 4.0;
    pieces_.push_back({mesh, ++made_, world.ticks(), 0.08333330, from, {way, way * 4.0}, {0.25f, 0.5f, 1, 1.5f}});
}

// HD 0x243580: white smoke and debris all along the longest way through it
void Bursts::shatter(const Frame& frame, const pita::Pack* debris) {
    const World& world = frame.world;
    const auto& box = funcs::boxOf(frame);
    const auto& place = frame.place();
    const V3& half = box.half;
    const int longest = half.x > half.y && half.x > half.z ? 0 : half.y > half.z ? 1 : 2;
    const int second = (longest + 1) % 3, third = (longest + 2) % 3;
    const double length = half[longest], size = std::clamp(length * 0.375, 1.0, 3.0), longer = std::clamp(length * 0.375, 1.0, 1.75);
    const int count = std::clamp(static_cast<int>(length * 1.5), 2, 12);
    const V3 middle = point(place, box.centre), axis = physics::axesOf(place.turn)[static_cast<size_t>(longest)];
    const auto offset = [&](int i, double along) {
        V3 at;
        at[longest] = (2.0 * i + 2.0 * along - count) * length / count;
        at[second] = aside(random_) * half[second] * 0.5;
        at[third] = aside(random_) * half[third] * 0.5;
        return rotate(place.turn, at);
    };
    const auto spin = [&](V3 way) {
        normalize(way);
        return cross(way, axis);
    };
    if (const auto* white = world.data().laterPictures().pack("dwBubble2"))
        for (int i = 0; i < count; ++i) {
            const double along = part(random_), chance = part(random_);
            Piece p{white, ++made_, world.ticks(), (chance * 0.175 + 0.2) * longer, {}, {}, sized(size * (chance * 0.5 + 0.75), {0.5, 1.5, 0.375, 0.0625})};
            p.place.turn = anyTurn(random_);
            const V3 at = offset(i, along);
            p.speed = {at * 2.0, spin(at) * 4.0};
            p.place.position = middle + at;
            addSmoke(p, white);
        }
    if (!debris) return;
    for (int i = 0; i < count; ++i) {
        const double along = part(random_);
        Piece p{debris, ++made_, world.ticks(), 0, {}, {}, {1, 1, 1, 0.0625f}};
        p.place.turn = anyTurn(random_);
        const V3 at = offset(i, along);
        const double chance = part(random_) + 1;
        p.speed = {at * 2.5, spin(at) * 3.0};
        p.speed.linear.z = chance * 6;
        p.place.position = middle + at;
        p.lasts = chance * 0.5 + 0.25;
        pieces_.push_back(p);
    }
}

// HD 0x20140
void Bursts::parts(const World& world, int count, const Pose& from, const pita::Pack* mesh) {
    if (!mesh) return;
    for (; count > 0; --count) {
        Piece p{mesh, ++made_, world.ticks(), 0, from, {}, {1, 1, 1, 1}};
        const double a = aside(random_), b = aside(random_), c = aside(random_), x = aside(random_), y = aside(random_), z = part(random_) + 0.25;
        p.speed = {V3{x, y, z} * 6.0, V3{a, b, c} * 3.0};
        p.place.position += p.speed.linear * 0.25;
        p.lasts = z + 0.5;
        pieces_.push_back(p);
    }
}

// HD 0x13e2f8: a hard hit shakes a copy of one of a car's small panels off
void Bursts::loosePanel(const Pack& car, const Pose& from) {
    const World& world = car.world;
    const auto panel = funcs::anyPanel(car, random_);
    if (!panel) return;
    V3 way = axisZ(from.turn) * -6.0;
    Piece p{panel->mesh, ++made_, world.ticks(), part(random_) * 0.5 + 1.25, panel->place, {way, {}}, {1, 1.25f, 1.25f, 0}};
    normalize(way);
    p.speed.angular = cross(way * 2.0, {0, 0, 1});
    pieces_.push_back(p);
}

// HD 0x8ac80. The way since the last cloud gets one for each stretch of
// a cloud's width, so a fast source leaves a closed chain behind.
void Bursts::trail(const World& world, const Frame& source, const pita::Pack& ball, const V3& now, V3& last, double scale) {
    if (!world.onAScreen(source.place().position, kStarSeen)) return;
    const double wide = physics::pictureBox(ball, ball.frames.front()).half.x * 2.5 * scale;
    V3 way = now - last;
    double left = std::sqrt(dot(way, way));
    if (!(left >= wide)) return;
    const V3& speed = source.speed().linear;
    if (dot(speed, speed) < 16) {
        last = now;
        return;
    }
    way = way * (1 / left);
    if (left > wide * 12) left = wide;
    const float rate = ball.packObject().number(0x28);
    const double lasts = rate >= 0.125f ? 1.0 / rate : 0.5;
    for (int most = 8; most > 0 && left > 0; --most) {
        if (left > wide) {
            left -= wide;
            last += way * wide;
        } else {
            left = 0;
            last = now;
        }
        Piece p{&ball, ++made_, world.ticks(), 0, {}, {}, {}};
        const V3 slow = speed * 0.0625;
        const double x = aside(random_), y = aside(random_), z = aside(random_), whole = std::sqrt(0.25 + x * x + y * y + z * z);
        p.speed = {slow + V3{x, y, z}, V3{x, y, z} * 0.125};
        p.place.position = last + slow * (15.0 * world.stepLength());
        p.place.turn = {0.5 / whole, x / whole, y / whole, z / whole};
        const double chance = part(random_) * 0.3 + 0.85;
        const float size = static_cast<float>(chance * 2 * scale);
        p.sizes = {size * 0.875f, size, size, size * 0.0625f};
        p.lasts = chance * lasts;
        addSmoke(p, &ball);
    }
}

// HD 0x1e0308. Rank visible views by the sum of the three distances
// in camera space. Split screens double it (0x1c9698, 0x1c97c0,
// 0x1c98d0). The first view wins ties.
static const Camera* effectView(const World& world, const V3& at, float closest, float nearPlane = 0) {
    const Camera* best = nullptr;
    for (const auto& camera : world.cameras) {
        const V3 p = physics::pointBack(camera->place, at);
        const float x = p.x.value(), y = std::abs(p.y.value()), z = std::abs(p.z.value());
        const float depth = x - nearPlane;
        if (depth <= 0 || y * Camera::kView > depth || z * Camera::kView > depth * Camera::kPicture) continue;
        const float reach = (x + y + z) * (world.setup.viewsOnScreen > 1 ? 2.f : 1.f);
        if (reach < closest) closest = reach, best = camera.get();
    }
    return best;
}

// HD 0x1ca560 checks the growing box against the view planes. Keep the
// reuse decision on the step clock, independent of display rate and width.
bool Bursts::Track::visible(const World& world) const {
    for (const auto& camera : world.cameras) {
        const auto axes = physics::axesOf(camera->place.turn);
        const auto outside = [&](const V3& n) {
            const V3 corner{n.x < 0 ? low.x : high.x, n.y < 0 ? low.y : high.y, n.z < 0 ? low.z : high.z};
            return dot(n, corner - camera->place.position) <= 0;
        };
        const V3 up = axes[0] * double(Camera::kPicture);
        const V3 side = axes[1] * double(Camera::kView), height = axes[2] * double(Camera::kView);
        if (!outside(axes[0] + side) && !outside(axes[0] - side) && !outside(up + height) && !outside(up - height)) return true;
    }
    return false;
}

// HD 0x28bf58, 0x28d228. Only a wheel already on a strip may
// continue making a mark when it barely touches the ground.
void Bursts::skid(const Pack& car, const Frame& wheel, const physics::TyrePrint& print) {
    const World& world = car.world;
    if (!effectView(world, car.root().place().position, 64)) return;
    const uint32_t step = world.stepCount();
    Track* track = nullptr;
    for (Track& t : tracks_)
        if (t.wheel == wheel.id && t.jumps == car.jumps) {
            track = &t;
            break;
        }
    // HD 0x289030 stores displacement from rest at wheel +0.
    const float compression = print.depth.value() - 0.5f;
    if (!track && compression < 0.03125f) return;

    const V3 side = print.across * funcs::boxOf(wheel).half.y;  // wheel frame +108
    const V3 a = print.at - side, b = print.at + side;
    SeenSkid::Edge edge{a + print.advance, b + print.advance, 0};
    SeenSkid::Edge previous = edge;
    if (track) {
        auto& rows = track->rows;
        previous = rows.back().now;
        if (rows.size() > 1) {
            auto& settled = rows[rows.size() - 2];
            settled.before = settled.now;
            // Replace the prediction with this step's contact (0x28d2d0).
            rows.back().now.a = a;
            rows.back().now.b = b;
            rows.back().before = previous;
        }
        edge.strength = 0.5f + 2 * compression;  // 0x28d380, not clamped
    }

    // HD 0x403064 overwrites the last row at 16. Start another strip
    // on the last settled row so the next one can still move and taper.
    constexpr size_t kRows = 16;
    const bool start = !track || track->rows.size() == kRows;
    if (start) {
        std::optional<std::array<SeenSkid, 2>> join;
        if (track) {
            track->wheel = 0;
            track->touched = step;
            auto& rows = track->rows;
            join = std::array{rows[kRows - 2], rows.back()};
            join->front().first = true;
            rows.pop_back();
        }
        // HD 0x1b47d4 skips held and recently visible strips. Its cursor
        // (i + 1) & 47 reaches 16 slots. Grow when all are still in use.
        track = nullptr;
        const size_t candidates = tracks_.size() >= kInitialTracks ? tracks_.size() : 0;
        for (size_t i = 0; i < candidates; ++i) {
            Track& candidate = tracks_[nextTrack_];
            nextTrack_ = (nextTrack_ + 1) % tracks_.size();
            if (!candidate.wheel && step - candidate.seen > 1 && candidate.touched != step) {
                track = &candidate;
                break;
            }
        }
        if (!track && tracks_.size() >= kMostTracks)
            for (Track& t : tracks_)
                if (!t.wheel && t.touched != step && (!track || t.touched < track->touched)) track = &t;
        if (!track) track = &tracks_.emplace_back();
        track->wheel = wheel.id;
        track->jumps = car.jumps;
        track->rows.clear();
        track->rows.reserve(kRows);
        if (join) track->rows.assign(join->begin(), join->end());
        track->low = track->high = edge.a;
    }
    track->touched = step;
    track->rows.push_back({edge, previous, track->rows.empty()});
    const size_t begin = start ? 0 : track->rows.size() - 1;
    for (size_t j = begin; j < track->rows.size(); ++j) {
        const auto& row = track->rows[j].now;
        for (int i = 0; i < 3; ++i) {
            track->low[i] = std::min({track->low[i], row.a[i], row.b[i]});
            track->high[i] = std::max({track->high[i], row.a[i], row.b[i]});
        }
    }
}

void Bursts::stepTracks(const World& world) {
    const uint32_t step = world.stepCount();
    for (size_t i = 0; i < tracks_.size(); ++i) {
        Track& t = tracks_[i];
        if (t.touched != step) {
            if (step - t.touched <= 2)
                for (auto& row : t.rows) row.before = row.now;
            if (t.wheel) {
                // 0x28cf60: discard the predicted end and taper the previous row.
                t.wheel = 0;
                t.rows.pop_back();
                if (!t.rows.empty()) t.rows.back().now.strength = 0;
            }
        }
        if (t.rows.size() > 1 && t.visible(world)) t.seen = step;
        // The extra slots only carry marks while the original ones are
        // busy. Once reusable, leave them empty until needed again.
        else if (i >= kInitialTracks && !t.wheel && step - t.seen > 1 && step - t.touched > 1)
            t.rows.clear();
    }
}

// HD 0x13c9bc checks the car. 0x1b1498 checks the launched piece
// separately, widening the view by moving its apex back 12 units.
void Bursts::panel(const Frame& car, const pita::Pack& part, const physics::Pose& at) {
    const World& world = car.world;
    if (!effectView(world, car.place().position, 128)) return;
    const auto launch = funcs::launchPanel(car, at.position, panelRandom_);
    constexpr std::array<float, 4> sizes{1, 1.25f, 1.25f, 0};  // 0x431534
    if (!effectView(world, at.position, part.distances.end * sizes[1], -12)) return;
    // 0x1b16e4 rounds the absolute deadline at the world clock's precision.
    const float seconds = static_cast<float>(launch.seconds);
    pieces_.push_back({&part, ++made_, world.ticks(), seconds, at, launch.speed, sizes, world.time() + seconds, car.pack->id});
}

void Bursts::debris(const World& world, const pita::Pack& piece, const physics::Pose& at, const physics::Motion& speed, double lasts, const Sizes& sizes) {
    // The later discs only have meshes of one frame here. A fish of the first disc has some, and is shown at rest
    if ((piece.frames.size() != 1 && piece.layout != pita::Layout::Xbox) || static_cast<double>(pieces_.size()) * world.cameraNearness() > 128) return;
    const auto sees = [&](const Ref<Camera>& c) { return c->sees(at.position, piece.packObject().number(0x14) * sizes[1], world.cameraNearness(), -12); };
    if (std::ranges::none_of(world.cameras, sees)) return;
    pieces_.push_back({&piece, ++made_, world.ticks(), lasts, at, speed, sizes});
}

// PS2 0x268650: eight splinters leave the ice along `out`, each a little to its own side, and up
void Bursts::ice(const World& world, const V3& at, const V3& out, const pita::Pack& shard) {
    for (int i = 0; i < 8; i++) {
        const V3 axis{aside(random_), aside(random_), aside(random_)};
        const double whole = 1.0 / std::sqrt(squared(axis) + 0.0625);
        const physics::Pose from{at, {0.25 * whole, axis.x * whole, axis.y * whole, axis.z * whole}};
        V3 speed = V3{aside(random_), aside(random_), aside(random_)} * 8.0;
        speed += out * (4.0 - dot(speed, out));
        speed.z += 4.0f;
        debris(world, shard, from, {speed, cross(speed, out)}, part(random_) * 0.5 + 0.75, {0.75f, 1.25f, 1.25f, 0});
    }
}

// 0x13cae0, even when the car is out of sight.
V3 Bursts::dent() {
    return V3{aside(panelRandom_), aside(panelRandom_), aside(panelRandom_)} * 0.125;
}

// HD 0x28c534, 0x24fba0. Each point touches the enlarged ellipsoid
// in a direction across the chosen view. Arcs live independently of
// the car in the effect list (0x1b0e08).
void Bursts::shield(const Frame& frame) {
    const World& world = frame.world;
    const auto& place = frame.place();
    const Camera* camera = effectView(world, place.position, 64);  // 0x289720
    if (!camera) return;
    const auto plane = physics::bringZ(camera->place.position - place.position);
    const auto& box = funcs::boxOf(frame);
    const double pad = (box.half.x + box.half.y + box.half.z) * 0.25;
    const V3 size = box.half + V3(pad, pad, pad);
    const auto stretch = [&](const V3& v) { return V3(v.x * size.x, v.y * size.y, v.z * size.z); };
    // 0x28c57c calls 0x3c5fbc for the same pulse byte as the light.
    for (int n = world.beat.pulse() ? 4 : 2; n; --n) {
        SeenShield arc;
        arc.born = world.stepCount();
        arc.speed = frame.speed().linear * 0.75;
        arc.pull = -arc.speed;
        // 0x3c5be0, one draw per arc from the effects stream.
        const float angle = static_cast<float>(part(random_)) * 6.2831855f;
        for (size_t i = 0; i < arc.points.size(); ++i) {
            const auto sc = physics::sineCosine(angle + (static_cast<float>(i) - 1) * 0.5f);
            const V3 d = rotateBack(place.turn, rotate(plane, {sc.cosine, sc.sine, 0}));
            V3 v = stretch(d);
            normalize(v);
            arc.points[i] = point(place, box.centre + stretch(v));
        }
        if (effectView(world, arc.points[1], 64)) shields_.push_back(arc);  // 0x1b0e5c
    }
}

// PS2 0x2bdb50, HD 0xffe40: each step a line at the edge of the body, away from where it goes
void Bursts::wake(const Frame& frame, float surface) {
    const World& world = frame.world;
    const auto& place = frame.place();
    const auto speed = frame.speed();
    physics::Axes axes;
    axes[0] = speed.linear, axes[2] = {0, 0, 1};
    physics::straighten(axes, 2, 0);
    const double side = aside(random_);
    V3 out = axes[1] * side - axes[0] * (1.0 - std::abs(side));
    normalize(out);
    // 0x18c4a0
    const auto& box = funcs::boxOf(frame);
    const V3 way = rotateBack(place.turn, out);
    V3 far(way.x * box.half.x, way.y * box.half.y, way.z * box.half.z);
    normalize(far);
    V3 at = point(place, box.centre + V3(far.x * box.half.x, far.y * box.half.y, far.z * box.half.z));
    at.z = surface;
    const V3 arm = at - place.position;
    const auto most = [](V3 v, double limit) {
        v.z = 0;
        const double size = std::sqrt(physics::squared(v));
        return size > limit ? v * (limit / size) : v;
    };
    const V3 pull = most(cross(cross(arm, speed.angular), speed.angular), 32);
    const V3 goes = most(speed.linear + cross(speed.angular, arm), 16);
    at = at + goes * (0.09375 * 0.5);
    SeenShield line;
    line.born = world.stepCount();
    line.points = {at, at - goes * 0.09375, at - (goes * 0.1875 - pull * 0.09375)};
    line.speed = goes * 0.875 + axes[1] * side;
    line.pull = goes * -0.875;
    line.seconds = 0.375f;
    line.white = true;
    if (effectView(world, line.points[1], 64)) shields_.push_back(line);
}

// PS2 0x22d790, called with the victim at 0x266bb0. Stretch the directions
// in the struck frame twice, normalizing between the two stretches.
void Bursts::star(const Pack& struck, uint32_t colour) {
    const World& world = struck.world;
    const physics::Pose& place = struck.root().place();
    const Camera* camera = nearestCamera(world, place.position);
    if (!camera || !camera->sees(place.position, kStarSeen, world.cameraNearness())) return;
    const physics::Box& box = funcs::boxOf(struck.root());
    Glow star{++made_, world.ticks(), point(place, box.centre), 0, {}, colour};
    const V3 side = rotateBack(place.turn, axisY(camera->place.turn)), up = rotateBack(place.turn, axisZ(camera->place.turn));
    const double extra = (part(random_) + 1) * 0.25 * (box.half.x + box.half.y + box.half.z);
    const V3 half = box.half + V3(extra, extra, extra);
    const auto stretch = [&](const V3& v) { return V3(v.x * half.x, v.y * half.y, v.z * half.z); };
    double angle = part(random_) - 1.1780972;
    for (V3& way : star.ways) {
        const double own = aside(random_) * 0.25 + angle;
        const auto turn = physics::sineCosine(own);
        V3 direction = stretch(side * turn.cosine + up * turn.sine);
        normalize(direction);
        way = rotate(place.turn, stretch(direction));
        angle += 0.7853981852531433;
    }
    glows_.push_back(star);
}

// HD 0x1b0a98, PS2 0x22dbd0. The contact supplies the plane of the star.
void Bursts::star(const World& world, const physics::Pose& place, double radius, uint32_t colour) {
    if (!world.onAScreen(place.position, kStarSeen)) return;
    Glow flash{++made_, world.ticks(), place.position, 0, {}, colour};
    double angle = part(random_) - 1.1780972;
    for (V3& way : flash.ways) {
        const auto a = physics::sineCosine(angle + aside(random_) * 0.375);
        way = rotate(place.turn, {a.cosine, a.sine, 0}) * radius;
        angle += 0.7853981852531433;
    }
    glows_.push_back(flash);
}

// 0x1abc80, 0x1ad560, 0x1acb88
void Bursts::show(const World& world, Picture& picture) const {
    picture.pulseStrength = pulseStrength_;
    picture.shields = shields_;
    picture.skids.clear();
    for (const Track& t : tracks_)
        if (t.rows.size() > 1) picture.skids.insert(picture.skids.end(), t.rows.begin(), t.rows.end());
    for (const Piece& p : pieces_) {
        // 0x1ac040 computes the remaining fraction first.
        const double gone = p.panelExpiry ? 1.f - (p.panelExpiry - world.time()) / static_cast<float>(p.lasts) : since(world, p.born) / p.lasts;
        const double left = 1 - gone;
        SeenBall seen;
        seen.maker = SeenBall::kTemporary, seen.number = p.number, seen.ball = p.pack, seen.place = p.place, seen.middle = p.place.position;
        seen.size = static_cast<float>(left * left * left * p.sizes[0] + 3 * left * left * gone * p.sizes[1] + 3 * left * gone * gone * p.sizes[2] + gone * gone * gone * p.sizes[3]);
        seen.film = static_cast<float>(gone);
        if (p.smoke != Piece::Smoke::Shared) seen.hdLighting = p.smoke == Piece::Smoke::HD;
        float range = p.pack->packObject().number(0x14);
        if (p.xboxSmokeInHD()) {
            // The later meshes are opaque. Xbox uses signal 15 even on
            // a temporary puff, where no trail or cloud sets that signal.
            seen.fifteen = 1;
            seen.outlineRange = range = 117.61905f;  // HD smoke packs +14
        }
        seen.nearest = 1, seen.end = range * p.sizes[1];
        seen.outlined = true, seen.outlinedWithin = std::min(seen.end * 0.5f, 75.0f);
        if (p.panelExpiry) seen.pack = p.panelCar, seen.hdLighting = true;
        picture.balls.push_back(seen);
    }
    for (const Glow& g : glows_) {
        const double left = 1 - since(world, g.born) / (g.size > 0 ? kGlows : kShines);
        if (left <= 0) continue;
        SeenGlow seen{g.number, g.at, 0, 1, {}};
        if (g.size > 0) {
            seen.size = static_cast<float>((1.5 - left) * g.size);
        } else {
            seen.size = static_cast<float>(2.5 - left * 1.75);
            seen.bright = static_cast<float>(left * (0.75 + (world.beat.pulse() ? world.beat.strength() * 0.125 : 0.0)));
            seen.ways = g.ways, seen.colour = g.colour;
        }
        picture.glows.push_back(seen);
    }
}

}  // namespace rerun::world

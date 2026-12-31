#include "funcs/fire_ball.h"

#include "physics/space.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

void FireShared::load(world::Fields& f) {
    if (f.has("scale")) {
        f("scale", scale), f("width", width);
        if (!(scale > 0 && std::isfinite(scale) && width >= 0 && width * 4 / scale < 0x1p31f))
            throw FormatError("invalid fire scale or width");
        return;
    }
    f("offset", offset), f("speed", speed), f("height", height), f("sepDist", distance);
    f("pointCount", points), f("columnCount", columns), f("bubblePid", ball);
}

void Fire::runs(bool on) {  // 0x5f430
    ball = nullptr;
    if (!on) return;
    began = world.time(), ends = kNever;
    const auto& s = static_cast<const FireShared&>(*shared);
    if (s.scale > 0) return;
    ball = world.makeBatch(s.ball);
    if (ball && !ball->shared->data.film) ball = nullptr;
    if (ball) ball->setPlace(worldPlace());
}

// PS2 0x298d60. Like World::drawAll, count every visible pack once per
// step, independently of the number of cameras or display pictures.
void Fire::drawn() { lastDraw = world.ticks(); }

void Fire::step() {  // PS2 0x2986c0
    const auto& s = static_cast<const FireShared&>(*shared);
    if (!s.scale || ends != kNever || world.ticks() - lastDraw >= 16) return;
    // The original staggers emitters by address bits 6..8. Use the
    // instance number so that moving an allocation changes nothing.
    const uint32_t phase = world.ticks() + id * 4;
    if (phase & 7) return;
    world.bursts.fire(world, {worldPoint(), frame->place().turn}, frame->speed().linear, s.scale, s.width, !(phase & 31));
}

void Fire::receive(const world::Message& message, const world::Delivery& delivery) {  // 0x5f0c0
    if (message.kind != world::MessageKind::SetSwitch || static_cast<const world::SetSwitch&>(message).value != 3 || !acts()) return Func::receive(message, delivery);
    if (world.time() < ends) ends = world.time();
}

void Fire::drop() {
    ball = nullptr;
    Func::drop();
}

void Fire::state(world::StateHash& h) const {
    Func::state(h);
    h.add(began), h.add(ends);
}

void Fire::show(world::Picture& picture) const {  // 0x5f5f0
    if (!ball || !acts()) return;
    const FireShared& s = static_cast<const FireShared&>(*shared);
    const V3 middle = worldPoint(), across = physics::axisY(frame->place().turn), speed = frame->speed().linear;
    const V3 step{static_cast<double>(s.distance) * across.x, static_cast<double>(s.distance) * across.y, static_cast<double>(s.distance) * across.z};
    const double half = s.columns * 0.5 - 0.5;
    V3 foot{middle.x - step.x * half, middle.y - f32(step.y * half), middle.z - f32(step.z * half)};
    const physics::Q4 lean = physics::bringZ({-speed.x, -speed.y, 64.0 - speed.z});
    const V3 up = physics::axisZ(lean);
    // A life goes from 0 to 1; `at` counts whole ones too
    const f32 apart = 1.0 / s.points, sinceBegin = (static_cast<double>(began) - world.time()) * s.speed;
    const f32 sinceEnd = ends == kNever ? 0.0 : (static_cast<double>(ends) - world.time()) * s.speed;
    f32 at = static_cast<double>(world.time()) * s.speed;
    const auto whole = [](double lives) { return physics::toNearest(lives - 0.5); };
    world::SeenBall seen;
    seen.pack = pack()->id, seen.maker = id, seen.ball = &ball->shared->data, seen.fire = shared->data, seen.middle = middle;
    for (int column = 0; column < s.columns; column++) {
        for (int point = 0; point < s.points; point++, seen.number++) {
            const f32 now = at;
            at = at + apart;
            const int32_t life = whole(now);
            if (life == whole(static_cast<double>(now) + sinceBegin) || life > whole(static_cast<double>(now) + sinceEnd)) continue;
            const f32 part = static_cast<double>(now) - life;
            uint32_t r = chance + (0x125u + static_cast<uint32_t>(point) * 0x1a2829u) * static_cast<uint32_t>(life);
            const auto next = [&] { return r = r * 0x343fd + 0x269ec3; };
            r = next() >> 16;
            const int side = 1 - static_cast<int>(r & 2);
            const auto aside = [&](double most) { return f32(((next() >> 17) * static_cast<double>(6.103702e-05f) - 1.0) * most); };
            const f32 x = aside(s.offset.x), y = aside(s.offset.y);
            const double turn = side * static_cast<double>(s.offset.z) * part + (next() >> 17) * static_cast<double>(3.051851e-05f);
            seen.place.turn = lean;
            physics::turnAbout(seen.place.turn, 2, f32(turn * static_cast<double>(6.2831855f)));
            const double rise = (static_cast<double>(s.height) - std::abs(x.value()) - std::abs(y.value())) * part;
            const double wide = part - static_cast<double>(part) * part * 0.5;
            seen.place.position = {x * wide + up.x * rise + foot.x, y * wide + f32(up.y * rise) + foot.y, f32(up.z * rise) + static_cast<double>(foot.z)};
            seen.film = f32(static_cast<double>(part) * 1.25 + 0.134f);
            seen.life = static_cast<uint32_t>(life);
            picture.balls.push_back(seen);
        }
        foot = {static_cast<double>(step.x) + foot.x, static_cast<double>(step.y) + foot.y, static_cast<double>(step.z) + foot.z};
        at = static_cast<double>(at) + 0.625;
    }
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dwFireBallHack, rerun::funcs::FireShared, rerun::funcs::Fire);
}

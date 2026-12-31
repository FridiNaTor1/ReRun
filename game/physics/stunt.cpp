#include "physics/stunt.h"

#include <algorithm>
#include <cmath>

#include "io/text.h"
#include "physics/car.h"
#include "physics/constraints.h"
#include "physics/soft_body.h"

namespace rerun::physics {
namespace {

constexpr float kTwoPi = 6.28318548202514648f;

bool none(const V3& v) { return dot(v, v) == 0; }

// How a stick is taken: it has to move by nearly all of its way to be taken for something else. 0: nothing new
int taken(int8_t& last, f32 now) {
    if (!(std::abs(last - now) > 0.875)) return 0;
    last = static_cast<int8_t>(std::floor(now + 0.5));
    return last;
}

// Only the later rules throw cars this way. The ray uses the underside
// of the HD picture, which can differ from the wheel contacts. Check
// the measured source height so replacement bodies keep their own box.
double underside(const Frame& frame) {
    const auto& pack = *frame.pack->data;
    const Box box = pictureBox(pack, *frame.data);
    const double local = box.centre.z - box.half.z;
    if (frame.pack->kind != 6 || frame.parent || pack.layout == pita::Layout::HD) return local;
    struct Height {
        std::string_view car;
        double source;
        float hd;
    };
    static constexpr Height heights[] = {
        {"rhkungpow", -0.4992232918739319, -1.625000000f},
        {"rhbt", -1.050770342350006, -0.800000072f},
        {"jhbtbruno", -0.8000000417232513, -0.800000072f},
        {"rhshtumpy", -0.9001537561416626, -0.824000001f},
        {"rhrodzilla", -1.1933341026306152, -1.350000024f},
        {"rhskully", -1.0620465278625488, -1.200000048f},
        {"rhdominique", -0.7012121379375458, -0.930000007f},
        {"rhwackula", -0.5, -0.750000000f},
        {"rhchuck", -1.0765897631645203, -1.050000072f},
        {"rhfowlmouth", -1.0022709369659424, -1.000000000f},
    };
    const double inFile = local - (pack.later ? pack.moved[2] : 0.0f), kSame = 1e-6;
    for (const auto& height : heights)
        if (std::abs(inFile - height.source) < kSame && sameText(pack.name, height.car)) return height.hd;
    return local;
}

// Whether something of the arena is in the way from one place to another: up to one unit before it, or, `beyond`, twice as far (PS2 0x1b8ec0)
bool meets(Space& space, const V3& from, const V3& to, bool beyond, RayHit& hit) {
    Ray ray;
    ray.from = from;
    ray.along = to - from;
    const double whole = normalizeLength(ray.along), length = beyond ? whole * 2.0 : whole - 1.0;
    if (length <= 0) return false;
    ray.length = length;
    ray.onlyFixed = true;
    ray.meets = {false, false, false, true};
    ray.thick = 0.25;
    ray.later = true;
    return space.ray(ray, hit);
}

}  // namespace

void Stunts::protect(double seconds) { shield = static_cast<uint8_t>(std::floor(seconds * kStepRate + 0.5)); }

void Stunts::endStep(bool shoots) {
    if (shield) shield--;
    if (shoots && doing) shield = 0;
}

Stunts::Begins Stunts::begin(const StuntWish& wish, bool helpless) {
    f32 high = wish.up, side = wish.left;
    if (wish.leftShoulder && wish.rightShoulder) {
        high = 1, side = 0;
        shoulder = 0;
    } else if (!wish.leftShoulder && !wish.rightShoulder) {
        shoulder = 0;
    } else if (++shoulder == 3) {
        high = 0, side = wish.leftShoulder ? 1 : -1;
    }
    Begins out;
    out.up = taken(up, high);
    out.left = taken(left, side);
    out.side = side;
    if (out.up && out.left) (std::abs(high) > std::abs(side) ? out.left : out.up) = 0;
    if (wish.boost != boost) {
        boost = wish.boost;
        out.boost = boost && stock && !helpless;
    }
    return out;
}

void boost(Car& car) {
    Frame& frame = *car.frame;
    const FrameData& body = *frame.body;
    const Axes axes = axesOf(frame.pose.turn);
    const double force = body.mass * kStepRate * 0.5 * (car.data.topSpeed * 2.0 - dot(axes[0], frame.speed.linear));
    Push::add(frame, {fromAxes(axes, {force, force * car.steer, force * car.tilt * 0.5}), axes[2] * (car.steer * body.inertia.x * kStepRate * 2.0)});
    // Its front jumps up, unless something that flies it holds it stiff (PS2 0x1c0720, HD 0x2897e0)
    if (car.control.flags & CarControl::kStiff) return;
    SoftBodies& all = frame.pack->space->softBodies();
    if (SoftBody* soft = all.bend(frame)) {
        const f32 length = all.shape(frame)->half.x;
        soft->bendTo({V3{-length, 0, 0}, V3{0, 0, length}, V3{length, 0, length * 2.0}}, 32, 0);
    }
}

void throwOver(Car& car, const V3& way, double seconds, double keeps, bool rolls, const V3& up, double gravity) {
    if (car.frame->priority) return;
    const V3 ground = car.ground;
    car.set(thrown(rolls, seconds));
    throwOver(*car.frame, ground, way, seconds, keeps, rolls, up, gravity);
}

CarControl thrown(bool rolls, double seconds) {
    CarControl control = CarControl::lasting(rolls ? seconds * 0.5 : 0.216667f, 2);
    control.flags = CarControl::kDisableDriving | CarControl::kDisableStickiness | CarControl::kDisableFlightStabilizer | CarControl::kEndsOnGround;
    return control;
}

void throwOver(Frame& frame, const V3& ground, const V3& way, double seconds, double keeps, bool rolls, const V3& up, double gravity) {
    if (frame.priority) return;
    const bool over = !none(way), stands = !none(ground);

    Space& space = *frame.pack->space;
    const V3 middle = frame.pose.position, speed = frame.speed.linear;
    V3 away = stands ? ground : up;
    f32 time = seconds;
    bool high = false;
    if (!stands) {
        // Which way it looks where something is near; faces and what lies flat count the most
        constexpr double kNear = 6;
        f32 least = kNear;
        for (const Near& it : space.around(middle, kNear)) {
            if (dot(it.normal, it.point - middle) > 0) continue;
            const double flat = it.normal.z + 1.0;
            away = away + it.normal * (it.depth * it.depth * (flat * flat) * (it.onFace ? 4.0 : 0.25));
            least = std::min(least, f32(kNear - it.depth));
        }
        normalize(away);
        high = least > 3;
        if (least == kNear) {
            time = 4;
        } else if (high) {
            // When it is down there: two of Newton's steps from 1
            double t = 1;
            for (int i = 0; i < 2; i++)
                if (const double falls = gravity * t + speed.z; falls != 0) t -= (0.5 * gravity * t * t + speed.z * t + least) / falls;
            time = std::max(t, 0.5);
        }
    }

    V3 to = speed * keeps;
    if (over) {
        if (const double back = dot(way, to); back < 0) to = to - way * (back / dot(way, way));
        to = to + way * 16.0;
    }
    normalize(away);
    to = to - away * dot(to, away);
    if (away.z > 0.5) {
        const V3 far = to * time;
        if (dot(far, far) > 4) {
            // If it would fly into something it goes there, and not farther
            const V3 start{middle.x, middle.y, middle.z + underside(frame) + 0.25};
            const V3 top{start.x + far.x * 0.75, start.y + far.y * 0.75, start.z + far.z * 0.75 - 0.125 * time * time * gravity};
            RayHit hit;
            if (!meets(space, start, top, false, hit) && meets(space, top, start + far, true, hit)) to = (hit.point - start) * (1.0 / time);
        }
        to.z = to.z - 0.5 * (time > 1 ? 1.0 : static_cast<double>(time)) * gravity;
    } else {
        to = to + away * 8.0;
    }

    // It comes down upright on what is there, or, when there is time for it, looking to where it flies; and else goes round once more on the way
    const V3 roof = axisZ(frame.pose.turn);
    V3 turning;
    if ((high || dot(roof, away) <= 0.125 || keeps == 0) && to.x * to.x + to.y * to.y > 144) {
        turning = axisAngle(turnOver(frame.pose.turn, bringZThenX(away, to)));
    } else {
        const f32 angle = turnBetween(roof, away, turning);
        if (!over && rolls && angle > 0.0078125 && (high || angle < 0.7853982f)) turning = turning * (1.0 - kTwoPi / angle);  // PS2 0x1b8ec0
        V3 axis = cross(away, way);
        normalize(axis);
        if (over && rolls && dot(axis, turning) < 1.125) turning = turning + axis * kTwoPi;
    }
    turning = turning * (1.0 / time);
    space.drag(frame, {to * 2.0 - speed, turning * 2.0 - frame.speed.angular}, 32);
}

void pushTo(Frame& frame, const V3& at, const V3& way, double speed) {
    if (isFixed(frame)) return;
    V3 arm = at - frame.pose.position;
    shortenArm(frame, arm);
    arm = arm * 0.5;
    const double missing = speed - dot(frame.speed.linear + cross(frame.speed.angular, arm), way);
    if (missing <= 0) return;
    const V3 force = way * (missing / yieldAt(frame, way, arm) * kStepRate);
    frame.pack->space->push(frame, {force, cross(arm, force)});
}

}  // namespace rerun::physics

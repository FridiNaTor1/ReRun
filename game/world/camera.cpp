#include "world/camera.h"

#include <algorithm>
#include <cmath>
#include <tuple>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/planner.h"
#include "funcs/walker.h"
#include "physics/joints.h"
#include "physics/number.h"
#include "world/pack.h"
#include "world/state_hash.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::arcTangent;
using physics::Axes;
using physics::axesOf;
using physics::axisX;
using physics::axisY;
using physics::f32;
using physics::Q4;
using physics::V3;

// Variables of the original's console, `cam_...` (0x2a34bc to 0x2a34f4); seconds that a spring needs, distances in metres
constexpr float kLeastDistance = 7.0f;                             // min_dist
constexpr float kStillMost = 12.0f, kStillLeast = 6.0f;            // stunned_max_dist, stunned_min_dist
constexpr float kSecondsAhead = 0.25f, kSecondsAside = 0.25f, kSecondsUp = 0.5f;  // dt_x_, dt_y_, dt_z_default
constexpr float kSecondsBlocked = 0.0625f;                         // dt_underground
constexpr float kSecondsStill = 0.125f;                            // dt_lin_stunned
constexpr float kSecondsTilt = 0.125f, kSecondsTiltOutOfControl = 0.325f;  // dt_ang_default, dt_ang_out_of_control
constexpr float kSecondsTurn = 0.15f;                              // dt_turn
constexpr float kTurnDamping = 1.0f, kDamping = 1.1f;              // AngularDampRatio, linearDampRatio

constexpr float kStick = 0.75f;  // from here on the right stick looks around

constexpr float kUnseenMost = 0.5f;  // ours: seconds that the later camera stays far from a car it does not see

struct View {
    float tilt, distance;
};
constexpr View kViewList[Camera::kViews] = {{1, 1}, {2, 2}, {5, 3}, {8, 4}, {10, 5}, {13, 6}, {14, 7}, {18, 9}, {30, 16}};  // 0x2a3470

// HD 0x4b9418, PS2 0x32df30: how far down it looks (radians), how far away it is and how much it goes along with the car's turning
struct LaterView {
    float tilt, distance, along;
};
constexpr LaterView kLaterViews[] = {{0.08726646f, 5, 1}, {0.2268928f, 7, 0.375f}, {0.3141593f, 8, 0}};
constexpr int kLaterNear = 0, kLaterFar = 2;

// 0x1a7750, 0x1a7720, 0x1a76e0: a damped spring that stays stable with any step
struct Spring {
    f32 way, speed;

    Spring(double seconds, double damping, double step) {
        const f32 frequency = 1.0 / seconds;
        const double f = 6.0 * frequency;  // 0x2c0048
        way = f * f * 0.25;
        speed = 0.75 * f * damping;
        const double reach = step * way + speed, soft = 1.0 / (step * reach + 1.0);
        way = soft * way;
        speed = reach * soft;
    }
    // 0x1a7790
    void move(f32& at, f32& atSpeed, double to, double toSpeed, double step) const {
        const double v = ((to - at) * way + (toSpeed - atSpeed) * speed) * step + atSpeed;
        atSpeed = v;
        at = step * v + at;
    }
};

struct Flat {
    f32 x, y;
};
Flat flatUnit(const V3& v) {  // 0x1e34a0
    const double squared = v.y * v.y + v.x * v.x;
    if (!(squared > 0.0)) return {0, 1};
    const double s = 1.0 / std::sqrt(squared);
    return {v.x * s, v.y * s};
}

// The square of a - b, whose z has not been to memory before
double squaredWay(const V3& a, const V3& b) {
    const f32 x = a.x - b.x, y = a.y - b.y;
    const double z = a.z - b.z;
    return x * x + y * y + z * z;
}

// PAL 0x1f2030. The identity in the contact matrix keeps all pivots nonzero.
V3 solveContacts(Axes rows, V3 push) {
    for (int i = 0; i < 3; ++i) {
        int pivot = i;
        for (int j = i + 1; j < 3; ++j)
            if (std::abs(rows[j][i]) > std::abs(rows[pivot][i])) pivot = j;
        std::swap(rows[i], rows[pivot]);
        std::swap(push[i], push[pivot]);
        const f32 scale = 1.0 / rows[i][i];
        rows[i] = rows[i] * scale;
        push[i] *= scale;
        for (int j = 0; j < 3; ++j) {
            if (j == i) continue;
            push[j] -= push[i] * rows[j][i];
            rows[j] -= rows[i] * rows[j][i];
        }
    }
    return push;
}

// PAL 0x241e20, HD 0x1e2fc0. Sweep a metre about the eye. Deeper penetrations have more weight when several surfaces meet at a corner.
// It also keeps `near` away from the gaze, where what it is higher counts half and what it is lower not at all
bool clearEye(physics::Space& space, double near, const V3& from, const V3& eye, const V3& gaze, V3& correction) {
    Axes rows;
    V3 push;
    bool hit = false;
    V3 off = eye - gaze;
    off.z = std::max(0.0, off.z * 0.5);
    if (const double far = std::sqrt(physics::squared(off)); far < near) {
        normalize(off);
        const double depth = near - far;
        for (int i = 0; i < 3; ++i) rows[i] += off * (depth * 0.5 * off[i]);
        push += off * (depth * 0.5 * depth);
        hit = true;
    }
    for (const auto& surface : space.around(eye, 1, &from)) {
        const V3& n = surface.normal;
        const f32 depth = 1 + dot(surface.point - eye, n);
        if (depth <= 0 || (depth >= 1 && dot(surface.point - from, n) >= 0)) continue;
        if (eye.z <= gaze.z && n.z < -0.5) continue;
        const double weight = 32 * depth;
        for (int i = 0; i < 3; ++i) rows[i] += n * (weight * n[i]);
        push += n * (weight * depth);
        hit = true;
    }
    if (hit) correction = solveContacts(rows, push);
    return hit;
}

}  // namespace

Angles anglesOf(const V3& way) {  // 0x12c1c0
    return {arcTangent(way.y, way.x), arcTangent(way.z, std::sqrt(way.y * way.y + way.x * way.x))};
}
V3 wayOf(const Angles& a) {  // 0x12bff0
    const f32 flat = physics::cosine(a.tilt);
    return {physics::cosine(a.turn) * flat, physics::sine(a.turn) * flat, physics::sine(a.tilt)};
}

Camera::Camera(World& w) : Object(w) { setView(kUsualView, 0); }

Ref<Camera> Camera::behind(World& world, Pack& car) {
    const Ref<Camera> camera = new Camera(world);
    camera->watch(&car);
    camera->place = car.root().place();
    camera->place.position -= physics::axisX(camera->place.turn) * 32.0;
    camera->place.position.z += 32.0;
    camera->lookAt = car.root().place().position;
    camera->fresh_ = true;
    camera->wanted = camera->place.position;
    camera->before = camera->place;
    return camera;
}

void Camera::shock(float seconds) {
    if (world.setup.rules.overdrive()) shock_ = std::max(shock_, seconds);
}

void Camera::watch(Pack* car) {
    if (watched.get() == car) return;
    watched = car;
    if (!car) return;
    offset = {};
    if (world.setup.rules.overdrive()) {  // HD 0x1e0fa8, PS2 0x240740
        const physics::Box& box = funcs::boxOf(car->root());
        offset.z = (static_cast<double>(box.centre.z) - box.half.z + 3.5) * (car->kind() == 6 ? 1.0 : 0.15f);
        return;
    }
    // The place of the player's function on the car, else of the last function that plans a computer's way
    for (const Ref<Func>& func : car->funcs) {
        const std::string_view name = func->shared->className();
        if (name == "rtf_player" || name == "rtf_planner") offset = func->shared->place.position;
        if (name == "rtf_player") break;
    }
}

void Camera::lookOn(Pack& car, std::optional<size_t> player) {
    onlooker = player;
    watch(&car);
    const physics::Pose& at = car.root().place();
    place.turn = physics::bringZThenX(world.up(), axisX(at.turn));
    place.position = at.position - axisX(place.turn) * 12.0 + V3{0, 0, 6};
    lookAt = at.position, wanted = place.position;
    speed = car.root().speed().linear, turning = {};
    before = place, shown_.reset(), jumps++;
    forget();
}

void Camera::forget() {
    rank_ = mode == Mode::Face ? 2 : 0;
    going_ = lookFixed_ = still_ = false;
}

void Camera::goTo(const V3& to, const V3* look, bool cut, uint8_t rank) {
    if (rank < rank_) return;
    rank_ = rank;
    going_ = true;
    lookFixed_ = look != nullptr;
    if (look) lookAt = *look;
    wanted = to;
    if (cut) {
        if (cutTo_ && squaredWay(*cutTo_, to) == 0) shown_ = place;
        else shown_.reset(), jumps++;
        cutTo_ = to, cuts_ = true;
        speed = {};
        place.position = to;
    }
}

void Camera::begin() {
    before = shown_.value_or(place);
    shown_.reset();
    if (!std::exchange(cuts_, false)) cutTo_.reset();
}

void Camera::standStill(uint8_t rank) {
    if (rank < rank_) return;
    rank_ = rank;
    still_ = true;
}

namespace {

struct StandStill final : Object {
    using Object::Object;
    Ref<Camera> camera;
    float until = 0;
    uint8_t rank = 0;
    void drop() override { camera = {}; }
};

}  // namespace

void Camera::standStillFor(float seconds, uint8_t rank) {
    const Ref<StandStill> order = new StandStill(world);
    order->camera = this;
    order->until = static_cast<float>(static_cast<double>(world.time()) + seconds);
    order->rank = rank;
    world.eachStep({[](World& w, Object* object, int) {  // 0x12a940
                        auto* o = static_cast<StandStill*>(object);
                        const Pack* car = o->camera->watched.get();
                        if (car && car->active && w.time() <= o->until) o->camera->standStill(o->rank);
                        else w.endEachStep(o);
                    },
                    order, 0});
}

void Camera::setView(int view, float turn) {
    if (view < 0 || view >= kViews) view = 0;
    const View& v = kViewList[view];
    ahead = wayOf({turn, -(static_cast<double>(v.tilt) * 0.017453292f)});
    distance = v.distance;
}

void Camera::Side::see(int view) {
    ahead = wayOf({0, -static_cast<double>(kLaterViews[view].tilt)});
    distance = kLaterViews[view].distance;
}

Camera::Side Camera::side() const {
    Side out;
    out.lookAt = lookAt, out.wanted = wanted, out.speed = speed, out.turning = turning, out.ahead = ahead, out.lean = lean_, out.shock = shock_, out.unseen = unseen_;
    out.place = place, out.before = before, out.distance = distance;
    out.cameraWas = place, out.speedWas = speed, out.jumpsWas = jumps, out.shockWas = shock_;
    return out;
}

void Camera::stepBeside(Side& side, const Ray& ray, std::optional<int> view) {
    const Side mine = this->side();
    const uint32_t old = jumps;
    const auto orders = std::tuple(going_, lookFixed_, still_, rank_, shock_, lean_, fresh_, unseen_);
    side.before = side.place;
    if (jumps != side.jumpsWas) side.place = side.before = place, side.speed = speed, side.turning = turning;
    else side.place.position += place.position - side.cameraWas.position, side.speed += speed - side.speedWas;
    if (!lookFixed_) lookAt = side.lookAt;
    if (!going_) wanted = side.wanted;
    else if (squaredWay(wanted, place.position) == 0) wanted = side.place.position;  // told to stay where it is
    place = side.place, speed = side.speed, turning = side.turning, ahead = side.ahead, distance = side.distance;
    unseen_ = side.unseen;
    lean_ = side.lean, shock_ = shock_ > side.shockWas ? std::max(side.shock, shock_) : side.shock;
    if (world.setup.rules.overdrive()) follow(ray, view.value_or(kLaterUsual));
    else step(ray, view ? kLaterViews[*view].along : 0.5f);
    side.unseen = unseen_;
    side.lean = lean_, side.shock = shock_, side.cuts += jumps - old, jumps = old;
    side.place = place, side.speed = speed, side.turning = turning, side.lookAt = lookAt, side.wanted = wanted;
    lookAt = mine.lookAt, wanted = mine.wanted, speed = mine.speed, turning = mine.turning, ahead = mine.ahead, place = mine.place, distance = mine.distance;
    std::tie(going_, lookFixed_, still_, rank_, shock_, lean_, fresh_, unseen_) = orders;
}

void Camera::changeView(int by) {
    if (rank_) return;
    const Angles from = anglesOf(ahead);
    int view = 0;
    while (view < kViews && distance.value() != kViewList[view].distance) view++;
    if (view < kViews) view += by;
    setView(std::clamp(view, 3, 7), from.turn.value());
}

const match::PlayerInput* Camera::input() const {
    if (onlooker) return *onlooker < world.players.size() ? &world.players[*onlooker].input : nullptr;
    for (const Player& player : world.players)
        if (player.car.get() == watched.get()) return &player.input;
    return nullptr;
}

void Camera::step(const Ray& ask) {
    if (world.setup.rules.overdrive() && mode != Mode::Face) follow(ask, kLaterUsual);
    else step(ask, 0.5f);
}

void Camera::step(const Ray& ask, float followDrive) {
    if (held) return;
    const double seconds = world.stepLength();
    const Pack* car = watched.get();
    if (car && !(car->active && car->shallBeActive)) car = nullptr;
    const funcs::Car* driving = car ? funcs::carOf(*car) : nullptr;

    V3 look = ahead;
    f32 far = distance;
    std::array<f32, 3> times{kSecondsAhead, kSecondsAside, kSecondsUp};
    f32 damping = kDamping, turnDamping = kTurnDamping, tiltTime = kSecondsTilt;
    bool inTheAir = false;    // gallops or flies
    bool goAround = true;     // never through the car
    Behaviour behaviour = Behaviour::Freeze;

    V3 middle = lookAt, carSpeed;
    Axes carAxes;
    f32 carTurning;
    if (!car) {
        if (!going_) wanted = place.position;
    } else {
        if (const match::PlayerInput* in = input()) {
            const float x = match::PlayerInput::value(in->cameraX), y = match::PlayerInput::value(in->cameraY);
            if (std::fabs(x) > kStick || std::fabs(y) > kStick) {
                Angles angles = anglesOf(look);
                if (!(std::fabs(y) > kStick)) {
                    if (x > kStick) {
                        angles.turn = 2.8274333f;
                        goAround = false;
                    } else {
                        angles = {0, -0.47123894f};
                        far = far + far;
                    }
                } else if (!(std::fabs(x) > kStick)) {
                    angles.turn = y > 0 ? 1.5707964f : -1.5707964f;
                } else if (x > 0) {
                    angles.turn = y > 0 ? 2.3561945f : -2.3561945f;
                } else {
                    angles.turn = y > 0 ? 0.7853982f : -0.7853982f;
                    far = far * 1.5;
                }
                times = {0.125, 0.125, 0.125};
                tiltTime = 0.125;
                damping = 1.0;
                look = wayOf(angles);
            }
        }
        if (!driving) {
            behaviour = car->kind() == 10 ? Behaviour::Cruise : Behaviour::OutOfControl;
        } else {
            using State = funcs::Car::State;
            switch (driving->state()) {
                case State::FromStop: behaviour = Behaviour::FromRest; break;
                case State::FromCruise: behaviour = Behaviour::FromCruise; break;
                case State::Turn: behaviour = Behaviour::Corner; break;
                case State::Brake: behaviour = Behaviour::Brake; break;
                case State::Spinout: behaviour = Behaviour::OutOfControl; break;  // unless `controlThroughSpinout`, which is off
                case State::Gallop: behaviour = Behaviour::FromRest, inTheAir = true; break;
                case State::Flight: behaviour = Behaviour::OutOfControl, inTheAir = true; break;
                default: behaviour = Behaviour::Cruise; break;
            }
        }
        const physics::Frame& root = car->body->root();
        middle = root.pose.position;
        carAxes = axesOf(root.pose.turn);
        // Thrown about hard: as if it stood
        const physics::Motion pushed = root.joint->acceleration();
        if (!(physics::squared(pushed.angular) * 4.0 + physics::squared(pushed.linear) > 262144.0)) {
            carSpeed = root.speed.linear;
            carTurning = root.speed.angular.z;
        }
        if (still_) behaviour = Behaviour::StandStill;
    }

    V3 up = world.up();
    if (!lookFixed_ && car) {
        lookAt = middle;
        lookAt.z = offset.z + lookAt.z;
    }
    const V3 seen = lookAt;
    V3 target;  // the speed to have at the wanted place
    Axes axes = axesOf(place.turn);
    f32 near = far * 0.625 < kLeastDistance ? far * 0.625 : kLeastDistance;

    // Is something between? 0x19d690: only what is fixed and of the contact class of grounds
    const auto blocked = [&](const V3& from, const V3& way, double most, f32& free) {
        physics::Ray ray;
        ray.from = from;
        ray.along = way;
        ray.length = most;
        ray.onlyFixed = true;
        ray.meets = {false, false, false, true};
        ray.without = car ? car->body.get() : nullptr;
        physics::RayHit hit;
        const bool met = ask(ray, hit);
        free = met ? hit.way : ray.length;
        return met;
    };

    if (going_) {
        for (f32& t : times)
            if (t > 0.25) t = 0.25;
        turnDamping = damping;
        tiltTime = 0.1875;
    } else {
        bool lookBetween = true, lookAhead = true;
        switch (behaviour) {
            case Behaviour::Freeze:
                lookBetween = lookAhead = goAround = false;
                times = {kSecondsStill, kSecondsStill, kSecondsStill};
                break;
            case Behaviour::StandStill:
            case Behaviour::OutOfControl: {
                if (behaviour == Behaviour::StandStill) times = {kSecondsStill, kSecondsStill, kSecondsStill};
                lookBetween = behaviour != Behaviour::StandStill;
                wanted = place.position;
                tiltTime = kSecondsTiltOutOfControl;
                near = kStillLeast;
                V3 way = wanted - seen;
                const f32 most = static_cast<double>(kStillMost) * kStillMost;
                const f32 squared = squaredWay(wanted, seen);
                if (squared >= most) {
                    const double s = std::sqrt(most / squared);
                    const f32 x = way.x * s, y = way.y * s;
                    wanted = {seen.x + x, y + seen.y, s * way.z + seen.z};
                }
                break;
            }
            default: {
                wanted = lookAt;
                const V3 toCar = middle - place.position;
                target = carSpeed;
                const V3& carUp = carAxes[2];
                if (driving && carUp.z > 0.125) {
                    const V3& ground = driving->ground();
                    if (physics::squared(ground) == 0.0) {
                        if (driving->holds()) up += carUp;
                    } else {
                        const double along = ground.z * carUp.z + ground.y * carUp.y + carUp.x * ground.x;
                        if (along > 0.75) {
                            const double s = (along - 0.75) * 6.0;
                            const f32 y = s * ground.y, z = s * ground.z;
                            up = {s * ground.x + up.x, y + up.y, z + up.z};
                        }
                    }
                }
                axes[0] = toCar;
                f32 follow;         // how far it swings out with the car's turning
                bool slow = false;  // on its side or its back
                if (mode == Mode::Drive) {
                    if (!(carUp.z > 0.125)) {
                        slow = true;
                    } else {
                        axes[0] = carAxes[0];
                        follow = followDrive;  // HD 0x1e493c, 0x1e5304: per view, only when driving
                        if (ahead.x > 0.75) {
                            const Flat to = flatUnit(toCar), front = flatUnit(carAxes[0]);
                            const double off = (1.0 - (front.y * to.y + to.x * front.x)) * 4.0;
                            near = off * 0.25 + near;
                            far = off + far;
                        }
                    }
                } else if (mode == Mode::Face) {
                    lookBetween = lookAhead = goAround = false;
                    behaviour = Behaviour::Cruise;
                    tiltTime = 0.0625;
                    times = {0.125, 0.125, 0.125};
                    const f32 side = carAxes[1].z * toCar.z + carAxes[1].y * toCar.y + toCar.x * carAxes[1].x;
                    const double front = -(carAxes[0].z * toCar.z + carAxes[0].y * toCar.y + toCar.x * carAxes[0].x);
                    if (std::fabs(side) > front) axes[0] = side > 0.0 ? carAxes[1] + -carAxes[0] : -carAxes[0] - carAxes[1];
                    far = 4.0;
                    follow = 0.75;
                } else {
                    f32 swing = std::max(1.0 - std::fabs(carTurning) * 0.125, 0.0) * 3.0;
                    if (inTheAir) swing = 0;
                    if (toCar.z > 0.0) {
                        if (toCar.z <= 0.5) {
                            const double part = (0.5 - toCar.z) * swing;
                            swing = part + part;
                        } else {
                            swing = 0;
                        }
                    }
                    const Flat to = flatUnit(toCar);
                    const double cosine = carAxes[0].y * to.y + carAxes[0].x * to.x, facing = (cosine + cosine) - 1.0;
                    near = near - facing;
                    far = far - facing;
                    const double x = carAxes[0].x * swing, y = carAxes[0].y * swing;
                    const f32 z = carAxes[0].z * swing;
                    axes[0] = {axes[0].x + x, axes[0].y + y, axes[0].z + z};
                    lookAt.x = x + lookAt.x;
                    lookAt.y = f32(y) + lookAt.y;
                    double away = to.y * carSpeed.y + carSpeed.x * to.x;
                    if (away > 0.0) away *= inTheAir ? 0.375 : 0.75;
                    target = {to.x * away, to.y * away, 0};
                }
                axes[2] = up;
                straighten(axes, 2, 0);
                wanted -= fromAxes(axes, look * far);
                const double swinging = carTurning * follow;
                target.x = target.x - (wanted.y - middle.y) * swinging;
                target.y = (wanted.x - middle.x) * swinging + target.y;
                if (slow) {
                    target = target * 0.25;
                    times = {0.375, 0.375, 0.75};
                } else if (behaviour == Behaviour::FromRest) {
                    target = target * 0.375;
                } else if (behaviour == Behaviour::FromCruise) {
                    target = target * 0.75;
                }
            }
        }

        if (goAround) {
            // Where the way to the wanted place comes nearest to the car
            const V3 from = place.position;
            const double x = wanted.x - from.x, y = wanted.y - from.y;
            const f32 part = (middle.x - from.x) * x + (middle.y - from.y) * y, squared = y * y + x * x;
            V3 at = wanted;
            f32 rest;
            if (part > 0.0 && part < squared) {
                at = between(from, f32(part / squared), wanted);
                rest = std::sqrt((from.x - wanted.x) * (from.x - wanted.x) + (from.y - wanted.y) * (from.y - wanted.y) +
                                 (from.z - wanted.z) * (from.z - wanted.z));
            }
            const f32 gap = (at.x - middle.x) * (at.x - middle.x) + (at.y - middle.y) * (at.y - middle.y);
            if (gap <= near * near) {
                const double s = near / (std::sqrt(gap) + 0.0625);
                const f32 beside = s * (at.x - middle.x);
                at.x = middle.x + beside;
                at.y = (at.y - middle.y) * s + middle.y;
                if (rest != 0.0) {
                    const double wayX = at.x - from.x, wayZ = at.z - from.z;
                    const f32 wayY = at.y - from.y;
                    const double longer = rest / std::max(std::sqrt(wayX * wayX + wayY * wayY + wayZ * wayZ), 0.0625);
                    const f32 toX = longer * wayX, toY = wayY * longer;
                    at = {toX + from.x, toY + from.y, wayZ * longer + from.z};
                }
                wanted = at;
                V3 way = middle - wanted;
                normalize(way);
                const double against = (carSpeed.z - target.z) * way.z + (carSpeed.y - target.y) * way.y + (carSpeed.x - target.x) * way.x;
                if (against < 0.0) {
                    const f32 z = way.z * against;
                    target = {target.x + way.x * against, way.y * against + target.y, z + target.z};
                }
            }
        }
        if (lookBetween) {
            V3 way = wanted - seen;
            const double exact = std::sqrt(squaredWay(wanted, seen));
            const f32 l = exact;
            if (exact > 0.0) {
                way = way * (1.0 / l);
                f32 free;
                if (blocked(seen, way, l + 1.0, free)) {
                    const double most = std::max(free - 1.0, 1.0);
                    const f32 x = way.x * most, y = way.y * most;
                    wanted = {x + seen.x, y + seen.y, most * way.z + seen.z};
                    times = {kSecondsBlocked, kSecondsBlocked, kSecondsBlocked};
                    double into = way.y * target.y + target.x * way.x;
                    if (into > 0.0) {
                        into = into / (way.x * way.x + way.y * way.y);
                        const f32 aside = way.y * into;
                        target.x = target.x - way.x * into;
                        target.y = target.y - aside;
                    }
                }
            }
        }
        if (lookAhead) {
            f32 l = std::sqrt(speed.x * speed.x + speed.y * speed.y + speed.z * speed.z);
            if (l > 2.0) {
                const double s = 1.0 / l;
                const V3 way{s * speed.x, speed.y * s, speed.z * s};
                const f32 x = wanted.x - seen.x;
                const double y = wanted.y - seen.y, z = wanted.z - seen.z;
                if (-((z * way.z + y * way.y) + (wanted.x - seen.x) * way.x) < std::sqrt(x * x + y * y + z * z) * 0.75) {
                    l = l * 0.125 + 0.5;
                    f32 free, over;
                    if (blocked(place.position, way, l, free) && l - free > 0.0) over = l - free;
                    if (over > 0.0) {
                        if (!lookBetween) {
                            const f32 drop = way.z * over;
                            wanted = {wanted.x - over * way.x, wanted.y - way.y * over, wanted.z - drop};
                        }
                        times = {kSecondsBlocked, kSecondsBlocked, kSecondsBlocked};
                        const double into = way.z * target.z + way.y * target.y + target.x * way.x;
                        if (into > 0.0) {
                            const f32 down = into * way.z;
                            target = {target.x - way.x * into, target.y - into * way.y, target.z - down};
                        }
                        if (damping < 1.5) damping = 1.5;
                    }
                }
            }
        }
    }

    // Each axis of the car's view by itself
    V3 at = intoAxes(axes, place.position), atSpeed = intoAxes(axes, speed);
    const V3 to = intoAxes(axes, wanted), toSpeed = intoAxes(axes, target);
    f32* const ats[] = {&at.x, &at.y, &at.z};
    f32* const speeds[] = {&atSpeed.x, &atSpeed.y, &atSpeed.z};
    const f32 tos[] = {to.x, to.y, to.z}, toSpeeds[] = {toSpeed.x, toSpeed.y, toSpeed.z};
    for (size_t i = 0; i < 3; i++) Spring(times[i], damping, seconds).move(*ats[i], *speeds[i], tos[i], toSpeeds[i], seconds);
    place.position = fromAxes(axes, at);
    speed = fromAxes(axes, atSpeed);

    const V3 way = lookAt - place.position, front = axisX(place.turn);
    f32 turn = arcTangent(front.y, front.x);
    f32 tilt = -arcTangent(front.z, std::sqrt(front.y * front.y + front.x * front.x));
    const f32 toTilt = -arcTangent(way.z, std::sqrt(way.y * way.y + way.x * way.x));
    Spring(tiltTime, turnDamping, seconds).move(tilt, turning.y, toTilt, 0, seconds);
    f32 off = arcTangent(way.y, way.x) - turn;
    wrapAngle(off);
    const Spring turnSpring(kSecondsTurn, turnDamping, seconds);
    turning.z = (off * turnSpring.way - turnSpring.speed * turning.z) * seconds + turning.z;
    turn = seconds * turning.z + turn;
    place.turn = {};
    turnAbout(place.turn, 2, turn);
    turnAbout(place.turn, 1, tilt);
    forget();
}

bool openWay(const Camera::Ray& ask, const V3& from, const V3& to, double thick) {
    physics::Ray ray;
    ray.from = from, ray.along = to - from;
    ray.length = std::sqrt(squared(ray.along));
    if (!(ray.length > 0)) return true;
    normalize(ray.along);
    ray.onlyFixed = ray.later = true;
    ray.meets = {false, false, false, true};
    physics::RayHit hit;
    ray.thick = 0.01;
    if (ask(ray, hit)) return false;
    ray.thick = thick;  // by itself it meets nothing that it touches from the beginning
    return !ask(ray, hit);
}

bool Camera::reachesRest(const Ray& ask) const {
    const V3 to = rest();
    const double dt = world.stepLength();
    V3 at = place.position, going = speed;
    for (int i = 0; i < 60; i++) {
        V3 pull = springPull(to - at, going, 4, 1.5);
        pull.z = springPull(to - at, going, 2, 1.5).z;
        going += pull * dt;
        const V3 next = at + going * dt;
        if (squared(to - next) < 16) return true;
        if (!openWay(ask, at, next, 0.5)) return false;
        at = next;
    }
    return true;
}

V3 Camera::gaze() const {
    V3 at = watched ? watched->root().place().position : lookAt;
    if (watched) at.z += offset.z;
    return at;
}

V3 Camera::rest() const {
    if (!watched) return place.position;
    const LaterView& to = kLaterViews[kLaterUsual];
    const Q4 turn = physics::bringZThenX(world.up(), axisX(watched->root().place().turn));
    return gaze() - rotate(turn, V3{physics::cosine(to.tilt), 0, -physics::sine(to.tilt)} * double(to.distance));
}

// HD 0x1e3a40, PS2 0x242830: how the later versions' cameras fly. One spring pulls the eye to its place behind the car, another turns it to the gaze.
// The harder the car is thrown about or the camera is held up (`shock_`), the less it goes along
void Camera::follow(const Ray& ask, int view) {
    if (held) return;
    stuck = false;
    const double dt = world.stepLength();
    const LaterView& to = kLaterViews[view];
    const Pack* car = watched.get();
    if (car && !(car->active && car->shallBeActive)) car = nullptr;
    const funcs::Car* driving = car ? funcs::carOf(*car) : nullptr;
    const funcs::Walker* walker = car && !driving ? funcs::walkerOf(*car) : nullptr;
    const auto hold = [&](double most, double quick) { shock_ += static_cast<float>(std::clamp(most - shock_, 0.0, quick * dt)); };

    enum class Does { Follows, Stays, Watches } does = Does::Follows;
    double reach = to.distance, near = std::min(reach * 0.625, 5.0), along = 0, stiff = view == kLaterNear ? 8 : 4, turns = 1, slack = 0;
    bool goAround = true, lookBetween = true, clears = false, slips = false;
    const bool close = view == kLaterNear;
    const double spins = close ? 8.5 : 4.5;  // from this turning speed on it goes along no more
    if (!car) {
        does = Does::Stays;
        if (!going_) going_ = true, wanted = place.position;
    } else if (driving) {
        using State = funcs::Car::State;
        along = to.along;
        switch (driving->state()) {
            case State::Flight: slips = true, along = 0, hold(0.5, 8); break;
            case State::Gallop: slips = true, hold(0.25, 8); break;
            case State::Spinout: reach *= 1.25, along = 0, hold(0.25, 8); break;
            case State::Brake: near *= 1.5, along *= 0.5, hold(0.125, 8); break;
            case State::FromStop: hold(0.125, 8); break;
            default: break;
        }
    } else if (walker) {
        along = to.along;
        if (walker->state() == funcs::Walker::State::Flies) slips = true, along = 0, hold(0.5, 8);
    } else if (car->kind() == 5 || car->kind() == 7) {
        reach = 2, goAround = lookBetween = false;
    } else {
        does = Does::Watches;
    }

    // As the car was before this step's push
    V3 middle = lookAt, moves, turnsBy, raw;
    Axes axes;
    if (car && !lookFixed_) {
        const physics::Frame& root = car->body->root();
        const physics::Motion pushed = root.joint->acceleration();
        middle = root.pose.position;
        raw = root.speed.linear;
        Q4 turn = root.pose.turn;
        turnBy(turn, root.speed.angular * -dt);
        axes = axesOf(turn);
        moves = raw - pushed.linear * dt, turnsBy = root.speed.angular - pushed.angular * dt;
        if (!close) moves.z = moves.z * 0.625, moves = moves * 0.875;
        lookAt = middle;
        lookAt.z += offset.z;
    }
    if (still_) does = Does::Stays, hold(0.5, 8);
    const V3 gaze = lookAt;
    V3 speedThere;       // the speed to have at the wanted place
    double sideways = 1;  // how much of its part to the camera's side it does without
    if (going_) {
        clears = true, goAround = lookBetween = false;
        stiff = 4;
        if (rank_ >= 4) stiff = 8, shock_ = 0;
        else if (lookFixed_) turns = 0.5;
    } else if (does != Does::Follows) {
        lean_ = {};
        clears = does == Does::Stays;
        if (clears) lookBetween = false;
        turns = 0.5, near = 8;
        wanted = place.position;
        V3 off = wanted - gaze;
        const double far = physics::squared(off);
        if (rank_ < 3 && far >= 256 && reach < 16) {
            normalize(off);
            if (const double leaves = dot(off, raw); leaves < 0) speedThere = off * (leaves * std::min((far - 256) * 0.0625, 1.0));
            wanted = gaze + off * 16.0;
        }
    } else {
        wanted = gaze;
        speedThere = moves;
        const V3 toCar = middle - place.position;
        V3 up = world.up();
        if ((driving || walker) && axes[2].z > 0.125) {
            const V3 ground = driving ? driving->ground() : walker->ground;
            if (physics::squared(ground) > 0) {
                if (const double upright = dot(ground, axes[2]); upright > 0.75) up += ground * ((upright - 0.75) * 6.0);
            } else if (driving ? driving->holds() : walker->control.flags & physics::CarControl::kHolds) {
                slips = true;
            }
            if (!close) lookAt.z += driving ? driving->car.wheels[0].height + driving->car.wheels[physics::Car::kLeft].height : static_cast<double>(walker->height());
        }
        double behind = (1.0 - shock_) * std::clamp(axes[2].z * 4.0, 0.0, 1.0) * std::clamp((spins * 0.75 - std::abs(turnsBy.z.value())) * 0.5 + 1.0, 0.0, 1.0);
        if (slips) behind *= 0.5;
        if (view == kLaterFar) slack = 2, behind *= 0.75;
        if (walker) behind = 0;
        const double forward = dot(axes[0], raw);
        if (mode == Mode::Drive) {
            if (forward < -4 && std::abs(turnsBy.z.value()) < 4) sideways = 0;
        } else {
            slack = 3, near *= 0.625, reach *= 0.75, behind *= 0.15f;
        }
        // Another that this one is after
        V3 leans;
        if (mode == Mode::Watch || view == kLaterFar)
            if (const funcs::Planner* planner = funcs::plannerOf(*watched))
                if (const Pack* other = funcs::watches(*planner); other && other->driven) {
                    const V3 way = other->root().place().position - lookAt;
                    if (physics::squared(way) <= 576) {
                        const Flat flat = flatUnit(way);
                        leans = {flat.x, flat.y, 0};
                    }
                }
        if (!close) {
            const Flat flat = flatUnit(toCar);
            const double beside = std::clamp(0.75 - (flat.x * static_cast<double>(axes[0].x) + flat.y * static_cast<double>(axes[0].y)), 0.0, 1.0) * reach * 0.5;
            near += beside, reach += beside;
        }
        along *= std::max(0.0, (behind - 0.5) * 2.0);
        const Q4 turn = physics::bringZThenX(up, toCar * (1.0 - behind) + axisX(watched->body->root().pose.turn) * (behind * 8.0));
        V3 out{physics::cosine(to.tilt), 0, -physics::sine(to.tilt)};
        if (!walker) {
            lean_ += (leans - lean_) * dt;
            reach += reach * 0.375 * std::sqrt(physics::squared(lean_));
            double aside = dot(axisY(turn), lean_);
            if (mode != Mode::Watch) aside *= -0.125 - 0.75 * std::min(std::abs(forward) / 32.0, 1.0);
            out.y = aside;
        }
        wanted -= rotate(turn, out * reach);
    }

    if (goAround) {
        // Where the way to the wanted place comes nearest to the car, seen from above
        const V3 from = place.position;
        const double wayX = static_cast<double>(wanted.x) - from.x, wayY = static_cast<double>(wanted.y) - from.y;
        const double part = (static_cast<double>(middle.x) - from.x) * wayX + (static_cast<double>(middle.y) - from.y) * wayY, whole = wayX * wayX + wayY * wayY;
        const bool passes = part > 0 && part < whole;
        const double t = part <= 0 ? 0 : passes ? part / whole : 1;
        const double offX = from.x + wayX * t - middle.x, offY = from.y + wayY * t - middle.y, far = offX * offX + offY * offY;
        if (far <= near * near) {
            along = 0;
            hold(0.25, 2);
            const double wide = near / std::max(std::sqrt(far), 0.0625);
            double x = middle.x + offX * wide, y = middle.y + offY * wide;
            if (passes) {  // as far on that way as it was to go
                const double goes = std::sqrt(physics::squared(wanted - from)), x1 = x - from.x, y1 = y - from.y, reaches = std::sqrt(x1 * x1 + y1 * y1);
                if (reaches < goes) {
                    const double longer = goes / std::max(reaches, 0.0625);
                    x = from.x + x1 * longer, y = from.y + y1 * longer;
                }
            }
            wanted.x = x, wanted.y = y;
            const double into = (static_cast<double>(speedThere.x) - raw.x) * offX + (static_cast<double>(speedThere.y) - raw.y) * offY;
            if (into < 0 && far > 0) speedThere.x -= offX * (into / far), speedThere.y -= offY * (into / far);
        }
    }
    if (lookBetween) {
        const auto blocked = [&](double& free) {
            physics::Ray ray;
            ray.along = wanted - gaze;
            const double whole = std::sqrt(physics::squared(ray.along));
            if (!(whole > 1)) return false;
            normalize(ray.along);
            ray.from = gaze + ray.along;
            ray.length = whole - 1;
            ray.onlyFixed = ray.later = true;
            ray.meets = {false, false, false, true};
            ray.thick = 1;
            ray.without = car ? car->body.get() : nullptr;
            physics::RayHit hit;
            if (!ask(ray, hit)) return false;
            wanted = hit.point, free = hit.way;
            return true;
        };
        if (double free = 0; blocked(free)) {
            speedThere = {};
            hold(free < 3 ? 1 : 0.25, 2);
            if (free < 3) {
                V3 back = place.position - gaze;
                normalize(back);
                wanted = gaze + back * 3.0;
                blocked(free);
            }
        }
    }

    if (slack > 0) {
        const V3 off = place.position - wanted;
        const double far = physics::squared(off);
        wanted = far <= slack * slack ? place.position : wanted + off * (slack / std::sqrt(far));
    }
    const double left = 1.0 - shock_;
    if (std::abs(turnsBy.z.value()) < spins && along > 0 && physics::squared(lookAt - place.position) < 256) {
        const double swings = along * left * left * turnsBy.z;
        const double x = (static_cast<double>(wanted.y) - middle.y) * swings, y = (static_cast<double>(wanted.x) - middle.x) * swings;
        speedThere.x -= x, speedThere.y += y;
    }
    if (!close) speedThere = speedThere * left;
    // Ours: HD's eye comes to its car through hills and houses. This one stays out of them, so where it cannot get to the car it goes there at once: from its
    // first place, 32 behind and above the car, which can be inside a rock, and when it has hung behind something for a while
    const bool follows = does == Does::Follows && !going_;
    if (follows && (fresh_ ? !reachesRest(ask) : unseen_ >= kUnseenMost)) {
        place.position = wanted, place.turn = physics::along(lookAt - wanted);
        speed = speedThere, turning = {}, unseen_ = 0;
        jumps++;
    }
    fresh_ = false;
    const V3 from = place.position, side = axisY(place.turn);
    speedThere -= side * (sideways * dot(side, speedThere));
    V3 pull = springPull(wanted - from, speed - speedThere, stiff, 1.5);
    pull.z = springPull(wanted - from, speed - speedThere, stiff * 0.5, 1.5).z;
    speed += pull * dt;
    place.position += speed * dt;
    V3 correction;
    if (clears && clearEye(*world.space, goAround ? near : 0, from, place.position, gaze, correction)) {
        place.position += correction;
        const V3 actual = (place.position - from) * static_cast<double>(physics::kStepRate);
        const V3 alongMove = actual * (std::max(0.0, dot(speed, actual)) / std::max(0.0009765625, squared(actual)));
        V3 extra = actual - alongMove;
        if (squared(extra) > 36) {
            normalize(extra);
            speed = alongMove + extra * 6;
            place.position = from + speed * dt;
        } else speed = actual;
        hold(std::min(1.0, 0.5 * squared(correction)), 2);
    }
    // Ours: HD's eye goes into trees and rocks when the car is thrown back or drives backwards, and the picture is black meanwhile. This one is held up by
    // the clearing that HD has for a standing camera, and at the last goes to where the car can be seen
    if (!world.opening && !openWay(ask, from, place.position, 0.5)) {
        if (clearEye(*world.space, 0, from, place.position, gaze, correction)) {
            place.position += correction;
            speed = (place.position - from) * static_cast<double>(physics::kStepRate);
            if (squared(speed) > 1024) normalize(speed), speed = speed * 32.0;
        }
        if (!openWay(ask, from, place.position, 0)) {
            physics::Ray ray;
            ray.from = gaze, ray.along = place.position - gaze;
            ray.length = std::sqrt(squared(ray.along));
            normalize(ray.along);
            ray.onlyFixed = ray.later = true;
            ray.meets = {false, false, false, true};
            ray.thick = 0.5;
            ray.without = car ? car->body.get() : nullptr;
            physics::RayHit hit;
            if (const bool hidden = ask(ray, hit); hidden && hit.way < 2.5) {  // there the car would fill the picture: better wait
                place.position = from, speed = {};
            } else {
                if (hidden) place.position = hit.point;
                speed = raw;
                jumps++;
            }
        }
    }
    if (world.opening) {
        // Ours: on the flights from driver to driver HD's camera goes through hills now and then, and the picture is black. This one goes over them
        const V3 there = place.position;
        stuck = true;
        for (const double lift : {0., 1., 2., 4., 8., 16., 32.}) {
            place.position = there + V3(0, 0, lift);
            if (stuck = !openWay(ask, from, place.position); !stuck) break;
        }
        if (stuck) place.position = from, speed = {};
    }
    const bool lost = follows && physics::squared(place.position - gaze) > 2.25 * to.distance * to.distance && !openWay(ask, gaze, place.position, 0);
    unseen_ = lost ? unseen_ + world.stepLength() : 0;
    const V3 rotation = axisAngle(turnOver(place.turn, physics::along(lookAt - place.position)));
    turning += springPull(rotation, turning, turns * 12, 1.125) * dt;
    turnBy(place.turn, turning * dt);
    shock_ = std::max(0.0f, shock_ - world.stepLength());
    forget();
}

bool Camera::sees(const V3& point, float within, float nearness, float inset) const {
    const V3 p = physics::pointBack(place, point);  // x ahead, y to the left, z up
    // HD 0x1e0560 shifts the sides of the view forward but measures range from the eye.
    const physics::f32 depth = p.x - inset;
    if (!(depth > 0.0)) return false;
    const float reach = static_cast<float>((std::fabs(p.z) + std::fabs(p.y) + p.x) * nearness);
    if (!(reach < within)) return false;
    const double view = kView;
    return view * std::fabs(p.y) <= depth && std::fabs(p.z) * view <= physics::f32(depth * kPicture);
}

void Camera::state(StateHash& h) const {
    h.add(place);
    h.add(watched);
    for (const V3& v : {lookAt, wanted, speed, turning, ahead}) h.add(v);
    h.add(distance.value());
    if (shock_ > 0) h.add(shock_);
    if (unseen_ > 0) h.add(unseen_);
    if (world.setup.rules.overdrive()) h.add(lean_);
    if (onlooker) h.add(static_cast<uint32_t>(*onlooker));
    h.add(static_cast<uint32_t>(rank_ | going_ << 8 | lookFixed_ << 9 | still_ << 10));
}

const Camera* nearestCamera(const World& world, const V3& to) {
    const Camera* best = nullptr;
    f32 least;
    for (const Ref<Camera>& camera : world.cameras) {
        const double x = camera->lookAt.x - to.x, y = camera->lookAt.y - to.y, z = camera->lookAt.z - to.z;
        const double far = y * y + z * z + x * x;
        if (!best || far < least) best = camera.get(), least = far;
    }
    return best;
}

}  // namespace rerun::world

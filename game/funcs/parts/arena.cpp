#include <algorithm>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/match_parts.h"
#include "world/camera.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

void showKeyFrames(world::Pack& pack, int32_t which) {
    const std::vector<world::Ref<world::Func>> all = pack.funcs;
    for (const world::Ref<world::Func>& func : all)
        if (func->slot > 0xe && func->slot < 0x14) sendSwitch(*func, which >= 0 && which <= 4 && func->slot == 0xf + which);
}

void dampen(physics::Space& space, physics::Frame& frame, const V3& linear, const V3& angular) {
    physics::Motion force;
    const physics::FrameData& body = physics::wholeBody(frame);
    for (int i = 0; i < 3; i++) {
        force.linear[i] = f32(-(linear[i] * frame.speed.linear[i])) * body.bundledMass;
        force.angular[i] = f32(-(angular[i] * frame.speed.angular[i])) * body.bundledInertia;
    }
    space.push(frame, force);
}

void turnUp(physics::Space& space, physics::Frame& frame, const V3& up, float strength) {
    const physics::Q4 to = physics::bringZThenX(up, physics::axisX(frame.pose.turn));
    const V3 way = physics::axisAngle(physics::turnOver(frame.pose.turn, to));
    const double by = static_cast<double>(physics::wholeBody(frame).bundledInertia) * strength;
    space.push(frame, {{}, way * by});
}

const physics::Box& boxOf(const world::Frame& frame) {
    std::optional<physics::Box>& box = frame.shared->picture;
    if (!box) box = physics::pictureBox(*frame.body->pack->data, *frame.body->data);
    return *box;
}

physics::f32 sizeOf(const world::Pack& pack) {
    const V3& half = boxOf(pack.root()).half;
    return (static_cast<double>(half.z) + half.y + half.x) * 0.333333343f;
}

namespace {
// 0x17f080
void growAtRest(const physics::Frame& frame, V3& low, V3& high) {
    physics::Pose place;
    for (const physics::Frame* f = &frame; f->parent; f = f->parent) place = multiply(f->body->rest, place);
    const physics::Box& box = boxOf(*frame.owner);
    // 0x1e3870
    const physics::AxesPlace axes{place.position, physics::axesOf(place.turn)};
    const V3 middle = point(axes, box.centre);
    for (int i = 0; i < 3; i++) {
        const auto part = [&](int k) { return std::abs(static_cast<double>(axes.axes[k][i]) * box.half[k]); };
        const double reach = part(2) + part(1) + part(0);
        if (middle[i] - reach < low[i]) low[i] = middle[i] - reach;
        if (reach + middle[i] > high[i]) high[i] = reach + middle[i];
    }
    for (const physics::Frame* child : frame.children) growAtRest(*child, low, high);
}
}  // namespace

void edgesAtRest(const world::Pack& pack, V3& low, V3& high) {
    low = {1e19f, 1e19f, 1e19f}, high = {-1e19f, -1e19f, -1e19f};
    growAtRest(*pack.root().body, low, high);
}

physics::Box boxAtRest(const world::Pack& pack) {
    // Nothing goes into it but the data of these frames, so it is worked out again only when others hang there. Asked for in every step
    world::Pack::AtRest& known = pack.atRest;
    size_t count = 0;
    bool same = true;
    const auto look = [&](const physics::Frame& frame) {
        if (frame.pack->own) same = false;  // cut into shape in the match: the next one's data may lie at the same address
        if (count == known.frames.size()) known.frames.push_back(nullptr);
        if (known.frames[count] != frame.body) known.frames[count] = frame.body, same = false;
        count++;
    };
    const auto below = [&](const physics::Frame& frame, const auto& self) -> void {
        look(frame);
        for (const physics::Frame* child : frame.children) self(*child, self);
        if (known.frames.size() == count) known.frames.push_back(nullptr), same = false;
        if (known.frames[count]) known.frames[count] = nullptr, same = false;  // the end of its children: the same frames in another shape are not the same
        count++;
    };
    const physics::Frame& root = *pack.root().body;
    for (const physics::Frame* f = root.parent; f; f = f->parent) look(*f);
    below(root, below);
    if (known.frames.size() != count) known.frames.resize(count), same = false;
    if (same) return known.box;
    V3 low, high;
    edgesAtRest(pack, low, high);
    physics::Box out;  // 0x1e3770
    for (int i = 0; i < 3; i++) {
        out.centre[i] = (static_cast<double>(low[i]) + high[i]) * 0.5;
        out.half[i] = (static_cast<double>(high[i]) - low[i]) * 0.5;
    }
    known.box = out;
    return out;
}

}  // namespace rerun::funcs

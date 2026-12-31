#include "online/session/glide.h"

#include <algorithm>

namespace rerun::online::session {
namespace {
using physics::V3;

// Rotate the child about its root. The constant coefficient of a bent
// frame is a place in the world. The remaining coefficients are vectors.
void adjust(physics::Pose& pose, std::span<V3> coefficients, V3 centre, V3 offset, V3 angle) {
    if (physics::squared(angle)) {
        const auto turn = physics::turnFrom(angle);
        pose.turn = physics::multiply(turn, pose.turn);
        pose.position = centre + physics::rotate(turn, pose.position - centre);
        if (!coefficients.empty()) {
            coefficients[0] = centre + physics::rotate(turn, coefficients[0] - centre);
            for (auto& v : coefficients.subspan(1)) v = physics::rotate(turn, v);
        }
    }
    pose.position += offset;
    if (!coefficients.empty()) coefficients[0] += offset;
}
}

bool Glide::Last::still() const {
    return !physics::squared(offsets[0]) && !physics::squared(offsetBefore) && !physics::squared(angles[0]) && !physics::squared(angleBefore);
}

Glide::Last Glide::follow(const Last* previous, uint32_t step, uint32_t jumps, const physics::Pose& before, const physics::Pose& now) {
    Last out;
    out.step = step, out.jumps = jumps, out.now = now, out.before = before.position;
    if (!previous || previous->jumps != jumps || step < previous->step || step - previous->step > kMost) return out;
    // The last picture was `passed` steps ago, but only one is to be seen
    out.goesOn = true;
    const double passed = step - previous->step;
    const V3 late = (now.position - before.position) * (1 - passed), wrong = previous->now.position - before.position - late;
    const V3 lateTurn = physics::axisAngle(physics::turnOver(before.turn, now.turn)) * (1 - passed);
    const V3 wrongTurn = physics::axisAngle(physics::turnOver(before.turn, previous->now.turn)) - lateTurn;
    out.offsetBefore = previous->offsets[0] + late + wrong;
    out.angleBefore = previous->angles[0] + lateTurn + wrongTurn;
    for (size_t i = 0; i + 1 < kLate; ++i) {
        const double ofLate = 1.0 - double(i + 1) / kLate, ofWrong = std::max(0.0, 1.0 - double(i + 1) / kCorrected);
        out.offsets[i] = previous->offsets[i + 1] + late * ofLate + wrong * ofWrong;
        out.angles[i] = previous->angles[i + 1] + lateTurn * ofLate + wrongTurn * ofWrong;
    }
    return out;
}

// Place and turn of a thing go over as a whole (above). A car that was bent another way than foreseen has to go over from that shape as well, and
// whatever sits on it. All as seen from the root, so that it is the same wherever the car is and however it is turned.
Glide::Parts Glide::shape(world::Picture& picture, const world::SeenPack& pack, const Last& root) const {
    const auto& top = picture.packs[pack.top];
    const physics::Pose now = picture.frames[top.firstFrame].place, before = picture.frames[top.firstFrame].before;
    Parts out;
    out.top = top.identity;
    out.all.resize(pack.frames);
    const auto found = parts_.find(pack.number);
    const Parts* old = root.goesOn && found != parts_.end() && found->second.top == out.top && found->second.all.size() == pack.frames ? &found->second : nullptr;
    for (uint32_t i = 0; i < pack.frames; ++i) {
        auto& frame = picture.frames[pack.firstFrame + i];
        Part& part = out.all[i];
        world::SeenBend* bend = frame.bend ? &picture.bends[frame.bend - 1] : nullptr;
        const size_t shape = bend && bend->before.size() == bend->now.size() && !bend->now.empty() ? bend->now.size() : 1;
        const bool bent = shape > 1;
        part.now.resize(shape), part.offsets.resize(shape);
        std::vector<V3> was(shape);
        part.now[0] = physics::pointBack(now, bent ? bend->now[0] : frame.place.position);
        was[0] = physics::pointBack(before, bent ? bend->before[0] : frame.before.position);
        for (size_t k = 1; k < shape; ++k) part.now[k] = physics::rotateBack(now.turn, bend->now[k]), was[k] = physics::rotateBack(before.turn, bend->before[k]);
        if (!old || old->all[i].now.size() != shape) continue;
        for (size_t k = 0; k < shape; ++k) {
            const V3 shown = old->all[i].now[k] + old->all[i].offsets[k], off = shown - was[k];
            if (const double far = physics::squared(off); far < 1e-10 || far > 4) continue;  // farther than a car bends: something was put elsewhere
            part.offsets[k] = off * (1 - 1.0 / kCorrected);
            const V3 first = physics::rotate(before.turn, off), last = physics::rotate(now.turn, part.offsets[k]);
            if (!k && (i || pack.holder)) frame.before.position += first, frame.place.position += last;  // the root itself goes over in show()
            if (bent) bend->before[k] += first, bend->now[k] += last;
        }
    }
    return out;
}

void Glide::show(world::Picture& picture) {
    std::map<uint32_t, Last> next;
    for (const auto& pack : picture.packs) {
        if (!pack.identity || pack.holder || pack.onScreen || !pack.frames) continue;
        const auto car = std::ranges::find(picture.cars, pack.identity, &world::SeenCar::identity);
        if (car != picture.cars.end() && !car->active) continue;
        const auto& root = picture.frames[pack.firstFrame];
        const auto old = objects_.find(pack.identity);
        const auto& current = next[pack.identity] = follow(old == objects_.end() ? nullptr : &old->second, picture.step, pack.jumps, root.before, root.place);
        if (car != picture.cars.end()) car->place += current.offsets[0];
    }
    // The eye goes along with what it looks at
    std::vector<Last> eyes;
    for (size_t i = 0; i < picture.cameras.size(); ++i) {
        auto& camera = picture.cameras[i];
        const auto& shift = eyes.emplace_back(follow(i < cameras_.size() ? &cameras_[i] : nullptr, picture.step, camera.jumps, camera.before, camera.place));
        if (shift.still()) continue;
        camera.lookAt += shift.offsets[0];
        adjust(camera.place, {}, shift.now.position, shift.offsets[0], shift.angles[0]);
        adjust(camera.before, {}, shift.before, shift.offsetBefore, shift.angleBefore);
    }
    cameras_.swap(eyes);
    objects_.swap(next);
    std::map<uint32_t, Parts> parts;
    for (const auto& pack : picture.packs) {
        if (pack.onScreen) continue;
        const auto it = objects_.find(picture.packs[pack.top].identity);
        if (it == objects_.end()) continue;
        const auto& shift = it->second;
        parts.emplace(pack.number, shape(picture, pack, shift));
    }
    parts_.swap(parts);
    for (const auto& pack : picture.packs) {
        if (pack.onScreen) continue;
        const auto it = objects_.find(picture.packs[pack.top].identity);
        if (it == objects_.end()) continue;
        const auto& shift = it->second;
        if (shift.still()) continue;
        for (uint32_t i = 0; i < pack.frames; ++i) {
            auto& frame = picture.frames[pack.firstFrame + i];
            std::span<V3> now, before;
            if (frame.bend) {
                auto& bend = picture.bends[frame.bend - 1];
                now = bend.now;
                before = bend.before;
            }
            adjust(frame.place, now, shift.now.position, shift.offsets[0], shift.angles[0]);
            adjust(frame.before, before, shift.before, shift.offsetBefore, shift.angleBefore);
        }
    }
}

}  // namespace rerun::online::session

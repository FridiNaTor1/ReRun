#include "view/things.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <variant>

#include "pita/parts.h"

namespace rerun::view {
namespace {

bool same(const physics::Pose& a, const physics::Pose& b) {
    return Vec3(a.position) == Vec3(b.position) && Quat(a.turn) == Quat(b.turn);
}
bool same(const world::SeenBend& a, const world::SeenBend& b) {
    const auto equal = [](const std::vector<physics::V3>& x, const std::vector<physics::V3>& y) {
        return std::equal(x.begin(), x.end(), y.begin(), y.end(), [](const physics::V3& p, const physics::V3& q) { return Vec3(p) == Vec3(q); });
    };
    return a.form == b.form && equal(a.now, b.now) && equal(a.before, b.before);
}

std::array<Vec3, 3> turnedAxes(const Quat& turn) { return Transform::from({}, turn).axis; }

}  // namespace

bool Things::Known::is(const world::SeenPack& other, const world::Picture& picture) const {
    if (pack != other.pack || identity != other.identity || places.size() != other.frames) return false;
    size_t bend = 0;
    for (size_t i = 0; i < places.size(); i++) {
        const world::SeenFrame& frame = picture.frames[other.firstFrame + i];
        if (!same(places[i], frame.place)) return false;
        if (frame.bend && (bend == bends.size() || !same(bends[bend++], picture.bends[frame.bend - 1]))) return false;
    }
    return bend == bends.size();
}

void Things::paintFlags(Flat& flat) {
    for (Posed& thing : things_)
        if (thing.pack && thing.picture && thing.pack->name.starts_with(world::kTeamFlag))
            if (const Picture* flag = flat.drawing("ours-flag" + std::to_string(thing.picture))) thing.hudTexture = flag->texture;
}

Bend stretched(const Transform& turned, const Vec3& by, const Vec3& at, float size) {
    std::array<physics::V3, 4> c;  // physics::SoftForm::Straight along x: its place, then where each axis goes
    c[0] = at;
    for (size_t i = 0; i < 3; i++) c[i + 1] = (turned.axis[i] + turned.turn(by) * by[i]) * size;
    return bendOf({physics::SoftForm::Straight, 0}, c);
}

const std::vector<Posed>& Things::take(const world::Picture& picture) {
    std::swap(things_, old_), std::swap(known_, oldKnown_);
    things_.clear(), known_.clear(), byIdentity_.clear();
    for (size_t i = 0; i < oldKnown_.size(); i++)
        if (oldKnown_[i].identity) byIdentity_[oldKnown_[i].identity] = i;
    size_t still = 0;  // the ground has no identities, but keeps its order
    for (const world::SeenPack& seen : picture.packs) {
        if (seen.onScreen || seen.hidden || !seen.frames) continue;
        const std::span<const world::SeenFrame> frames = picture.framesOf(seen);
        size_t before = oldKnown_.size();
        if (seen.identity) {
            if (const auto at = byIdentity_.find(seen.identity); at != byIdentity_.end() && oldKnown_[at->second].is(seen, picture)) before = at->second;
        } else {
            size_t at = still;
            while (at < oldKnown_.size() && !oldKnown_[at].is(seen, picture)) at++;
            if (at < oldKnown_.size()) before = at, still = at + 1;
        }
        if (before < oldKnown_.size()) {
            things_.push_back(std::move(old_[before])), known_.push_back(std::move(oldKnown_[before]));
            oldKnown_[before] = {};
        } else {
            std::vector<Transform> places;
            std::vector<Bent> bends;
            std::vector<uint8_t> axles;
            Known known{seen.pack, {}, {}, seen.identity};
            for (const world::SeenFrame& frame : frames) {
                if (frame.bend) {
                    const world::SeenBend& bend = picture.bends[frame.bend - 1];
                    bends.push_back({places.size(), bendOf(bend.form, bend.now), bendOf(bend.form, bend.before), turnedAxes(frame.place.turn), turnedAxes(frame.before.turn)});
                    known.bends.push_back(bend);
                }
                if (frame.axle) axles.resize(frames.size()), axles[places.size()] = frame.axle;
                places.push_back(Transform::from(frame.place.position, frame.place.turn));
                known.places.push_back(frame.place);
            }
            things_.push_back(poseFrames(*seen.pack, std::move(places), std::move(bends)));
            things_.back().axles = std::move(axles);
            known_.push_back(std::move(known));
        }
        Posed& thing = things_.back();
        thing.before.clear();
        if (seen.identity && std::ranges::any_of(frames, [](const world::SeenFrame& frame) { return !same(frame.place, frame.before); }))
            for (const world::SeenFrame& frame : frames) thing.before.push_back(Transform::from(frame.before.position, frame.before.turn));
        thing.number = seen.number, thing.identity = seen.identity, thing.jumps = seen.jumps;
        std::copy(seen.signals.begin(), seen.signals.end(), thing.signals.begin());
        thing.signals[4] = seen.life;
        thing.picture = seen.picture;
        // HD 0x160428: goes with the beat
        thing.cloakedFor = seen.cloakedFor;
        thing.cloak = seen.cloakedFor ? static_cast<float>(std::cos(static_cast<double>(picture.beat) * 6.2831855)) * 0.4f + 0.3f : 1;
        thing.ofCar = pita::kindOf(*seen.pack) == pita::kCarKind || pita::kindOf(*picture.packs[seen.top].pack) == pita::kCarKind;
        // Its shadow comes to a point behind the first of all that hangs together
        thing.shadowFrom = picture.frames[picture.packs[seen.top].firstFrame].place.position;
    }
    for (Posed& thing : things_) thing.facing.reset();
    for (const world::SeenFacing& seen : picture.facing)
        if (const auto on = std::ranges::find(things_, seen.pack, &Posed::number); on != things_.end()) on->facing = seen;
    for (Posed& thing : things_) thing.burn.reset();
    for (const world::SeenBurn& seen : picture.burns)
        if (const auto on = std::ranges::find(things_, seen.pack, &Posed::number); on != things_.end()) on->burn = burnOf(seen, on->frames.front());
    const size_t packs = things_.size();
    size_t maker = packs;
    for (const world::SeenBall& seen : picture.balls) {
        if (maker == packs || things_[maker].number != seen.pack)
            for (maker = 0; maker < packs && things_[maker].number != seen.pack;) maker++;
        const bool alone = seen.end > 0;
        if (maker == packs && !alone) continue;  // hidden
        Posed thing;
        thing.pack = seen.ball;
        Transform place = Transform::from(seen.place.position, seen.place.turn);
        const Transform frame = place;
        for (Vec3& axis : place.axis) axis = axis * seen.size;
        thing.frames.assign(std::max<size_t>(seen.ball->frames.size(), 1), place);
        for (size_t i = 1; i < seen.ball->frames.size(); i++) {
            const pita::Frame& own = seen.ball->frames[i];
            if (own.parent < i) thing.frames[i] = thing.frames[own.parent] * Transform::from(own.rest.position, own.rest.rotation);
        }
        if (seen.stretch) {
            const auto& [by, placeBefore, sizeBefore] = *seen.stretch;
            thing.bends.push_back({0, stretched(frame, by, place.position, seen.size), stretched(frame, by, placeBefore, sizeBefore)});
        }
        if (seen.bend) {
            const world::SeenBend& bend = picture.bends[seen.bend - 1];
            thing.bends.push_back({0, bendOf(bend.form, bend.now), bendOf(bend.form, bend.before), turnedAxes(seen.place.turn), turnedAxes(seen.turnBefore)});
        }
        thing.middle = alone ? Vec3(seen.middle) : things_[maker].middle, thing.half = alone ? Vec3{} : things_[maker].half;
        // Damaged panels still attached to the car share its shadow tip.
        thing.shadowFrom = alone ? place.position : things_[maker].shadowFrom;
        // Packs have small numbers
        thing.identity = 0x80000000u | ((seen.maker * 0x9e3779b1u + seen.number) & 0x7fffffffu);
        thing.jumps = (maker == packs ? 0 : things_[maker].jumps * 0x10001u) + seen.life;
        thing.signals[0] = seen.film;
        const pita::Object* flame = seen.fire && maker < packs ? pita::spriteTexture(*things_[maker].pack, *seen.fire) : nullptr;
        thing.ball = {seen.fifteen, flame, seen.middle, seen.outlined, seen.nearest, alone ? seen.end : things_[maker].pack->distances.end, alone, seen.outlinedWithin, seen.hdLighting};
        thing.ball->temporary = seen.maker == world::SeenBall::kTemporary;
        thing.ball->outlineRange = seen.outlineRange;
        if (pita::function(*seen.ball, "jh_DamageNode")) {
            thing.ball->panelCar = alone ? 0 : seen.pack;
            if (alone) thing.jumps = seen.life;
            // HD 0x15f774 and 0x15f814 install the callback on both versions of each panel.
            if (maker < packs) {
                thing.cloakedFor = things_[maker].cloakedFor;
                thing.cloak = things_[maker].cloak;
            }
        }
        things_.push_back(std::move(thing)), known_.emplace_back();  // which never is what comes next
    }
    return things_;
}

Camera cameraOf(const world::SeenCamera& seen, size_t player) {
    const Transform place = Transform::from(seen.place.position, seen.place.turn);
    Camera out;
    out.place = {place.position, {place.axis[1] * -1.0f, place.axis[2], place.axis[0]}};
    out.view = static_cast<uint8_t>(player + 1);
    out.jumps = seen.jumps;
    return out;
}

}  // namespace rerun::view

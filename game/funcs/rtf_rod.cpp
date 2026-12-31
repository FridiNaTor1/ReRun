// A spring from its place to another frame, or to a place in the world, in every step: ropes, vines, lanterns, a crane's cable.
#include <cmath>

#include "funcs/match_parts.h"
#include "funcs/rod.h"
#include "physics/constraints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float stiffness = 0, damping = 0;  // +34, +38
    Scalar length;                     // +3c
    // +40 to +43
    bool pulls = false;      // the Xbox hands it on (0x1bfa70, 0x1bf6a0) and never reads it; later versions: a rope, not a bar
    bool onlyMine = false;   // the other end feels nothing
    bool onlyOther = false;  // this end feels nothing
    bool sticks = false;     // to the frame of whoever spawned it
    uint32_t colour = 0;     // +44
    float width = 0;         // +48
    void load(Fields& f) override {
        stiffness = f.number(0x34);
        damping = f.number(0x38);
        length.bits = f.word(0x3c);
        pulls = f.byte(0x40), onlyMine = f.byte(0x41), onlyOther = f.byte(0x42), sticks = f.byte(0x43);
        colour = f.word(0x44);
        width = f.number(0x48);
    }
};

struct Rod final : Func, funcs::Rod {
    using Func::Func;

    V3 end;             // +14: in that frame, or in the world
    Weak<Frame> other;  // +20

    void load(Fields& f) override {
        end = f.vector(0x14);
        other = as<Frame>(f.reference(0x20));
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(end);
        h.add(other);
    }

    void receive(const Message& message, const Delivery& delivery) override {  // 0x1c5760
        if (message.kind == MessageKind::Spawned && data().sticks && delivery.from) {
            other = delivery.from;
            end = pointBack(delivery.from->place(), delivery.place.position);
            if (end.z * end.z + end.y * end.y + end.x * end.x >= 64.0) end = {};
        }
        Func::receive(message, delivery);
    }

    void holdOn(Frame& at, const V3& there) override { other = &at, end = pointBack(at.place(), there); }
    std::pair<Frame*, V3> held() const override { return {other.get(), end}; }
    float length() const override { return std::bit_cast<float>(data().length.bits); }

    void step() override {  // 0x1c5860
        const Shared& s = data();
        physics::Spring spring;
        spring.frame = frame->body;
        spring.place = shared->place.position;
        spring.otherPlace = end;
        spring.stiffness = s.stiffness, spring.damping = s.damping;
        spring.length = world.number(s.length, pack());
        spring.onBent = shared->onBentFrame;
        spring.later = world.setup.rules.overdrive();
        spring.pulls = s.pulls;
        physics::Frame* far = other ? other->body : nullptr;
        // What is fixed, or shall not feel it, counts as a place in the world
        const auto fix = [&](const physics::Frame& at, const V3& p) {
            const V3 there = spring.onBent ? softPoint(at, p) : point(at.pose, p);
            spring.speed = speedAt(at, there);
            return there;
        };
        if (other) {
            if (!far || !far->active) {
                sendSwitch(*this, 0);
                return;
            }
            if (far->still || s.onlyMine) {
                spring.otherPlace = fix(*far, end);
                far = nullptr;
            }
        }
        if (spring.frame->still || s.onlyOther) {
            if (!far) return;
            const V3 there = fix(*spring.frame, spring.place);
            spring.place = spring.otherPlace;
            spring.otherPlace = there;
            spring.frame = far;
            far = nullptr;
        }
        spring.other = far;
        world.space->spring(spring);
    }

    void show(Picture& picture) const override {  // 0x1c54b0, every picture while it acts
        const Shared& s = data();
        if (!running || !s.colour || !(s.width > 0) || !frame || !frame->body) return;
        if (other && (!other->body || !other->body->active)) return;
        const auto ends = [&](const Weak<Frame>& at, const V3& p, bool bent, size_t i, SeenRod& out) {
            if (!at) {
                out.now[i] = out.before[i] = p;
                return;
            }
            const physics::Frame& body = *at->body;
            out.now[i] = bent ? softPoint(body, p) : point(body.pose, p);
            const V3 rigid = point(body.jumped ? body.pose : body.before, p);
            out.before[i] = rigid + (out.now[i] - point(body.pose, p));  // bent as now
        };
        SeenRod rod;
        ends(frame, shared->place.position, shared->onBentFrame, 0, rod);
        ends(other, end, true, 1, rod);
        rod.colour = s.colour;
        rod.width = s.width;
        picture.rods.push_back(rod);
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
};

}  // namespace

RERUN_FUNC(rtf_rod, Shared, Rod);

}  // namespace rerun::world

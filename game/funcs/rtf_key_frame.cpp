// Animation. Two kinds in one class: a single pose of one frame, and a whole sequence of poses for many frames.
// Single poses of the same frame and slot make a sequence together: the first of them that is switched on goes through them by time.
#include "funcs/key_frame.h"

#include "io/byte_reader.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/match_castle.h"
#include "world/match_bridge.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    // The pose of the single kind is the function's own `place`
    float start = 0, length = 0;       // +34, +38: seconds
    bool turns = false, moves = false;  // +3c, +3d: which part of the pose counts
    bool bends = false;                // +3e: a soft body goes for the shape in `shape` (+64)
    uint8_t priority = 0;              // +3f: against whatever else moves the frame
    uint8_t signal = 0;                // +40: goes by this signal of the pack in place of the time
    float seconds = 0, damping = 0;    // +44, +48: of the spring
    // +64: for each control point its place, parts of the box from the middle, and how much it gives way to push and speed
    struct Point {
        physics::V3 at, pushed, moving;
    };
    std::vector<Point> shape;
    const pita::KeyFrames* sequence = nullptr;  // +68, +6c
    void load(Fields& f) override {
        start = f.number(0x34);
        length = f.number(0x38);
        turns = f.byte(0x3c);
        moves = f.byte(0x3d);
        bends = f.byte(0x3e);
        priority = f.byte(0x3f);
        signal = f.byte(0x40);
        seconds = f.number(0x44);
        damping = f.number(0x48);
        sequence = data->keyFrames.get();
        const pita::Value* points = data->find(uint16_t{0x64});
        const auto* raw = points ? std::get_if<std::vector<uint8_t>>(&points->data) : nullptr;
        for (size_t at = 0; raw && at + 36 <= raw->size(); at += 36) {
            const auto vector = [&](size_t of) { return physics::V3(leFloat(&(*raw)[at + of]), leFloat(&(*raw)[at + of + 4]), leFloat(&(*raw)[at + of + 8])); };
            shape.push_back({vector(0), vector(12), vector(24)});
        }
    }
    bool whole() const { return sequence && !sequence->frames.empty(); }
};

struct KeyFrame final : funcs::Animation {
    using Animation::Animation;
    std::vector<Ref<KeyFrame>> poses;  // +14: this one, then the others of its frame and slot
    float began = 0;                   // +18

    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    float begins() const override { return data().start; }
    float ends() const override {
        if (poses.empty()) return data().length;
        const Shared& last = poses.back()->data();
        return static_cast<float>(static_cast<double>(last.length) + last.start);
    }
    void drop() override {
        poses.clear();
        Func::drop();
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(began);
    }

    // 0x1d3730
    void runs(bool on) override {
        poses.clear();
        if (pack()->kind() == 7) return;
        if (!on) {
            began = 0;
            return;
        }
        began = static_cast<float>(static_cast<double>(world.time()) + data().start);
        if (data().whole()) return;
        poses.emplace_back(this);
        for (const Ref<Func>& func : pack()->funcs)
            if (auto* other = as<KeyFrame>(func.get()); other && other->slot == slot && other->frame.get() == frame.get()) poses.emplace_back(other);
    }

    // 0x1d27c0: only the first of a sequence can be switched. Off, once more from the beginning before it ends
    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::SetSwitch) {
            if (data().start != 0) return;
            if (static_cast<const SetSwitch&>(message).value == 0 && acts() && !data().signal) {
                began = 0;
                return step();
            }
        }
        Func::receive(message, delivery);
    }

    // 0x1d3af0
    void step() override {
        const Shared& s = data();
        const float now = s.signal ? pack()->signals.at(s.signal - 1u) : static_cast<float>(static_cast<double>(world.time()) - began);
        if (s.whole()) return stepSequence(now);
        for (size_t i = poses.size(); i-- > 0;) {
            const Shared& pose = poses[i]->data();
            if (!(pose.start <= now)) continue;
            if (static_cast<double>(pose.length) + pose.start < now) break;
            return poses[i]->hold();
        }
        if (!s.signal) turn(Switch::Off);
    }

    // 0x1d2f20
    void hold() {
        const Shared& s = data();
        if (s.bends && frame->body) bend();
        if ((s.turns || s.moves) && frame->body) frame->body->joint->springTo(s.place, s.turns, s.moves, s.seconds, s.damping, s.priority);
    }

    // One step of a spring from the shape at rest (not from the one that it has) towards the one of this pose, bent back by speed and push
    void bend() {
        const Shared& s = data();
        const physics::Frame& body = *frame->body;
        physics::SoftBody& soft = world.space->softBodies().force(*frame->body);
        if (soft.priority <= s.priority) {
            soft.priority = s.priority;
            soft.setSpring(s.seconds, s.damping);
        }
        const auto inFrame = [&](const physics::V3& v) { return rotateBack(body.pose.turn, physics::V3(v.x * 0.0625, v.y * 0.0625, v.z * 0.0625)); };
        const physics::V3 speed = inFrame(body.speed.linear), push = inFrame(body.joint->acceleration().linear);
        const physics::V3 &centre = soft.shape->centre, &half = soft.shape->half;
        physics::SoftPoints way = soft.shape->rest;
        // With another number of points the original pushes by the shape at rest itself
        if (way.at.size() == s.shape.size())
            for (size_t i = 0; i < way.at.size(); i++) {
                const Shared::Point& to = s.shape[i];
                physics::V3& p = way.at[i];
                p = {static_cast<double>(to.at.x) * half.x + centre.x - p.x, physics::f32(static_cast<double>(to.at.y) * half.y + centre.y) - static_cast<double>(p.y),
                     physics::f32(static_cast<double>(to.at.z) * half.z + centre.z) - static_cast<double>(p.z)};
                for (const auto& [by, gives] : {std::pair{&speed, &to.moving}, std::pair{&push, &to.pushed}})
                    p = {p.x - static_cast<double>(by->x) * gives->x, p.y - static_cast<double>(by->y) * gives->y,
                         p.z - static_cast<double>(physics::f32(static_cast<double>(by->z) * gives->z))};
            }
        soft.push(way, physics::f32(soft.spring.way / (static_cast<double>(World::kStepsPerSecond) - soft.spring.speed)));
    }

    // 0x17f8f0: a frame, then all below it of the same pack
    static void framesOf(physics::Frame& at, std::vector<physics::Frame*>& out) {
        out.push_back(&at);
        for (physics::Frame* child : at.children)
            if (child->pack == at.pack) framesOf(*child, out);
    }

    void stepSequence(float now) {
        const Shared& s = data();
        const auto& keys = s.sequence->keys;
        size_t at = keys.size();
        while (at > 0 && !(keys[at - 1].time <= now)) at--;
        if (at-- == 0) return;
        const bool last = at + 1 == keys.size();
        const pita::PoseKey &key = keys[at], &next = keys[last ? 0 : at + 1];
        float part;
        if (last) {
            const double left = static_cast<double>(s.length) - key.time, gone = static_cast<double>(now) - key.time;
            part = gone < left ? static_cast<float>(gone / left) : 1.0f;
        } else {
            part = static_cast<float>((static_cast<double>(now) - key.time) / (static_cast<double>(next.time) - key.time));
        }
        std::vector<physics::Frame*> frames;
        framesOf(pack()->body->root(), frames);
        for (size_t i = 0; i < s.sequence->frames.size(); i++) {
            physics::Joint& joint = *frames.at(s.sequence->frames[i])->joint;
            const auto pose = [&](const pita::PoseKey& k) {
                if (!k.compact.empty()) {
                    const auto& p = k.compact.at(i);
                    return physics::Pose{p.position, physics::turnFrom(p.turn)};
                }
                const auto& p = k.poses.at(i);
                return physics::Pose{p.position, p.rotation};
            };
            // Towards the first key by a spring, from wherever the frame was
            if (at == 0) joint.springTo(pose(key), true, true, static_cast<float>(1.0 / next.time), 0.875f, s.priority);
            else joint.setBetween(pose(key), part, pose(next), s.priority);
        }
        if (s.length <= now && !s.signal) turn(Switch::Off);
    }
};

}  // namespace

// dwJG1RopeBridge3 holds the centre of a curved frame four units
// below the ends. The single pose gives distances in half-box units.
void addBridgeBend(Pack& pack) {
    Ref<Shared> settings = new Shared(pack.world);
    settings->made = findFuncClass("rtf_key_frame");
    settings->stepList = 1;
    settings->length = 2048.5f;
    settings->bends = true;
    settings->priority = 7;
    settings->seconds = 2.25f;
    settings->damping = 1;
    settings->shape = {
        {{-1, -1, -1}, {}, {}}, {{-1, 1, -1}, {}, {}}, {{-1, 0, 1}, {}, {}},
        {{0, 0, -35.5215302f}, {}, {}},
        {{1, -1, -1}, {}, {}}, {{1, 1, -1}, {}, {}}, {{1, 0, 1}, {}, {}},
    };
    Ref<KeyFrame> driver = new KeyFrame(pack.world);
    driver->shared = settings;
    driver->frame = &pack.root();
    driver->slot = 15;
    pack.funcs.push_back(driver);
}

void wheelKeys(Pack& pack, bool later) {
    // Use the reshaped pack's private settings. Leave other instances alone.
    for (size_t i = 0; i < pack.funcs.size(); ++i) {
        auto& half = pack.shared->funcs.at(i);
        if (auto* key = as<Shared>(half.get())) {
            key->signal = later ? 2 : 1;
            pack.funcs[i]->shared = half;
        }
    }
}

RERUN_FUNC(rtf_key_frame, Shared, KeyFrame);

}  // namespace rerun::world

#pragma once
// What the files of dw_toon_controller_1 share about the joints of a figure
#include <array>
#include <cmath>

#include "physics/joints.h"

namespace rerun::funcs::figure {

using physics::f32;
using physics::JointKind;
using physics::Motion;
using physics::Pose;
using physics::Q4;
using physics::V3;

constexpr std::array<double, 2> kSides{-1, 1};  // 0x27b5dc: the right arm and leg come first
constexpr uint8_t kPriority = 4;                // of all that it pushes its joints with; its animations are stronger

struct Now {
    Pose way;
    Motion speed;
};
inline Now nowOf(const physics::Frame& frame) {
    const physics::MovingJoint& joint = physics::jointOf(frame);
    physics::JointMemory m{};
    joint.remember(m);
    if (joint.kind() == JointKind::Ball) return {{{}, {m[0], m[1], m[2], m[3]}}, {{}, {m[4], m[5], m[6]}}};
    return {{{m[0], m[1], m[2]}, {m[3], m[4], m[5], m[6]}}, {{m[7], m[8], m[9]}, {m[10], m[11], m[12]}}};
}
inline JointKind kindOf(const physics::Frame& frame) { return physics::jointOf(frame).kind(); }

inline void push(const physics::Frame& frame, const V3& turning) { frame.joint->push(&turning.x, kPriority); }
inline void push(const physics::Frame& frame, const Motion& all) {
    const std::array<f32, 6> own{all.linear.x, all.linear.y, all.linear.z, all.angular.x, all.angular.y, all.angular.z};
    frame.joint->push(own.data(), kPriority);
}

// 0x64940: what is behind it is looked at over the nearer shoulder
inline void onlyAhead(V3& v) {
    const f32 least = -std::abs(v.y);
    if (v.x >= least) return;
    if (v.x < least * 8.0) v.y = v.x;
    else v.y = v.y > 0 ? -v.x : static_cast<double>(v.x);
}

}  // namespace rerun::funcs::figure

#include "funcs/steer.h"

#include <cmath>

#include "physics/joints.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

void turnTo(physics::Frame& frame, const physics::Q4& turn, float rate) {
    physics::MovingJoint& joint = physics::jointOf(frame);
    const int ways = joint.ways();
    if (ways == 2) {
        const V3 to = rotateBack(frame.pose.turn, axisX(turn));
        const f32 own[2] = {physics::arcTangent(to.y, to.x) * rate, -(physics::arcTangent(to.z, std::sqrt(to.y * to.y + to.x * to.x)) * rate)};
        joint.steer(own, 5);
        return;
    }
    if (ways != 1 && ways != 3 && ways != 6) return;
    const V3 left = axisAngle(turnFromTo(frame.pose.turn, turn));
    const f32 own[6] = {0, 0, 0, left.x * rate, left.y * rate, left.z * rate};
    joint.steer(ways == 1 ? own + 5 : ways == 3 ? own + 3 : own, 5);
}

void lookAt(physics::Frame& frame, const V3& at, float rate) {
    V3 way = at - frame.pose.position;
    normalize(way);
    turnTo(frame, bringXY(way, axisZ(frame.pose.turn)), rate);
}

}  // namespace rerun::funcs

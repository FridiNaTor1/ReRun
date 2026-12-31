#include "physics/integrator.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include "physics/four.h"
#include "physics/soft_body.h"

namespace rerun::physics {
namespace {

// The way an unknown is moved to see what it does (0x2822cc), and one over it (0x2822d4)
constexpr float kNudge[2] = {-1.0f, 1.0f}, kInverseNudge[2] = {-1.0f, 1.0f};

double sumOfSquares(const std::vector<f32>& v) {  // 0x1d9750
    double sum = 0;
    size_t i = 0;
    for (; i + 3 < v.size(); i += 4) sum = v[i + 2] * v[i + 2] + v[i + 1] * v[i + 1] + v[i + 3] * v[i + 3] + v[i] * v[i] + sum;
    for (; i < v.size(); i++) sum = v[i] * v[i] + sum;
    return sum;
}

}  // namespace

bool solveLinear(int n, f32* a, f32* b) {
    bool good = true;
    const auto at = [&](int row, int column) -> f32& { return a[column * n + row]; };
    for (int k = 0; k < n; k++) {
        if (at(k, k) == 0.0) {
            good = false;
            continue;
        }
        const double inverse = 1.0 / at(k, k);
        for (int c = k + 1; c < n; c++) at(k, c) *= inverse;
        const double value = inverse * b[k];
        b[k] = value;
        for (int r = k + 1; r < n; r++) {
            const double factor = at(r, k);
            b[r] -= factor * value;
            for (int c = k + 1; c < n; c++) at(r, c) -= factor * at(k, c);
        }
    }
    for (int r = n - 2; r >= 0; r--) {
        double value = b[r];
        for (int c = n - 1; c > r; c--) value -= b[c] * at(r, c);
        b[r] = value;
    }
    return good;
}

Node* Integrator::newNode() {
    if (spare_.empty()) spare_.push_back(std::make_unique<Node>());
    nodes_.push_back(std::move(spare_.back()));
    spare_.pop_back();
    return nodes_.back().get();
}

void Integrator::freeNodes() {
    for (auto& node : nodes_) {
        node->frame->node = nullptr;
        spare_.push_back(std::move(node));
    }
    nodes_.clear();
}

void Integrator::addNodes(Frame& frame, Node* parent) {
    Node& n = *newNode();
    n.parent = parent;
    n.frame = &frame;
    n.joint = &jointOf(frame);
    n.joint->remember(n.memory);
    n.ways = n.joint->ways();
    n.equations = frame.priority ? 0 : n.ways;
    n.speedAtStart = frame.speed;
    frame.node = &n;
    n.untouched = !frame.touched;
    n.placed = n.moved = false;
    const bool light = (frame.body->flags & FrameData::kLight) && n.untouched;
    n.settled = light && !n.equations;
    n.second = light && frame.parent;
    for (Frame* child : frame.children) {
        addNodes(*child, &n);
        const Node& c = *child->node;
        n.settled &= c.settled;
        n.untouched &= c.untouched;
        n.second &= c.second;
    }
}

void Integrator::placeNode(Node& node, const StepTime& time, bool again) const {
    Frame& frame = *node.frame;
    const FrameData& body = *frame.body;
    if (body.fixedPlace && node.joint->kind() == JointKind::Rigid) {
        const Pose& parent = frame.parent->pose;
        if (!again || std::memcmp(&node.parentTurn, &parent.turn, sizeof parent.turn)) {
            node.parentTurn = parent.turn;
            frame.pose.turn = multiply(parent.turn, body.rest.turn);
            node.offset = rotate(parent.turn, body.rest.position);
        }
        frame.pose.position = node.offset + parent.position;
    } else if (body.fixedPlace) frame.pose = multiply(frame.parent->pose, body.rest);
    else frame.pose = frame.parent ? multiply(frame.parent->pose, frame.pack->place) : frame.pack->place;
    node.joint->place(node.memory, time, again);
    if (const Frame* parent = frame.parent) {
        frame.speed.angular += parent->speed.angular;
        frame.speed.linear += parent->speed.linear;
        frame.speed.linear += cross(parent->speed.angular, frame.pose.position - parent->pose.position);
    }
    node.force = {};
    if (frame.pack->rest != Rest::Asleep) {
        const double weight = body.gravity * body.mass;
        node.force.linear = {gravity_.x * weight, gravity_.y * weight, gravity_.z * weight};
    }
    const double mass = time.rate * body.mass, inertia = time.rate * body.inertia.x;
    const V3 &v = frame.speed.linear, &w = frame.speed.angular;
    V3 &f = node.force.linear, &t = node.force.angular;
    f = {f.x - (v.x - node.speedAtStart.linear.x) * mass, f.y - (v.y - node.speedAtStart.linear.y) * mass, f.z - (v.z - node.speedAtStart.linear.z) * mass};
    t = {t.x - (w.x - node.speedAtStart.angular.x) * inertia, t.y - (w.y - node.speedAtStart.angular.y) * inertia,
         t.z - (w.z - node.speedAtStart.angular.z) * inertia};
}

void Integrator::passForce(Node& node, f32* residual) {
    const Frame& frame = *node.frame;
    if (node.parent && !(frame.body->flags & FrameData::kLight)) {
        Motion& up = node.parent->force;
        const V3 arm = frame.parent->pose.position - frame.pose.position;
        up.linear += node.force.linear;
        up.angular += node.force.angular;
        up.angular -= cross(arm, node.force.linear);
    }
    if (!frame.priority) node.joint->residual(node.memory, node.force, residual);
}

void Integrator::evaluate(const std::vector<Node*>& group, const f32* accelerations, f32* residual, const Constraints* constraints,
                          const StepTime& time, const f32* trial) const {
    for (Node* node : group) {
        f32* own = node->joint->accelerations();
        const auto count = static_cast<size_t>(node->equations);
        const bool changed = !node->placed || (count && std::memcmp(own, accelerations, count * sizeof(f32)));
        node->moved = changed || (node->parent && node->parent->moved);
        if (node->moved) {
            std::copy_n(accelerations, count, own);
            if (trial && count == 6 && !node->parent && node->joint->kind() == JointKind::Free && (trial < accelerations || trial >= accelerations + count)) {
                node->joint->recall(node->base);
                node->frame->pose = node->frame->pack->place;
                node->frame->speed = node->baseSpeed;
                node->force = node->baseForce;
            } else {
                placeNode(*node, time, !changed);
            }
            node->placed = true;
            node->forceAtPlace = node->force;
        } else {
            node->force = node->forceAtPlace;
        }
        accelerations += node->equations;
        residual += node->equations;
    }
    if (constraints)
        for (auto c = constraints->rbegin(); c != constraints->rend(); ++c) (*c)->addForces(time);
    for (auto node = group.rbegin(); node != group.rend(); ++node) {
        residual -= (*node)->equations;
        passForce(**node, residual);
    }
}

void Integrator::solveGroup(const std::vector<Node*>& group, const Constraints* constraints, const StepTime& time) {
    size_t n = 0;
    for (const Node* node : group) n += static_cast<size_t>(node->equations);
    auto &x = x_, &residual = residual_, &step = step_, &matrix = matrix_;
    x.assign(n, 0.0), residual.assign(n, 0.0), step.assign(n, 0.0), matrix.assign(n * n, 0.0);
    evaluate(group, x.data(), residual.data(), constraints, time);
    double error = sumOfSquares(residual);
    const f32 enough = 1.52587890625e-05 * error >= 0.25 ? 1.52587890625e-05 * error : 0.25;
    if (!(enough < error)) return;
    for (int round = 0;;) {
        // Each acceleration is moved a little up or down, by a bit of one random number
        if (n > 6)
            for (Node* node : group)
                if (node->equations == 6 && !node->parent && node->joint->kind() == JointKind::Free) {
                    node->joint->remember(node->base);
                    node->baseSpeed = node->frame->speed;
                    node->baseForce = node->forceAtPlace;
                }
        uint32_t sides = random_.next();
        const auto trial = [&](size_t i) {
            const f32 was = x[i];
            x[i] = kNudge[sides & 1] + was;
            evaluate(group, x.data(), &matrix[i * n], constraints, time, &x[i]);
            x[i] = was;
            sides >>= 1;
        };
        // Trials still run in order (the last is kept if the matrix is singular).
        // Form the four differences of each row together.
        size_t col = 0;
        for (; col + 4 <= n; col += 4) {
            const FourD inverse = wide(Four{kInverseNudge[sides & 1], kInverseNudge[(sides >> 1) & 1],
                                        kInverseNudge[(sides >> 2) & 1], kInverseNudge[(sides >> 3) & 1]});
            for (size_t k = 0; k < 4; k++) trial(col + k);
            for (size_t k = 0; k < n; k++) {
                f32* row = &matrix[col * n + k];
                const FourD values = wide(Four{row[0].value(), row[n].value(), row[2 * n].value(), row[3 * n].value()});
                const Four result = stored((values - residual[k]) * inverse);
                for (size_t j = 0; j < 4; j++) row[j * n] = result[j];
            }
        }
        for (; col < n; col++) {
            const double inverse = kInverseNudge[sides & 1];
            trial(col);
            for (size_t k = 0; k < n; k++) matrix[col * n + k] = (matrix[col * n + k] - residual[k]) * inverse;
        }
        if (!solveLinear(static_cast<int>(n), matrix.data(), residual.data())) return;
        std::swap(step, residual);
        for (size_t i = 0; i < n; i++) x[i] = x[i] - step[i];
        double now;
        f32 part = 1.0;
        for (int halves = 0;;) {
            evaluate(group, x.data(), residual.data(), constraints, time);
            now = sumOfSquares(residual);
            if (now < error || ++halves > 8) break;
            part *= 0.5;
            for (size_t i = 0; i < n; i++) x[i] = part * step[i] + x[i];
        }
        if (now <= enough) return;
        if (++round > 16) break;
        error = now;
    }
    // Not found: the original puts the best guess into its own list only; the frames stay as they were tried last. So nothing here keeps it
}

namespace {

// Something below still has to be found: a light thing, or with `held` anything, that nobody has set (PS2 0x18fe50)
bool openBelow(const Frame& frame, bool held) {
    for (const Frame* child : frame.children)
        if ((!held && !(child->body->flags & FrameData::kLight)) || !child->priority || openBelow(*child, held)) return true;
    return false;
}

bool hangsLight(const Frame& frame) {  // PS2 frame +9 bit 5
    for (const Frame* f = &frame; f->parent; f = f->parent)
        if (f->body->flags & FrameData::kLight) return true;
    return false;
}

double weighed(const std::vector<f32>& weight, const std::vector<f32>& left) {
    double sum = 0;
    for (size_t i = 0; i < left.size(); i++) sum += weight[i] * left[i] * left[i];
    return sum;
}

}  // namespace

void Integrator::addLater(Frame& frame, bool held) {
    held = held && frame.priority;
    bool follows = frame.priority && hangsLight(frame);  // nothing to find here and nothing below, so nobody asks for its speed
    for (Frame* child : frame.children) {
        if (!held && !(child->body->flags & FrameData::kLight)) {
            addLater(*child, false);
            follows = follows && !child->node;
        } else if (!child->priority || openBelow(*child, held)) {
            later_.push_back(child);
            follows = false;
        }
    }
    if (follows) return;
    Node& n = *newNode();
    n.parent = nullptr;
    n.frame = &frame;
    n.joint = &jointOf(frame);
    n.ways = n.joint->ways();
    n.equations = frame.priority ? 0 : n.ways;
    n.speedAtStart = frame.speed;
    n.arm = {};
    n.fixed = {};
    frame.node = &n;
}

void Integrator::forcesLater(const std::vector<f32>& accelerations, std::vector<f32>& left, const Constraints& constraints, const StepTime& time) {
    size_t at = 0;
    for (auto it = nodes_.rbegin(); it != nodes_.rend(); ++it) {  // PS2 0x179250
        Node& node = **it;
        Frame& frame = *node.frame;
        const FrameData& body = *frame.body;
        std::copy_n(accelerations.begin() + static_cast<std::ptrdiff_t>(at), node.equations, node.joint->accelerations());
        at += static_cast<size_t>(node.equations);
        frame.speed = node.joint->speedFrom(node.fixed, time);
        if (const Frame* parent = frame.parent) {
            frame.speed.linear += parent->speed.linear + cross(parent->speed.angular, node.arm);
            frame.speed.angular += parent->speed.angular;
        }
        const f32 mass = body.mass * time.rate, inertia = body.inertia.x * time.rate;
        node.force = {(node.speedAtStart.linear - frame.speed.linear) * static_cast<double>(mass),
                      (node.speedAtStart.angular - frame.speed.angular) * static_cast<double>(inertia)};
        if (frame.pack->rest != Rest::Asleep) node.force.linear += gravity_ * (body.mass * body.gravity);
    }
    for (auto c = constraints.rbegin(); c != constraints.rend(); ++c) (*c)->addForces(time);
    for (const auto& it : nodes_) {  // PS2 0x179470
        Node& node = *it;
        if (node.frame->parent)
            if (Node* up = node.frame->parent->node) {
                up->force.linear += node.force.linear;
                up->force.angular += node.force.angular + cross(node.arm, node.force.linear);
            }
        if (!node.equations) continue;
        at -= static_cast<size_t>(node.equations);
        node.joint->leftOver(node.fixed, time, node.force, &left[at]);
    }
}

void Integrator::findLater(const Constraints& constraints, const StepTime& time, bool first) {
    // Children stand before their parents, the unknowns go the other way
    size_t n = 0;
    double enough = 8;
    for (const auto& it : nodes_) {
        Node& node = *it;
        const Frame& frame = *node.frame;
        n += static_cast<size_t>(node.equations);
        enough += frame.body->mass;
        node.joint->measure(node.fixed, time);
        if (const Frame* parent = frame.parent) {
            const V3 now = frame.pose.position - parent->pose.position, ahead = now + (frame.speed.linear - parent->speed.linear) * static_cast<double>(time.seconds);
            if (const double far = squared(ahead); far > 0) node.arm = ahead * std::sqrt(squared(now) / far);
        }
    }
    auto &x = x_, &left = residual_, &step = step_;
    for (auto* v : {&x, &left, &step, &search_, &rest_, &eased_, &trial_, &change_, &weight_}) v->assign(n, 0.0);
    size_t at = 0;
    for (auto it = nodes_.rbegin(); it != nodes_.rend(); ++it) {
        const Node& node = **it;
        const JointKind kind = node.joint->kind();
        const f32 mass = 1.0 / node.frame->body->bundledMass, inertia = 1.0 / node.frame->body->bundledInertia;
        const bool turns = kind == JointKind::Ball || kind == JointKind::Universal || kind == JointKind::Hinge;
        for (int i = 0; i < node.equations; i++) weight_[at++] = turns || i >= 3 ? inertia : mass;
    }
    if (first && n == 6 && nodes_.size() == 1 && constraints.size() == 1)
        if (const Motion* force = constraints.front()->steady()) {  // one force on one body is known at once
            const FrameData& body = *nodes_.front()->frame->body;
            const f32 inverse = 1.0 / body.inertia.x;
            for (int i = 0; i < 3; i++) {
                x[static_cast<size_t>(i)] = f32(gravity_[i] * body.gravity) + f32(force->linear[i] * body.inverseMass);
                x[static_cast<size_t>(3 + i)] = force->angular[i] * inverse;
            }
        }
    best_ = x;
    StepTime straight = time;
    straight.straight = true;
    forcesLater(x, left, constraints, time);
    f32 error = weighed(weight_, left), least = error;
    enough = std::max(enough, static_cast<double>(error)) / 4096;
    if (!(enough < error)) return;
    for (int round = 0; round < 17; round++) {
        for (size_t i = 0; i < n; i++) rest_[i] = left[i], search_[i] = left[i] * weight_[i], step[i] = 0;
        f32 before = error;
        for (size_t tries = 0;;) {
            for (size_t i = 0; i < n; i++) trial_[i] = search_[i] + x[i];
            forcesLater(trial_, change_, constraints, straight);
            f32 bend = 0;
            for (size_t i = 0; i < n; i++) change_[i] = change_[i] - left[i], bend += change_[i] * search_[i];
            if (bend <= 0) break;
            const f32 far = before / bend;
            f32 now = 0;
            for (size_t i = 0; i < n; i++) {
                step[i] = step[i] + f32(far * search_[i]);
                rest_[i] = rest_[i] - f32(far * change_[i]);
                eased_[i] = rest_[i] * weight_[i];
                now += eased_[i] * rest_[i];
            }
            if (++tries >= n + 8 || now <= enough) break;
            const f32 keep = now / before;
            for (size_t i = 0; i < n; i++) search_[i] = eased_[i] + f32(keep * search_[i]);
            before = now;
        }
        for (size_t i = 0; i < n; i++) x[i] = x[i] - step[i];
        // Half the way back, then on or back by half of that, wherever the error was less
        f32 most = error * 1.125, part = 1, last = std::numeric_limits<float>::max();
        const f32 good = error * 0.015625;
        for (int halves = 0;;) {
            forcesLater(x, left, constraints, time);
            error = weighed(weight_, left);
            if (error < good || ++halves > 10) break;
            part *= 0.5;
            f32 by = part, kept = error;
            if (last <= most) by = -part, kept = last, most = error;
            last = kept;
            for (size_t i = 0; i < n; i++) x[i] = x[i] + f32(by * step[i]);
        }
        if (error <= enough) return;
        if (error < least) least = error, best_ = x;
    }
    if (least != error) forcesLater(best_, left, constraints, time);
}

void Integrator::placeLater(Frame& frame, const StepTime& time) {
    Node node;
    node.frame = &frame;
    node.joint = &jointOf(frame);
    node.joint->remember(node.memory);
    placeNode(node, time);
    softMoved(frame);
    for (Frame* child : frame.children) placeLater(*child, time);
}

void Integrator::solveLater(const std::vector<Pack*>& packs, const Constraints& constraints, const StepTime& time, const std::function<bool(Pack&)>& resting) {
    later_.clear();
    for (Pack* pack : packs) addLater(pack->root(), true);
    for (size_t next = 0;; next++) {
        if (!nodes_.empty()) findLater(constraints, time, !next);
        freeNodes();
        if (next == later_.size()) break;
        addLater(*later_[next], true);
    }
    const auto stop = [](auto& self, Frame& frame) -> void {
        frame.speed = {};
        jointOf(frame).setSpeed({});
        softMoved(frame);
        for (Frame* child : frame.children) self(self, *child);
    };
    for (Pack* pack : packs) {
        if (resting(*pack)) stop(stop, pack->root());  // PS2 0x179700: it stays where it is
        else placeLater(pack->root(), time);
    }
}

void Integrator::solve(const std::vector<Pack*>& packs, Constraints& constraints, const StepTime& time, const std::function<bool(Pack&)>& resting,
                       const std::function<void(Pack&)>& moved, const std::function<void(Pack&, const Pose&)>& setPlace) {
    if (time.laterRules) {
        solveLater(packs, constraints, time, resting);
        while (!constraints.empty()) {
            constraints.back()->finish();
            constraints.pop_back();
        }
        for (Pack* pack : packs) moved(*pack);
        return;
    }
    for (Pack* pack : packs) addNodes(pack->root(), nullptr);
    groups_[0].clear(), groups_[1].clear(), settled_.clear();
    for (const auto& node : nodes_) (node->settled ? settled_ : groups_[node->second]).push_back(node.get());
    if (!groups_[0].empty()) solveGroup(groups_[0], &constraints, time);
    for (Node* node : groups_[0]) node->moved = false;  // for those of the second group that hang on them
    if (!groups_[1].empty()) solveGroup(groups_[1], nullptr, time);
    for (Node* node : settled_) placeNode(*node, time);

    bool anyAsleep = false;
    for (Pack* pack : packs) anyAsleep |= resting(*pack);
    if (anyAsleep) {
        for (const auto& node : nodes_) {
            Frame& frame = *node->frame;
            const Frame* top = &frame;
            while (top->parent) top = top->parent;
            if (top->pack->rest != Rest::Asleep) continue;
            placeNode(*node, {});
            node->joint->setSpeed({});
            frame.speed = {};
        }
    }
    while (!constraints.empty()) {
        constraints.back()->finish();
        constraints.pop_back();
    }
    for (const auto& node : nodes_) softMoved(*node->frame);
    freeNodes();
    for (Pack* pack : packs) {
        const Frame& root = pack->root();
        if (pack->kind == static_cast<uint8_t>(PackKind::Car) && !root.priority && jointOf(root).kind() == JointKind::Free) {
            // A car that is thrown too hard goes back most of its way
            const f32* a = jointOf(root).accelerations();
            const double rate = time.rate;
            if (rate * rate * rate * rate < a[2] * a[2] + a[1] * a[1] + a[0] * a[0]) {
                const double back = time.seconds * 0.875;
                const V3 &v = root.speed.linear, &p = root.pose.position;
                setPlace(*pack, {V3{p.x - back * v.x, p.y - f32(back * v.y), p.z - f32(back * v.z)}, root.pose.turn});
            }
        }
        moved(*pack);
    }
}

void Integrator::settle(Frame& root, bool keepFreeRoot) {
    addNodes(root, nullptr);
    for (const auto& node : nodes_) {
        // FreeJoint can reuse the supplied pose and speed without integrating
        // a zero step. Children still need their full first placement.
        const bool placed = keepFreeRoot && node->frame == &root && node->joint->kind() == JointKind::Free;
        placeNode(*node, {}, placed);
    }
    freeNodes();
}

bool Integrator::moveAlone(Pack& pack, const StepTime& time) {
    Frame& root = pack.root();
    if (!root.children.empty()) return false;
    const JointKind kind = jointOf(root).kind();
    if (kind != JointKind::Free && kind != JointKind::FreePoint) return false;
    MovingJoint& joint = jointOf(root);
    f32 *a = joint.accelerations(), *v = joint.speeds();
    const FrameData& body = *root.body;
    const double dt = time.seconds;
    V3& place = pack.place.position;
    const auto along = [dt](f32* to, const f32* by) {
        to[0] = dt * by[0] + to[0];
        to[1] = dt * by[1] + to[1];
        to[2] = f32(dt * by[2]) + to[2];
    };
    if (kind == JointKind::Free) {
        if (!root.priority) {
            const f32 pull[3] = {gravity_.x * body.gravity, gravity_.y * body.gravity, gravity_.z * body.gravity};
            for (int i = 0; i < 3; i++) a[i] = pull[i], a[3 + i] = 0;
        } else {
            along(v + 3, a + 3);
        }
        along(v, a);
        root.speed = {V3{v[0], v[1], v[2]}, V3{v[3], v[4], v[5]}};
        place = {dt * v[0] + place.x, dt * v[1] + place.y, f32(dt * v[2]) + place.z};
        turnBy(pack.place.turn, {dt * v[3], dt * v[4], dt * v[5]});
        root.pose = pack.place;
        softMoved(root);
        return true;
    }
    if (!root.priority) {
        double drag = body.inverseMass * body.damping;
        drag = drag / (dt * drag + 1.0);
        const double pull = (1.0 - dt * drag) * body.gravity;
        a[0] = f32(gravity_.x * pull) - f32(drag * v[0]);
        a[1] = f32(gravity_.y * pull) - f32(drag * v[1]);
        a[2] = gravity_.z * pull - f32(drag * v[2]);
    }
    along(v, a);
    root.speed.linear = {v[0], v[1], v[2]};
    place = {dt * v[0] + place.x, dt * v[1] + place.y, f32(dt * v[2]) + place.z};
    root.pose.position = place;
    softMoved(root);
    return true;
}

}  // namespace rerun::physics

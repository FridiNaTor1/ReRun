#include "physics/simulation.h"

#include <algorithm>
#include <stdexcept>

namespace rerun::physics {
namespace {

bool free(const Frame& frame) {
    const auto* joint = frame.joint.get();
    return joint && (static_cast<const MovingJoint*>(joint)->kind() == JointKind::Free || static_cast<const MovingJoint*>(joint)->kind() == JointKind::FreePoint);
}

template <typename F>
void each(Frame& frame, const F& f) {  // the root, then what hangs below, each before its children (0x17fa70)
    f(frame);
    for (Frame* child : frame.children) each(*child, f);
}

Pack& topOf(Pack& pack) {
    const Frame* top = &pack.root();
    while (top->parent) top = top->parent;
    return *top->pack;
}

void jump(Frame& root) {
    each(root, [](Frame& f) {
        f.before = f.pose;
        f.jumped = true;
    });
}

// What a level's file says of the joint's way and speed (message 1: 0x1d6a60, 0x1d7050, 0x1d73b0, 0x1d72a0)
void begin(MovingJoint& joint, const pita::MotionState& from) {
    const auto& [one, two] = from.turnAndMove;
    switch (joint.kind()) {
        case JointKind::Slide:
        case JointKind::Hinge: {
            JointMemory m{};
            m[0] = from.value[0], m[1] = from.value[1];
            joint.recall(m);
            break;
        }
        case JointKind::Free:
        case JointKind::Led:
        case JointKind::FreePoint: joint.setSpeed({V3(one), V3(two)}); break;
        case JointKind::Ball: joint.setSpeed({{}, V3(one)}); break;
        default: break;
    }
}

}  // namespace

Simulation::Simulation(Host& host, world::Random& random, const Materials& materials)
    : host_(host), materials_(materials), integrator_(random, gravity_), contacts_(host_, materials_) {}

std::unique_ptr<Pack> Simulation::make(const pita::Pack& data, const pita::Instance* instance) {
    auto found = data_.find(&data);
    if (found == data_.end()) found = data_.emplace(&data, packData(data, adjustBody)).first;
    const PackData& body = found->second;
    if (body.frames.empty()) throw FormatError("pack " + data.name + " has no frame");
    auto pack = std::make_unique<Pack>();
    pack->data = &data;
    pack->body = &body;
    pack->kind = static_cast<uint8_t>(body.kind);
    pack->contactClass = static_cast<uint8_t>(body.mobility);
    pack->space = this;
    for (size_t i = 0; i < body.frames.size(); i++) {
        auto frame = std::make_unique<Frame>();
        frame->pack = pack.get();
        frame->data = &data.frames[i];
        frame->body = &body.frames[i];
        frame->joint = makeJoint(frame->body->joint, *frame);
        frame->driven = frame->body->flags & FrameData::kDriven;  // piFrame::message, 3: when it is loaded
        if (instance) begin(jointOf(*frame), instance->motions.at(i));
        if (frame->body->parent != FrameData::kNoParent) {
            frame->parent = pack->frames.at(frame->body->parent).get();
            frame->parent->children.push_back(frame.get());
        }
        pack->frames.push_back(std::move(frame));
    }
    integrator_.settle(pack->root());
    jump(pack->root());
    return pack;
}

bool Simulation::neverMoves(Pack& pack) {
    bool all = true;
    each(topOf(pack).root(), [&](Frame& f) {
        if (static_cast<MovingJoint&>(*f.joint).kind() != JointKind::Rigid) f.still = all = false;
        else f.still = !f.parent || f.parent->still;
    });
    return all;
}

void Simulation::tellChildren(Pack& pack) {
    for (const auto& solid : pack.solids) solid->contactClass = pack.contactClass;  // those in the ground are asked by theirs
    for (Pack* child : pack.children) {
        child->still = pack.still;
        child->rest = pack.rest;
        tellChildren(*child);
    }
}

void Simulation::add(Pack& pack) {
    if (pack.body->startsAsleep) pack.rest = Rest::Asleep;
    pack.still = neverMoves(pack);
    setAdded(pack, true);
    tellChildren(pack);
    settle(pack);
    jump(pack.root());
    intoLists(pack);
}

void Simulation::adopt(std::vector<Pack*> stepping, std::vector<Pack*> awake, std::vector<Pack*> quiet, std::vector<Pack*> led) {
    boxesCurrent_ = false;
    stepping_ = std::move(stepping);
    awake_ = std::move(awake);
    quiet_ = std::move(quiet);
    led_ = std::move(led);
}

void Simulation::remove(Pack& pack) {
    if (!pack.isRoot()) {
        detach(pack);
        return;
    }
    outOfLists(pack);  // what waits in `changes_` stays: it counts if the pack is back by the end of the step
    setAdded(pack, false);
}

// 0x180540
void Simulation::setAdded(Pack& pack, bool on) {
    pack.added = pack.wanted = on;
    for (Pack* child : pack.children) setAdded(*child, on);
}

void Simulation::ended(Pack& pack) {
    boxesCurrent_ = false;
    if (pack.island) pack.island->forget(pack);
    for (auto* list : {&quiet_, &led_, &awake_, &stepping_}) take(*list, pack);
    std::erase_if(changes_, [&](const auto& c) { return c.first == &pack; });
    outOfGround(pack, false);
    contacts_.forget(pack);
    // A force lies in the island of what it moves: the one of a fixed or hung pack in that of the pack it touches (0x1d9b20)
    for (const Pack* other : stepping_)
        if (other->island) other->island->forget(pack);
    std::erase_if(left_, [&](const std::weak_ptr<Island>& weak) {
        const auto island = weak.lock();
        if (island) island->forget(pack);
        return !island;
    });
    if (Frame* holder = pack.root().parent) {
        std::erase(holder->children, &pack.root());
        std::erase(holder->pack->children, &pack);
    }
    for (Pack* child : pack.children) child->root().parent = nullptr;
}

void Simulation::setRoom(const V3& centre, const V3& half, const V3& gravity) {
    centre_ = centre;
    half_ = half;
    gravity_ = gravity;
}

void Simulation::fade(Pack& pack, bool out) {
    pack.contactClass = out ? uint8_t{0} : static_cast<uint8_t>(pack.body->mobility);
    Pack& top = topOf(pack);
    tellChildren(top);
    if (!contacts_.laterRules || !top.added) return;
    if (colliding_) changeLater(top, kSameClass);
    else file(top);  // PS2 0x192d30
}

void Simulation::reshape(Pack& pack, const pita::Pack& data) {
    auto body = std::make_unique<PackData>(packData(data, adjustBody));
    if (body->frames.size() != pack.frames.size() || pack.added) throw std::logic_error("a pack that cannot be reshaped");
    pack.data = &data;
    pack.body = body.get();
    pack.kind = static_cast<uint8_t>(body->kind);
    pack.contactClass = static_cast<uint8_t>(body->mobility);
    for (size_t i = 0; i < pack.frames.size(); i++) {
        Frame& frame = *pack.frames[i];
        frame.data = &data.frames[i];
        if (body->frames[i].joint != frame.body->joint) {
            frame.body = &body->frames[i];
            frame.joint = makeJoint(frame.body->joint, frame);
        }
        frame.body = &body->frames[i];
        if (!frame.soft) frame.soft = std::make_shared<Soft>();
        frame.own = nullptr;
        frame.soft->body.reset();
        frame.soft->shape = std::make_shared<SoftShape>(SoftShape::of(data, data.frames[i], frame.body));  // those of the files are kept by their address
    }
    pack.solids.clear();
    pack.solidsMade = false;
    pack.own = std::move(body);
}

void Simulation::resize(Frame& frame, const V3& by) {
    frame.pack->solidsMade = false;  // 0x1c1660
    if (!frame.own) {
        frame.own = std::make_shared<std::vector<Shape>>();
        for (const uint32_t shape : frame.body->shapes) frame.own->push_back(frame.pack->body->shapes[shape]);
    }
    const auto larger = [&](V3& v) { v = {v.x * by.x, v.y * by.y, v.z * by.z}; };
    const f32 length = std::sqrt(by.x * by.x + by.y * by.y + by.z * by.z);
    for (Shape& shape : *frame.own) {
        const double radius = length * shape.radius;
        shape.radius = radius < 0.125 ? 0.125 : radius;  // 0x2b39cc
        for (V3& p : shape.points) larger(p);
        if (shape.kind != ShapeKind::Line) continue;
        const V3 side = anyNormalTo(shape.points[1]);
        const double x = side.x * by.x, y = side.y * by.y;
        const f32 z = side.z * by.z;
        shape.lineRadius = std::sqrt(x * x + y * y + z * z) * shape.lineRadius;
    }
}

void Simulation::reshape(Frame& frame, std::vector<Shape> shapes) {
    frame.pack->solidsMade = false;
    frame.own = std::make_shared<std::vector<Shape>>(std::move(shapes));
}

void Simulation::restore(Frame& frame) {
    if (!frame.own && !softBodies_.ownShape(frame)) return;
    frame.pack->solidsMade = false;
    frame.own = nullptr;
    softBodies_.restore(frame);
}

void Simulation::renew(Pack& pack) {
    outOfGround(pack, false);
    pack.solids.clear();
    pack.solidsMade = false;
    pack.gone = pack.still = false;
    pack.rest = Rest::Awake;
    pack.contactClass = static_cast<uint8_t>(pack.body->mobility);
}

std::vector<Pack*>* Simulation::listFor(Pack& pack) {
    // PS2 0x176670: what nothing can touch at the moment is in none, and joins at the end once something can
    const Mobility m = contacts_.laterRules ? static_cast<Mobility>(pack.contactClass) : mobility(pack);
    if (m == Mobility::AsData) return nullptr;
    if (pack.still) return m == Mobility::Fixed ? nullptr : &quiet_;
    return pack.rest == Rest::Asleep ? &quiet_ : m == Mobility::Led ? &led_ : &awake_;
}

// PS2 0x176670: whoever stays in a list keeps the place in it
void Simulation::file(Pack& pack) {
    if (pack.kind == static_cast<uint8_t>(PackKind::Outside)) return;
    boxesCurrent_ = false;
    auto* belongs = listFor(pack);
    for (auto* list : {&quiet_, &led_, &awake_})
        if (list != belongs) take(*list, pack);
    if (belongs && std::find(belongs->begin(), belongs->end(), &pack) == belongs->end()) belongs->push_back(&pack);
}

// PS2 0x21abd0: in the later versions the last one moves into the gap. The order counts: of two that touch, the later one is asked first
void Simulation::take(std::vector<Pack*>& list, Pack& pack) {
    const auto at = std::find(list.begin(), list.end(), &pack);
    if (at == list.end()) return;
    if (contacts_.laterRules) {
        *at = list.back();
        list.pop_back();
    } else {
        list.erase(at);
    }
}

void Simulation::intoLists(Pack& pack) {
    surround(pack);
    if (pack.kind == static_cast<uint8_t>(PackKind::Outside)) return;
    const auto join = [&](std::vector<Pack*>& list) {
        if (!contacts_.laterRules || std::find(list.begin(), list.end(), &pack) == list.end()) list.push_back(&pack);
    };
    if (auto* list = listFor(pack)) join(*list);
    if (!pack.still) join(stepping_);
}

void Simulation::outOfLists(Pack& pack) {
    leave(pack);
    if (pack.kind == static_cast<uint8_t>(PackKind::Outside)) return;
    for (auto* list : {&quiet_, &led_, &awake_, &stepping_}) take(*list, pack);
}

void Simulation::leave(Pack& pack) {
    boxesCurrent_ = false;
    // Whatever hangs up or stands still within a step keeps its island, where forces point to others that may end before it
    if (pack.island) left_.push_back(pack.island);
    if (pack.kind == static_cast<uint8_t>(PackKind::Outside)) return;
    if (pack.still && mobility(pack) == Mobility::Fixed) outOfGround(pack, true);
}

void Simulation::settle(Pack& pack) {
    integrator_.settle(pack.root());
    surround(pack);
}

void Simulation::refresh(Pack& pack, bool defer) {
    pack.extent.clear();
    for (Pack* child : pack.children) {
        refresh(*child, defer);
        pack.extent.grow(child->extent);
    }
    if (!pack.solidsMade) {
        if (colliding_) return;
        pack.solidsMade = true;
        outOfGround(pack, false);
        pack.solids.clear();
        const auto make = [&](const auto& self, Frame& frame) -> void {
            for (size_t i = 0; i < (frame.own ? frame.own->size() : frame.body->shapes.size()); i++) {
                auto solid = std::make_unique<Solid>();
                solid->frame = &frame;
                solid->serial = ++serials_;
                solid->own = frame.own;
                solid->shape = frame.own ? &(*frame.own)[i] : &pack.body->shapes[frame.body->shapes[i]];
                pack.solids.push_back(std::move(solid));
            }
            for (Frame* child : frame.children)
                if (child->pack == &pack) self(self, *child);
        };
        make(make, pack.root());
    }
    for (const auto& solid : pack.solids) {
        solid->refresh(pack.contactClass, kStepSeconds, defer);
        pack.extent.grow(solid->extent);
    }
}

void Simulation::intoGround(Pack& pack) {
    std::vector<Solid*> solids;
    const auto collect = [&](const auto& self, Pack& p) -> void {
        if (!p.contactClass) return;
        for (const auto& solid : p.solids) solids.push_back(solid.get());
        for (Pack* child : p.children) self(self, *child);
    };
    collect(collect, pack);
    ground_.put(solids);
    if (std::ranges::any_of(solids, [](const Solid* s) { return s->shape->flags & Shape::kBends; }) &&
        std::ranges::find(bendingGround_, &pack) == bendingGround_.end())
        bendingGround_.push_back(&pack);
}

void Simulation::outOfGround(Pack& pack, bool all) {
    std::vector<Solid*> solids;
    const auto collect = [&](const auto& self, Pack& p) -> void {
        for (const auto& solid : p.solids) solids.push_back(solid.get());
        if (all)
            for (Pack* child : p.children) self(self, *child);
    };
    collect(collect, pack);
    ground_.take(solids);
    std::erase(bendingGround_, &pack);
}

void Simulation::surround(Pack& pack, bool defer) {
    boxesCurrent_ = false;
    refresh(pack, defer && !pack.still);
    if (!colliding_ && pack.still && pack.added && mobility(pack) == Mobility::Fixed && pack.kind != static_cast<uint8_t>(PackKind::Outside)) intoGround(pack);
}

void Simulation::moved(Pack& pack) {
    surround(pack);
    const Frame& root = pack.root();
    const V3& at = root.pose.position;
    for (int i = 0; i < 3; i++)
        if (half_[i] <= std::fabs(centre_[i] - at[i])) {
            if (free(root) && pack.added) host_.lost(pack);
            return;
        }
}

void Simulation::wakeNeighbours(const Pack& pack) {
    const Extent& e = pack.extent;
    std::array<f32, 3> low, high;
    for (size_t i = 0; i < 3; i++) low[i] = e.low[i] - 0.5, high[i] = e.high[i] + 0.5;
    for (size_t k = 0; k < quiet_.size(); k++) {
        Pack& other = *quiet_[k];
        bool near = other.rest == Rest::Asleep;
        for (size_t i = 0; i < 3; i++) near = near && low[i] < other.extent.high[i] && other.extent.low[i] < high[i];
        if (near) wake(other);
    }
}

void Simulation::setPlace(Pack& pack, const Pose& place, bool jumps) {
    if (!pack.isRoot()) return;
    Frame& root = pack.root();
    pack.place = place;
    root.pose = place;
    if (root.active) wake(pack);
    settle(pack);
    if (jumps) jump(root);
}

void Simulation::correctMotion(Pack& pack, const Pose& place, const Motion& speed) {
    if (!pack.isRoot()) return;
    setSpeed(pack, speed);
    pack.place = pack.root().pose = place;
    integrator_.settle(pack.root(), true);
    surround(pack);
}

void Simulation::setPlaceAnew(Pack& pack, const Pose& place) {
    Pack& top = topOf(pack);
    outOfLists(top);
    setPlace(pack, place, true);
    intoLists(top);
}

void Simulation::setSpeed(Pack& pack, const Motion& speed) {
    wake(pack);
    pack.root().joint->setSpeed(speed);
}

void Simulation::wake(Pack& pack) {
    Pack& top = topOf(pack);
    if (top.still) return;
    const bool was = top.rest == Rest::Asleep;
    top.rest = Rest::Awake;
    if (!was) return;
    tellChildren(top);
    wakeNeighbours(top);
    changeLater(top, kSameClass);
}

void Simulation::sleep(Pack& pack) {
    Pack& top = topOf(pack);
    if (top.still) return;
    each(top.root(), [](Frame& f) { f.joint->setSpeed({}); });
    if (!top.body->sleeps) return;
    top.rest = Rest::Asleep;
    tellChildren(top);
    changeLater(top, kSameClass);
}

bool Simulation::resting(Pack& pack) {
    if (!pack.body->sleeps) return false;
    bool fast = false;
    const double most = contacts_.laterRules ? 1.0 : 0.5625, turning = contacts_.laterRules ? 9.0 : 16.0;  // PS2 0x1905f0, HD 0x2560c0
    each(pack.root(), [&](const Frame& f) {
        const V3 &v = f.speed.linear, &w = f.speed.angular;
        const f32 lively = v.z * v.z + v.y * v.y + v.x * v.x + (w.z * w.z + w.y * w.y + w.x * w.x) * turning;
        if (lively > most) fast = true;
    });
    if (!fast) {
        if (pack.rest == Rest::Asleep) return true;
        if (ticks_ & 0x1f) return false;
        pack.rest = static_cast<Rest>((static_cast<int>(pack.rest) + 1) & 7);
        if (pack.rest != Rest::Asleep) return false;
        sleep(pack);
        return true;
    }
    wake(pack);
    return false;
}

void Simulation::changeLater(Pack& pack, uint8_t to) {
    if (pack.kind == static_cast<uint8_t>(PackKind::Outside)) return;
    for (auto& change : changes_)
        if (change.first == &pack) {
            if (to != kSameClass) change.second = to;
            return;
        }
    changes_.emplace_back(&pack, to);
}

void Simulation::change(Pack& pack, uint8_t to) {
    if (!pack.added || !pack.isRoot()) return;
    if (neverMoves(pack) && pack.still && to == kSameClass) return;
    if (contacts_.laterRules) leave(pack);
    else outOfLists(pack);
    pack.still = neverMoves(pack);
    if (to != kSameClass && to != pack.contactClass) {
        outOfGround(pack, false);
        pack.contactClass = to;
    }
    tellChildren(pack);
    if (contacts_.laterRules) {
        file(pack);
        if (pack.still) take(stepping_, pack);
    }
    intoLists(pack);
}

void Simulation::settleChanges() {
    // The list may grow while it is worked through
    for (size_t i = 0; i < changes_.size(); i++) change(*changes_[i].first, changes_[i].second);
    changes_.clear();
}

void Simulation::hung(Pack& pack) {
    tellChildren(pack);
    each(pack.root(), [this](Frame& f) {
        f.driven = f.body->flags & FrameData::kDriven;
        if (!f.pack->isRoot() && free(f)) {  // rides fixed (0x1a6b10)
            f.under.push_back(std::move(f.joint));
            f.joint = makeJoint(JointKind::Rigid, f);
        }
        softBodies_.hung(f);
    });
}

void Simulation::attach(Pack& child, Frame& to, const Pose& place) {
    Frame& root = child.root();
    if (!child.isRoot()) detach(child);
    const Frame* top = &to;
    while (top->parent) top = top->parent;
    if (top == &root) return;
    if (child.still) outOfGround(child, true);
    outOfLists(child);
    child.place = place;
    to.children.push_back(&root);
    to.pack->children.push_back(&child);
    root.parent = &to;
    Pack& all = topOf(child);
    // A second attachment can make the terrain rigid again during a contact.
    // surround cannot put it back into the ground tree until collision traversal ends.
    if (contacts_.laterRules && colliding_ && !all.still && mobility(all) == Mobility::Fixed) changeLater(all, kSameClass);
    else change(all, kSameClass);
    hung(all);
    if (all.added) settle(all);
    jump(root);
}

void Simulation::takeOver(Pack& pack, std::unique_ptr<Joint> next) {
    static_cast<MovingJoint&>(*next).takeFrameSpeed();
    pack.root().joint = std::move(next);
    changeLater(pack, kSameClass);
}

void Simulation::uncover(Pack& pack) {
    auto below = std::move(pack.root().under.back());
    pack.root().under.pop_back();
    takeOver(pack, std::move(below));
}

void Simulation::setFree(Pack& pack) {
    Frame& root = pack.root();
    auto old = std::move(root.joint);
    takeOver(pack, makeJoint(JointKind::Free, root));
    root.under.push_back(std::move(old));
}

bool Simulation::loosen(Pack& pack) {
    Frame& root = pack.root();
    const auto isFree = [&] { return static_cast<const MovingJoint&>(*root.joint).kind() == JointKind::Free; };
    if (isFree()) return false;
    while (!root.under.empty()) uncover(pack);
    if (!isFree()) setFree(pack);
    return true;
}

void Simulation::detach(Pack& child) {
    if (child.isRoot()) return;
    Pack& before = topOf(child);
    Frame& root = child.root();
    if (child.still) outOfGround(child, true);
    child.place = root.pose;
    std::erase(root.parent->pack->children, &child);
    std::erase(root.parent->children, &root);
    root.parent = nullptr;
    if (child.added || before.added) {
        if (!root.under.empty()) uncover(child);
        if (!free(root)) setFree(child);
        child.rest = Rest::Awake;
        add(child);
    }
    hung(child);
    hung(before);
}

void Simulation::swapJoint(Frame& frame, JointKind kind) {
    auto next = makeJoint(kind, frame);
    next->takeFrameSpeed();
    frame.under.push_back(std::exchange(frame.joint, std::move(next)));
    if (frame.active) changeLater(topOf(*frame.pack), kSameClass);
}

void Simulation::swapBack(Frame& frame) {
    if (frame.under.empty()) return;
    frame.joint = std::move(frame.under.back());
    frame.under.pop_back();
    jointOf(frame).takeFrameSpeed();
    if (frame.active) changeLater(topOf(*frame.pack), kSameClass);
}

void Simulation::clock(uint32_t ticks, float now) {
    ticks_ = ticks;
    now_ = now;
}

void Simulation::ignore(Pack& a, Pack& b, double seconds) { contacts_.ignore(a, b, now_ + seconds); }

void Simulation::push(Frame& frame, const V3& force, const V3& point) {
    V3 arm = point - frame.pose.position;
    shortenArm(frame, arm);
    push(frame, {force, cross(arm, force)});
}
void Simulation::push(Frame& frame, const Motion& force) {
    host_.pushed(frame, force);
    Push::add(frame, force);
}

void Simulation::collide() {  // 0x1b34a0
    contacts_.start(now_);
    colliding_ = true;
    const auto check = [this](Pack& pack, Pack& other) {  // 0x1b30e0
        if (!Contacts::classesMeet(pack.contactClass, other.contactClass)) return;
        if (pack.rest == Rest::Asleep && other.rest == Rest::Asleep) return;
        if (pack.extent.meets(other.extent) && !contacts_.ignored(pack, other)) contacts_.pair(pack, other);
    };
    const auto against = [&](Pack& pack, const std::vector<Pack*>& others, size_t from) {
        for (size_t i = from; i < others.size(); i++) check(pack, *others[i]);
    };
    // Keep the order, including when a contact removes or moves something. As soon as
    // the list or a box changes, carry on one at a time from the very next pair.
    boxesCurrent_ = awake_.size() >= 16;
    if (boxesCurrent_) {
        boxes_.resize(awake_.size() / 4);
        for (size_t i = 0; i < boxes_.size() * 4; i++) {
            const Extent& e = awake_[i]->extent;
            for (size_t k = 0; k < 3; k++) {
                boxes_[i / 4].low[k][i % 4] = e.low[k].value();
                boxes_[i / 4].high[k][i % 4] = e.high[k].value();
            }
        }
    }
    const auto awake = [&](Pack& pack, size_t i) {
        const Extent& e = pack.extent;
        while (boxesCurrent_ && i / 4 < boxes_.size()) {
            const Boxes& b = boxes_[i / 4];
            const auto apart = [&](size_t k) { return (e.high[k].value() <= b.low[k]) | (b.high[k] <= e.low[k].value()); };
            const auto skip = apart(0) | apart(1) | apart(2);
            const size_t end = i / 4 * 4 + 4;
            if (skip[0] & skip[1] & skip[2] & skip[3]) {
                i = end;
                continue;
            }
            for (; i < end && boxesCurrent_; i++)
                if (!skip[i % 4]) check(pack, *awake_[i]);
        }
        against(pack, awake_, i);
    };
    const auto ground = [this](Pack& pack) {
        ground_.meeting(pack.extent, [&](Solid& solid) {
            if (Contacts::classesMeet(pack.contactClass, solid.contactClass) && !contacts_.ignored(pack, *solid.frame->pack)) contacts_.pairGround(pack, solid);
        });
    };
    for (size_t i = 0; i < awake_.size(); i++) {
        Pack& pack = *awake_[i];
        if (!pack.contactClass) continue;
        awake(pack, i + 1);
        against(pack, led_, 0);
        if (pack.rest == Rest::Asleep) continue;
        against(pack, quiet_, 0);
        if (pack.contactClass != static_cast<uint8_t>(Mobility::Fixed)) ground(pack);
    }
    for (size_t i = 0; i < led_.size(); i++) {
        Pack& pack = *led_[i];
        if (!pack.contactClass || pack.rest == Rest::Asleep) continue;
        against(pack, quiet_, 0);
        ground(pack);
    }
    colliding_ = false;
    if (!((ticks_ - 0x10) & 0x1f)) contacts_.tidy();
}

void Simulation::beginStep() {
    const auto remember = [](Frame& f) {
        f.before = f.pose;
        f.jumped = false;
    };
    for (Pack* pack : stepping_) each(pack->root(), remember);
    for (Pack* pack : bendingGround_) each(pack->root(), remember);
    softBodies_.beginStep();
    for (Pack* pack : stepping_) each(pack->root(), [&](Frame& f) { jointOf(f).beginStep(host_, time); });
}

void Simulation::solve(const std::vector<Pack*>& packs, std::vector<std::unique_ptr<Constraint>>& constraints) {
    integrator_.solve(
        packs, constraints, time, [this](Pack& p) { return resting(p); }, [this](Pack& p) { moved(p); },
        [this](Pack& p, const Pose& place) {
            // Only Xbox takes back 7/8 of a hard throw. PS2 0x1916f8 and HD 0x2560c0 go straight to the sleep test.
            if (!contacts_.laterRules) setPlace(p, place, false);
        });
}

void Simulation::solveAlone(Pack& pack) {
    std::vector<std::unique_ptr<Constraint>> none;
    solve({&pack}, none);
}

void Simulation::move() {
    // A rigid joint stays in the ground tree (PS2 0x1759e0, 0x176670).
    // Its control points can still move. Refit its solids after the soft
    // step, including the step that releases the bend. Rebuilding shapes
    // can remove and reinsert the pack while we walk this list.
    const auto ground = bendingGround_;
    for (Pack* pack : ground) surround(*pack);
    const std::vector<Pack*> all = stepping_;
    for (Pack* pack : all) {
        if (!pack->added || pack->island || pack->rest == Rest::Asleep) continue;
        if (integrator_.moveAlone(*pack, time)) {
            resting(*pack);
            moved(*pack);
        } else {
            solveAlone(*pack);
        }
    }
    for (Pack* pack : all) {
        if (!pack->added || !pack->island) continue;
        const std::shared_ptr<Island> island = pack->island;
        if (!island->packs.empty()) solve(island->packs, island->constraints);
        island->packs.clear();
        pack->island = nullptr;
    }
}

std::unique_ptr<Space> makeSpace(Host& host, world::Random& random, const Materials& materials) {
    return std::make_unique<Simulation>(host, random, materials);
}

}  // namespace rerun::physics

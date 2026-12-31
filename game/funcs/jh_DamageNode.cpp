// The later versions draw damaged and loose panels in place of a car's attachments.
#include <algorithm>
#include <limits>

#include "data/disc.h"
#include "funcs/chance.h"
#include "funcs/panels.h"
#include "physics/joints.h"
#include "physics/number.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::funcs {

// HD 0x13df70. Carry the speed at the attachment point, then kick
// out from the car. Spin about an axis across the kick.
PanelLaunch launchPanel(const world::Frame& car, const physics::V3& at, world::Random& random) {
    const physics::V3 offset = at - car.place().position;
    physics::V3 away = offset;
    normalize(away);
    away.z = away.z + 1;
    physics::Motion speed = car.speed();
    speed.linear += cross(speed.angular, offset) + away * (5 + 1.5 * part(random));
    speed.angular += cross(physics::V3(0, 0, 4 * aside(random)), away);
    return {speed, 1.25 + 0.5 * part(random)};
}

namespace {

struct NodeData final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    bool root = false, broken = false, detachable = false, lock = false;
    int32_t weight = 0;
    world::MessageList choices;
    float life = 0;
    std::array<world::Scalar, 2> linear, angular;

    void load(world::Fields& f) override {
        f("m1_isRoot", root), f("m1_weight", weight), f("m1_breakPids", choices);
        f("m1_broken", broken), f("m1_detachable", detachable), f("m1_lockParentFrame", lock);
        f("m1_postDetachLife", life), f("m1_tossVLin", linear), f("m1_tossVAng", angular);
    }
};

struct Node final : world::Func {
    using Func::Func;
    struct Panel {
        world::Weak<world::Pack> pack;
        const pita::Pack* damaged = nullptr;
        int parent = -1, weight = 0;
        bool loose = false, looseAfter = false;
        uint8_t stage = 0;  // whole, broken, gone
        std::shared_ptr<const physics::SoftShape> damagedShape;
        float healed = -1;  // since then it is back: for a second the node draws it itself, as it swings to its size
        std::optional<physics::V3> dent;  // HD rotation in the supporting frame

        void turnTo(uint8_t reached) {  // PS2 0x3191c0
            stage = reached;
            if (const auto* node = dynamic_cast<const Node*>(pack->find("jh_DamageNode", false))) node->hold(stage != 1);
        }

        physics::Pose place() const {
            const auto& root = pack->root();
            physics::Pose at = root.place();
            if (stage && dent && root.body && root.body->parent)
                physics::turnBy(at.turn, rotate(root.body->parent->pose.turn, *dent));
            return at;
        }

        // Of its size, `ago` seconds ago (PS2 0x31b1d0, HD 0x13e580)
        double size(const world::World& world, double ago = 0) const {
            const double left = 1.0 - (world.time() - ago - healed);
            if (healed < 0 || !(left > 0)) return 1;
            return std::max(1.0 - left * left * left * left * physics::cosine((1.0 - std::min(left, 1.0)) * 18.849556), 0x1p-8);
        }

        // Its shape when what it hangs on is bent, or it has not its size yet: its points at rest go there with the bent one.
        // PS2 0x319350 lets every panel bend with its car, and 0x31b1d0 hangs the broken one there to draw it
        uint32_t bend(const world::World& world, world::Picture& out, const pita::Pack& mesh) const {
            const physics::Frame& own = *pack->root().body;
            const physics::Frame* on = own.parent;
            const double now = size(world), before = size(world, world.stepLength());
            if (!on || (!physics::SoftBodies::of(*on) && now == 1 && before == 1)) return 0;
            const auto shape = &mesh == damaged ? damagedShape : world.space->softBodies().seen(own);
            std::vector<physics::V3> to, from;
            for (const physics::V3& p : shape->rest.at) {
                to.push_back(physics::softPoint(*on, pointBack(on->pose, point(own.pose, p * now))));
                from.push_back(physics::softPointBefore(*on, pointBack(on->before, point(own.before, p * before))));
            }
            to = shape->coefficients(to), from = shape->coefficients(from);
            world::SeenBend& bend = out.addBend();
            bend.form = shape->rest.form, bend.now = to, bend.before = own.jumped ? to : from;
            return static_cast<uint32_t>(out.bends.size());
        }
    };
    struct Loose {
        const pita::Pack* pack;
        physics::Pose place;
        physics::Motion speed;
        float start, duration;
        uint32_t number;
    };
    std::vector<Panel> parts;
    std::vector<Loose> thrown;
    int whole = 0, left = 0, restore = 0;
    uint32_t next = 0;
    float last = 1, nextBack = 0;

    const NodeData& data() const { return static_cast<const NodeData&>(*shared); }
    void packActive(bool on) override {
        if (on && data().lock && world.setup.rules.overdrive())  // once it hangs on its car
            world.later({[](world::World&, world::Object* node, int) { static_cast<Node*>(node)->hold(true); }, this, 0});
        if (!on || !data().root) return;
        parts.clear(), thrown.clear();
        whole = left = restore = 0;
        last = 1;
    }

    // PS2 0x31a0b0: what the panel hangs on (a hatch, an exhaust) stays put, and moves in its joint only while the broken panel is there
    void hold(bool still) const {
        const physics::Frame& own = *pack()->root().body;
        if (!data().lock || !own.parent) return;
        physics::Frame& on = *own.parent;
        const bool held = physics::jointOf(on).kind() == physics::JointKind::Rigid;
        if (still && !held) world.space->swapJoint(on, physics::JointKind::Rigid);
        else if (!still && held) world.space->swapBack(on);
    }

    // PS2 0x319350. The attached packs are already present through jh_Attachment.
    void gather(const world::Pack& parent, int index, world::Random& random) {
        for (const auto& child : parent.children) {
            const auto* node = dynamic_cast<const Node*>(child->find("jh_DamageNode", false));
            if (!node || node->data().root || node->data().broken) continue;
            const auto& info = node->data();
            Panel& p = parts.emplace_back();
            p.pack = child.get(), p.parent = index, p.loose = info.detachable;
            p.weight = std::max(2, info.weight);
            world.space->softBodies().shape(*child->root().body);  // for the pictures, once
            whole += p.weight;
            if (!info.choices.empty()) {
                const auto& choice = info.choices[random.below(static_cast<uint32_t>(info.choices.size()))];
                if (const auto* spawn = dynamic_cast<const world::Spawn*>(choice.get()))
                    if (const auto batch = world.data().batch(spawn->batch); batch && !batch->instances.empty()) {
                        p.damaged = batch->instances.front().pack;
                        if (!p.damaged->frames.empty()) p.damagedShape = std::make_shared<physics::SoftShape>(physics::SoftShape::of(*p.damaged, p.damaged->frames.front()));
                        for (const auto& object : p.damaged->objects)
                            if (const auto* flag = object.find("m1_detachable")) p.looseAfter = std::get<bool>(flag->data);
                    }
            }
            gather(*child, static_cast<int>(parts.size()) - 1, random);
        }
    }

    // PS2 0x31a140. Only a leaf can come off. Preserve list order on ties.
    Panel* nearest(const physics::V3& point) {
        Panel* picked = nullptr;
        double best = std::numeric_limits<double>::max();
        for (auto& p : parts) {
            if (!p.pack || p.stage == 2 || (p.stage == 1 ? !p.looseAfter : !p.damaged && !p.loose)) continue;
            const auto held = [&](const Panel& child) { return child.parent == &p - parts.data() && child.stage != 2; };
            if (std::any_of(parts.begin(), parts.end(), held)) continue;
            const double score = physics::squared(p.pack->root().place().position - point) + (p.stage ? 64 : p.damaged ? 0 : 1);
            if (score < best) best = score, picked = &p;
        }
        return picked;
    }

    void toss(Panel& p, world::Random& random) {
        const auto& root = pack()->root();
        const auto& part = p.stage ? *p.damaged : p.pack->shared->data;
        const auto& at = p.pack->root().place();
        if (world.onAScreen(frame->place().position, 128)) {
            const auto launch = launchPanel(root, at.position, random);
            thrown.push_back({&part, at, launch.speed, world.time(), static_cast<float>(launch.seconds), ++next});
        }

        // HD 0x13ca14, 0x13cad0. Large replacements change in place.
        // A later loss of the replacement itself has no size test.
        const bool replacing = !p.stage && p.damaged;
        if (p.damaged && p.damaged->frames.empty()) return;
        if (replacing) {
            p.dent.reset();
            const auto half = physics::pictureBox(*p.damaged, p.damaged->frames.front()).half;
            if ((half.x.value() + half.y.value() + half.z.value()) * (1.f / 3) >= 0.5f) return;
        }
        world.bursts.panel(root, part, p.place());
        if (replacing) p.dent = world.bursts.dent();
    }

    void change(const physics::V3& point) {
        if (!data().root) return;
        const float life = pack()->life;
        if (life <= 0.001f) return;
        world::Random random(id * 0x343fd ^ world.stepCount());
        if (parts.empty()) {
            gather(*pack(), -1, random);
            left = whole;
        }
        const int goal = panelWeight(whole, life);
        if (life > last) restore = goal, nextBack = 0;
        if (life < last) {
            restore = 0;
            while (left > goal) {
                Panel* p = nearest(point);
                if (!p) break;
                toss(*p, random);
                left -= p->damaged ? (p->weight + (p->stage == 0)) / 2 : p->weight;
                p->turnTo(p->damaged && !p->stage ? 1 : 2);
                p->pack->hidden = true;
            }
        }
        last = life;
        if (left < restore && world.time() >= nextBack) {  // one at once, then one every half second (PS2 0x31ac90, HD 0x13c338)
            nextBack = world.time() + 0.5f;
            Panel* heal = nullptr;
            for (auto& p : parts)
                if (p.pack && p.stage) {
                    heal = &p;
                    if (p.stage == 2) break;
                }
            if (heal) {
                if (heal->damaged) {
                    heal->turnTo(static_cast<uint8_t>(heal->stage - 1));
                    left += (heal->weight + (heal->stage == 0)) / 2;
                } else {
                    heal->turnTo(0);
                    left += heal->weight;
                }
                heal->healed = world.time();
                world.after(1, {[](world::World&, world::Object* node, int) { static_cast<Node*>(node)->settle(); }, this, 0});
            }
        }
        std::erase_if(thrown, [&](const Loose& l) { return world.time() - l.start >= l.duration; });
    }

    // Those that have their size again stand in the world again
    void settle() {
        for (auto& p : parts)
            if (p.pack && !p.stage && p.healed >= 0 && world.time() - p.healed > 1 - 0.5 * world.stepLength()) p.pack->hidden = p.pack->shared->hidden;
    }

    void show(world::Picture& out) const override {
        for (const auto& p : parts) {
            if (!p.pack) continue;
            const bool grows = !p.stage && p.healed >= 0 && p.pack->hidden && !p.pack->shared->hidden;
            const pita::Pack* mesh = p.stage == 1 ? p.damaged : grows ? &p.pack->shared->data : nullptr;
            if (mesh) {
                auto& b = out.balls.emplace_back();
                b.pack = pack()->id, b.maker = id, b.number = p.pack->id;
                b.ball = mesh, b.place = p.pack->root().place(), b.outlined = true;
                b.bend = mesh->frames.empty() ? 0 : p.bend(world, out, *mesh);
                const physics::Frame& body = *p.pack->root().body;
                b.turnBefore = body.jumped ? b.place.turn : body.before.turn;
                if (p.dent && !grows) {
                    b.hdLighting = false;
                    auto hd = b;
                    hd.hdLighting = true;
                    hd.place = p.place();
                    out.balls.push_back(hd);
                }
            }
        }
        for (const auto& l : thrown) {
            auto& b = out.balls.emplace_back();
            b.pack = pack()->id, b.maker = id, b.number = l.number | 0x80000000u;
            b.ball = l.pack, b.place = l.place, b.outlined = true;
            const double dt = world.time() - l.start;
            b.place.position += l.speed.linear * dt + physics::V3(world.level->gravity) * (0.5 * dt * dt);
            b.place.turn = multiply(physics::turnFrom(l.speed.angular * dt), b.place.turn);
            b.middle = b.place.position, b.end = 128;
            b.hdLighting = false;
        }
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        if (!world.setup.rules.overdrive() || !data().root) return;
        h.add(last), h.add(nextBack), h.add(whole), h.add(left), h.add(restore);
        for (const auto& p : parts) h.add(p.pack), h.add(p.stage), h.add(p.looseAfter), h.add(p.healed);
    }
};

}  // namespace

void panels(world::Pack& car, const physics::V3& hit) {
    if (!car.world.setup.rules.overdrive() || car.shared->data.layout == pita::Layout::Xbox) return;
    if (auto* node = dynamic_cast<Node*>(car.find("jh_DamageNode", false))) node->change(hit);
    for (const auto& f : car.funcs)
        if (f->running && f->shared->className() == "jh_DamageMessenger") f->step();
}

std::optional<LoosePanel> anyPanel(const world::Pack& car, world::Random& random) {
    const auto* root = dynamic_cast<const Node*>(car.find("jh_DamageNode", false));
    if (!root) return {};
    struct Seen {
        LoosePanel panel;
        bool loose;
    };
    std::vector<Seen> all;
    const auto visit = [&](const auto& self, const world::Pack& parent) -> void {
        for (const auto& child : parent.children) {
            const auto* node = dynamic_cast<const Node*>(child->find("jh_DamageNode", false));
            if (!node || node->data().root || node->data().broken) continue;
            Seen seen{{&child->shared->data, child->root().place()}, node->data().detachable || !node->data().choices.empty()};
            for (const auto& p : root->parts)
                if (p.pack.get() == child.get() && p.stage) seen = {{p.stage == 1 ? p.damaged : nullptr, p.place()}, p.looseAfter};
            all.push_back(seen);
            self(self, *child);
        }
    };
    visit(visit, car);
    if (all.empty()) return {};
    const Seen& one = all[random.below(static_cast<uint32_t>(all.size()))];
    if (!one.loose || !one.panel.mesh || one.panel.mesh->frames.empty()) return {};
    const auto half = physics::pictureBox(*one.panel.mesh, one.panel.mesh->frames.front()).half;
    if ((half.x.value() + half.y.value() + half.z.value()) * (1.f / 3) > 0.5f) return {};
    return one.panel;
}

// A later car can be made entirely of panels (Count Earl). Use the same versions as show(), without
// gathering again, changing the random choices or putting back panels which have already come off.
std::vector<physics::CutPart> panelsForCut(const world::Pack& car) {
    std::vector<physics::CutPart> out;
    const auto* root = dynamic_cast<const Node*>(car.find("jh_DamageNode", false));
    if (!root) return out;
    const physics::Pose& at = car.root().place();
    const auto visit = [&](const auto& self, const world::Pack& parent) -> void {
        for (const auto& child : parent.children) {
            const auto* node = dynamic_cast<const Node*>(child->find("jh_DamageNode", false));
            if (!node || node->data().root || node->data().broken) continue;
            const pita::Pack* data = child->hidden ? nullptr : &child->shared->data;
            for (const auto& p : root->parts)
                if (p.pack.get() == child.get() && p.stage == 1) data = p.damaged;
            if (data && data->mesh) {
                const auto& place = child->root().place();
                out.push_back({data, {pointBack(at, place.position), turnFromTo(at.turn, place.turn)}});
            }
            self(self, *child);
        }
    };
    visit(visit, car);
    return out;
}

int panelWeight(const world::Pack& car) {
    const auto* node = dynamic_cast<const Node*>(car.find("jh_DamageNode", false));
    return node ? node->left : 0;
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_DamageNode, rerun::funcs::NodeData, rerun::funcs::Node);
}

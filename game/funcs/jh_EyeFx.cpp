// An eye (0xde110, 0xddb90): its frame looks at the nearest car or driver, or at the camera. The tentacles of the aliens in SP3 and the wisps.
#include <vector>

#include "funcs/steer.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    bool atOnce = false;               // +34
    float rate = 0;                    // +38: of what is missing, in a second
    bool cameraTarget = false;         // +3c: none on the disc
    bool camera = false;               // +3d: the wisps
    float reach = 0;                   // +40
    bool driven = false, cars = false, players = false;  // +44, +45, +46
    float findAgain = 0;               // +48
    float nearestAgain = 0;            // +4c
    void load(Fields& f) override {
        f("m1_instantOrient", atOnce);
        f("m1_orientSpeed", rate);
        f("m1_watchCameraTarget", cameraTarget);
        f("m1_watchCamera", camera);
        f("m1_maxWatchDistance", reach);
        f("m1_watchIntelligent", driven);
        f("m1_watchCars", cars);
        f("m1_watchPlayers", players);
        f("m1_findTargetsDelay", findAgain);
        f("m1_findClosestDelay", nearestAgain);
    }
};

struct EyeFx final : Func {
    using Func::Func;
    bool on = false;                 // +14
    std::vector<Weak<Pack>> seen;    // +18
    float found = 0, chosen = 0;     // +1c, +20: when
    Weak<Pack> target;               // +24: stays the last one when nobody is near any more
    f32 reach;                       // +28: squared

    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    void drop() override { seen.clear(), target = {}, Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on), h.add(found), h.add(chosen), h.add(target ? target->id : 0u);
        for (const Weak<Pack>& p : seen) h.add(p ? p->id : 0u);
    }

    void packActive(bool active) override {
        if (active) world.after(0, {[](World&, Object* self, int) { static_cast<EyeFx*>(self)->begin(); }, this, 0});
        else on = false, target = {}, seen.clear();  // 0xdde90
    }

    void step() override {
        if (!on || data().camera || data().cameraTarget) return;
        if (data().findAgain <= static_cast<double>(world.time()) - found) find();
        if (data().nearestAgain <= static_cast<double>(world.time()) - chosen) choose();
        if (!target || !target->active) return;
        if (!data().atOnce) return funcs::lookAt(*frame->body, target->middle(), data().rate);
        physics::Frame& root = *pack()->root().body;
        put(root, target->middle(), [&] { physics::putAt(root, root.pose); });
    }

    // Where the original draws, for each player's camera in turn, so that it looks at the last one
    void drawn() override {
        if (!on || !(data().camera || data().cameraTarget)) return;
        for (const Ref<Camera>& camera : world.cameras) lookInto(*camera);
    }

private:
    void lookInto(const Camera& camera) {
        if (!data().camera && !camera.watched) return;
        const V3 at = data().camera ? camera.place.position : camera.watched->middle();
        if (!data().atOnce) return funcs::lookAt(*frame->body, at, data().rate);
        put(*pack()->root().body, at, [&] { pack()->setPlace(pack()->body->place, false); });
    }

    void begin() {  // 0xde0e0
        if (packInactive) return;
        on = true;
        reach = static_cast<double>(data().reach) * data().reach;
        find(), choose();
    }

    void find() {  // 0xddf80
        found = world.time();
        seen.clear();
        for (const Ref<Pack>& p : world.active)
            if ((data().driven && p->driven) || (data().cars && p->kind() == 6) || (data().players && p->player)) seen.push_back(p.get());
    }

    void choose() {  // 0xddd80
        chosen = world.time();
        f32 best = 3.4028235e+38f;
        for (const Weak<Pack>& p : seen) {
            if (!p || !p->active) continue;
            const V3 own = worldPoint(), at = p->root().place().position;
            const double x = static_cast<double>(own.x) - at.x, y = static_cast<double>(own.y) - at.y;
            const f32 z = own.z - at.z;
            const double far = x * x + y * y + static_cast<double>(z) * z;
            if (far < reach && far < best) target = p, best = far;
        }
    }

    // Its x towards `at` within this step: the joint when it hangs on something that is in the world, else the whole pack
    template <typename Then>
    void put(physics::Frame& root, const V3& at, Then then) {
        const V3 own = worldPoint();
        const physics::Q4 turn = physics::along({at.x - own.x, at.y - own.y, at.z - own.z});
        physics::Frame& body = *frame->body;
        if (body.parent && body.parent->active) {
            physics::Motion way;
            way.angular = axisAngle(turnFromTo(body.parent->pose.turn, turn));
            body.joint->setWay(way);
            then();
        } else {
            physics::putAt(root, {root.pose.position, turn});
        }
    }
};

}  // namespace

RERUN_FUNC(jh_EyeFx, Shared, EyeFx);

}  // namespace rerun::world

// What the thorns of an arena have punctured flies up in circles, smokes and bursts.
#include "funcs/thorns.h"

#include <algorithm>

#include "funcs/kill_commentary.h"
#include "funcs/pull.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"

namespace rerun::world {

using physics::f32;
using physics::V3;

namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float height = 0;                 // +34: over where it was punctured
    float spin = 0, pull = 0;         // +38, +3c: around that place, and to its circle
    float rise = 0;                   // +40
    float seconds = 0;                // +48
    float inside = 0, outside = 0;    // +4c, +50: the circle grows from the second to both together
    float away = 0;                   // +54: the place is so far from the thorn
    std::string smoke;                // +58
    Ref<Object> bursts;               // +60
    bool crystals = false;            // +68
    void load(Fields& f) override {
        float effect = 0;             // +44: nothing reads it
        f("m1_flyHeight", height), f("m1_flyAngSpeed", spin), f("m1_flyAngKs", pull), f("m1_flyUpSpeed", rise), f("m1_flyEffectKd", effect);
        f("m1_flyTime", seconds), f("m1_flyMinR", inside), f("m1_flyMaxR", outside), f("m1_flyCenterOffset", away);
        f("m1_spewPid", smoke), f("m1_soundBlurp", bursts), f("m1_isCrystals", crystals);
    }
};

const Shared& of(const ThornHandler& handler) { return static_cast<const Shared&>(*handler.shared); }

}  // namespace

float ThornHandler::away() const { return of(*this).away; }
float ThornHandler::seconds() const { return of(*this).seconds; }

bool ThornHandler::has(const Pack& one) const {
    return std::any_of(balloons.begin(), balloons.end(), [&](const Balloon& b) { return b.pack.get() == &one; });
}

void ThornHandler::add(Balloon balloon) {
    balloon.until = static_cast<double>(world.time()) + seconds();
    balloons.push_back(std::move(balloon));
}

void ThornHandler::loaded() {  // 0x87060
    funcs::setKillLines(*pack(), {267});
}

// The original forgets only the packs, not the rest of what it knows of them
void ThornHandler::packActive(bool active) {
    if (!active) balloons.clear();
}

void ThornHandler::step() {  // 0x87030
    const std::vector<Balloon> all = balloons;
    for (const Balloon& balloon : all) {
        fly(balloon);
        smoke();  // of all of them, for each one
    }
    // 0x86e50: from the beginning again after each one
    for (;;) {
        const auto over = std::find_if(balloons.begin(), balloons.end(), [&](const Balloon& b) { return b.until < world.time(); });
        if (over == balloons.end()) break;
        const Ref<Pack> burst = over->pack;
        balloons.erase(over);
        end(*burst);
    }
}

void ThornHandler::fly(const Balloon& balloon) {  // 0x86800
    const Shared& s = of(*this);
    Pack& flies = *balloon.pack;
    const V3& about = balloon.about;
    const physics::Pose& place = flies.root().place();
    if (Camera* camera = world.cameraOf(&flies)) {
        camera->standStill(1);
        const V3& along = balloon.seenAlong;
        const f32 low = about.z - along.z * 12.0;
        const V3 from{about.x - along.x * 12.0, about.y - along.y * 12.0, low + 0.5};
        const V3 to{about.x, about.y, s.height * static_cast<double>(0.667f) + about.z};
        camera->goTo(from, &to, false, 2);
    }
    V3 way{place.position.x - about.x, place.position.y - about.y, 0};
    const f32 far = physics::normalizeLength(way);
    const double left = (balloon.until - static_cast<double>(world.time())) / s.seconds, spin = left * s.spin;
    const V3 axis{way.x * spin, way.y * spin, f32(way.z + 1.0) * spin};
    const f32 circle = (s.inside - left * s.inside) + s.outside;
    const double pull = (circle - far) * s.pull;
    V3 out = physics::cross(axis, way * circle);
    out = V3{way.x * pull + out.x, f32(way.y * pull) + out.y, f32(way.z * pull) + out.z} + pack()->rootPack()->root().speed().linear;
    if (static_cast<double>(s.height) + about.z < place.position.z) out.z = 0;
    else out.z = f32(left * s.rise) + out.z;
    const physics::Motion motion{out, physics::cross(physics::rotate(place.turn, balloon.hole), out)};
    physics::jointOf(*flies.root().body).steer(&motion.linear.x, 5);
    if (physics::SoftBody* soft = world.space->softBodies().bend(*flies.root().body)) {  // 0x86120
        funcs::swing(*soft, static_cast<float>(s.seconds * 0.5), 1, 7);
        soft->grow({0.1f, 0.1f, 0.1f});
    }
}

void ThornHandler::smoke() {  // 0x86690
    for (const Balloon& balloon : balloons)
        if (const Ref<Pack> made = world.makeBatch(of(*this).smoke)) {
            const Frame& root = balloon.pack->root();
            made->setPlace(root.place());  // half a unit behind the middle, times 0
            made->setSpeed(root.speed());
            made->activate();
        }
}

void ThornHandler::end(Pack& burst) {  // 0x86c60
    if (!burst.active) return;
    const Shared& s = of(*this);
    world.space->softBodies().bendAsData(*burst.root().body);
    if (const auto* one = dynamic_cast<const Resource*>(s.bursts.get())) world.hear(*this, {&one->data, burst.root().place().position, {}});
    burst.returnDelay = 1.0f;
    if (burst.notes.find<Punctured>()) burst.notes.get<Punctured>().on = false;  // the original takes the note away
    burst.setDamage(5, nullptr, pack()->find("dwKillCommentary", false), s.crystals ? 10 : 12);
}

void ThornHandler::state(StateHash& h) const {
    Func::state(h);
    for (const Balloon& b : balloons) h.add(b.pack), h.add(b.until), h.add(b.hole), h.add(b.about), h.add(b.seenAlong);
}

RERUN_FUNC(dp_thornHandler, Shared, ThornHandler);

}  // namespace rerun::world

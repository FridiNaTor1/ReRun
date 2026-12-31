// What only this car has: the pieces that it falls to, its own weapon, its fire
#include <cmath>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/custom_car.h"
#include "funcs/marks.h"
#include "funcs/match_parts.h"
#include "funcs/planner.h"
#include "funcs/pull.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/events.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::funcs {

void CustomCarShared::load(world::Fields& f) {
    f("m1_CarChunkBatch", pieces), f("m1_CarChipBatch", chips), f("m1_CarExplodePid", flash), f("m1_CarExplodeSound", bang);
    f("smokeTrailPid", trail), f("smokePid0", puff), f("smokePid1", otherPuff), f("m1_CarCinder", fire), f("m1_IconTexture", icon);
    f("m1_SpecialWeapon", weapon), f("m1_ToonRunner", runner), f("m1_CarColour", colour), f("m1_FrontShoulderWidth", shoulders), f("isBoss", boss);
}

namespace {

using physics::f32;
using physics::V3;

constexpr int kTrails = 6;                 // 0x97817: smoke that flies off, on pieces or alone
constexpr float kSpeedLeft = 0.0416666679f;  // 0x27b1c4: a piece gets a part of the car's speed, then four times and more of all

template <typename Each>
void eachBatch(const world::MessageList& list, const Each& each) {
    for (const auto& message : list)
        if (const auto* spawn = dynamic_cast<const world::Spawn*>(message.get())) each(*spawn);
}

class Custom final : public CustomCar, public world::CarParts {
public:
    using CustomCar::CustomCar;
    using CustomCar::crushed;

    std::string ownWeapon() const override { return data().weapon; }
    std::vector<std::string> pieceBatches() const override { return batches(data().pieces); }
    void chips(std::vector<std::string>& out) const override {
        for (std::string& name : batches(data().chips)) out.push_back(std::move(name));
    }
    std::vector<world::Ref<world::Pack>> pieces() const override {
        std::vector<world::Ref<world::Pack>> all;
        eachBatch(data().pieces, [&](const world::Spawn& spawn) {
            if (world::Ref<world::Pack> one = world.makeBatch(spawn.batch)) all.push_back(std::move(one));
        });
        return all;
    }

    void packActive(bool active) override {  // 0x97440
        if (!active) return;
        if (Planner* planner = plannerOf(*pack())) planner->boss = data().boss && !pack()->player;
    }

    void burn() override {
        world::Pack& root = *pack()->rootPack();
        if (world::marked<world::IsBurning>(root.notes)) return;
        const world::Ref<world::Pack> fire = world.makeBatch(data().fire);
        if (!fire) return;
        fire->setPlace(root.root().place());
        fire->attachLater(root.root(), {});
        root.notes.get<world::IsBurning>().on = true;
    }

    void crushed() override {
        const CustomCarShared& s = data();
        world::Pack& car = *pack();
        const physics::Pose place = car.root().place();
        const V3& p = place.position;
        if (car.active) world.raise({0x13, nullptr, &car.root(), {place, {}, nullptr, nullptr}, 0});  // 0x97310
        const V3 speed = car.root().speed().linear;
        if (const auto* sound = dynamic_cast<const world::Resource*>(s.bang.get())) world.hear(*this, {&sound->data, p, speed});
        if (const world::Ref<world::Pack> flash = world.makeBatch(s.flash)) {
            flash->setPlace(place);
            flash->activate();
        }
        const auto* shrunk = car.notes.find<IsShrunk>();
        const bool small = shrunk && shrunk->on;
        if (!small)
            if (const world::Ref<world::Pack> puff = world.makeBatch(s.puff)) {
                puff->setPlace({p, {}});
                puff->sendSpawned(&car.root(), nullptr);
                puff->activate();
            }
        const double part = kSpeedLeft;
        const V3 carried{speed.x * part, speed.y * part, speed.z * part};
        int trails = kTrails, number = 0;
        const int fewer = static_cast<int>(s.pieces.size()) - 3;
        eachBatch(s.pieces, [&](const world::Spawn& spawn) {
            if (small && number++ < fewer) return;
            if (!small) number++;
            if (const world::Ref<world::Pack> piece = world.makeBatch(spawn.batch)) throwPiece(*piece, multiply(place, spawn.place), p, carried, small, trails);
        });
        if (!small) throwSmoke(p, carried, trails);
    }

private:
    const CustomCarShared& data() const { return static_cast<const CustomCarShared&>(*shared); }

    static std::vector<std::string> batches(const world::MessageList& list) {
        std::vector<std::string> all;
        eachBatch(list, [&](const world::Spawn& spawn) { all.push_back(spawn.batch); });
        return all;
    }

    // 0 to 1/4 more than one
    double more() { return world.random.next() * static_cast<double>(7.62962747e-06f) + 1.0; }  // 0x27b43c

    void throwPiece(world::Pack& piece, physics::Pose at, const V3& from, const V3& carried, bool small, int& trails) {
        V3 way{static_cast<double>(at.position.x) - from.x, static_cast<double>(at.position.y) - from.y, static_cast<double>(at.position.z) - from.z};
        normalize(way);
        way = {static_cast<double>(way.x) + carried.x, static_cast<double>(way.y) + carried.y, way.z + 1.0 + carried.z};
        const double fast = more() * 4.0;
        const V3 speed = way * fast;
        piece.setSpeed({speed, cross({0, 0, 1}, speed)});
        const V3 step = speed * static_cast<double>(world.stepLength());
        at.position = {speed.x * static_cast<double>(world.stepLength()) + at.position.x, speed.y * static_cast<double>(world.stepLength()) + at.position.y, static_cast<double>(step.z) + at.position.z};
        piece.setPlace(at);
        if (!small && trails > 0 && (world.random.next() & 3) == 0) {
            const V3& half = boxOf(piece.root()).half;
            float most = half.z.value();
            if (most < half.y.value()) most = half.y.value();
            if (most < half.x.value()) most = half.x.value();
            const f32 least = static_cast<double>(most) * 0.625;
            // The original asks for z twice and never for y
            if (most <= 0.375f && !(half.x < least) && !(half.z < least)) {
                trails--;
                if (const world::Ref<world::Pack> trail = world.makeBatch(data().trail)) trail->attachLater(piece.root(), {});
            }
        }
        piece.activate();
        if (!small) return;
        physics::SoftBody& body = world.space->softBodies().force(*piece.root().body);
        swing(body, 0.1f, 0.5f, 8);
        body.scale({0.25, 0.25, 0.25});
        pullToSize(world, body, {0.25, 0.25, 0.25}, 64, 1, 8);
        piece.standAside(true);
    }

    // Upwards, and less towards the camera than to its sides
    void throwSmoke(const V3& from, const V3& carried, int count) {
        const f32 ahead = 2.0 * world.stepLength();
        const world::Camera* camera = world::nearestCamera(world, from);
        const V3 eye = camera ? camera->place.position : V3{};  // 0x12b600
        f32 x = static_cast<double>(eye.x) - from.x, y = static_cast<double>(eye.y) - from.y;
        const double length = y * y + x * x;
        if (length <= 0) {
            x = 0, y = 1;
        } else {
            const double by = 1.0 / std::sqrt(length);
            x = x * by, y = y * by;
        }
        for (int i = 0; i < count; i++) {
            const world::Ref<world::Pack> trail = world.makeBatch(data().trail);
            if (!trail) return;
            V3 turning;
            turning.x = aside(world.random) * 12.0;
            turning.y = aside(world.random) * 12.0;
            turning.z = aside(world.random) * 12.0;
            const double sideX = aside(world.random) * 7.0 + carried.x * 4.0, sideY = aside(world.random) * 7.0 + carried.y * 4.0;
            const f32 up = more() * 8.0 + carried.z * 4.0;
            const double towards = (sideY * y + sideX * x) * 0.5;
            const f32 offY = y * towards;
            const V3 speed{sideX - x * towards, sideY - offY, up};
            const V3 way{speed.x * ahead, speed.y * ahead, speed.z * ahead};
            trail->setPlace({{speed.x * ahead + from.x, static_cast<double>(way.y) + from.y, static_cast<double>(way.z) + from.z}, {}});
            trail->setSpeed({speed, turning});
            trail->activate();
        }
    }
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_CustomCar, rerun::funcs::CustomCarShared, rerun::funcs::Custom);
}

#include "funcs/cinder.h"

#include <cmath>

#include "funcs/arena.h"
#include "funcs/chance.h"
#include "funcs/fire_ball.h"
#include "funcs/marks.h"
#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "funcs/sprite.h"
#include "funcs/weapon.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

struct CinderShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    std::string ash;                             // +34
    float burnSpeed = 0;                         // +3c
    world::Ref<world::Object> burnt, ashes;      // +40, +48: textures
    float ashSpeed = 0;                          // +50: nothing reads it
    world::MessageList startBurn, stopBurn, startAsh, stopAsh;  // +54, +5c, +64, +6c; the last is never sent
    void load(world::Fields& f) override {
        f("m1_AshParticle", ash), f("m1_BurnSpeed", burnSpeed);
        f("m1_CinderBurnTexture", burnt), f("m1_CinderAshTexture", ashes), f("m1_AshSpeed", ashSpeed);
        f("m1_startBurnMsgs", startBurn), f("m1_stopBurnMsgs", stopBurn);
        f("m1_startAshMsgs", startAsh), f("m1_stopAshMsgs", stopAsh);
    }
};

CinderShared& dataOf(const Cinder& cinder) { return static_cast<CinderShared&>(*cinder.shared); }
double part(const V3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

void stop(Fire* fire, const world::World& world) {
    if (fire && world.time() < fire->ends) fire->ends = world.time();
}
Fire* fireOf(const world::Pack& pack) { return dynamic_cast<Fire*>(pack.find("dwFireBallHack", false)); }

constexpr double kAshSpeed = 6;  // 0x27c284

}  // namespace

void ignite(world::Pack& victim, const world::Pack& cinder, world::Pack* by, world::Object* weapon, const V3& at, bool asPart, int points) {
    const bool canBurn = world::marked<world::CanBurn>(victim.notes);
    if (victim.isRoot() ? victim.kind() != 6 && !canBurn : !canBurn || !world::marked<world::IsBurning>(victim.rootPack()->notes)) return;
    if (world::marked<world::IsBurning>(victim.notes)) return;
    const world::Ref<world::Pack> made = victim.world.makeBatch(cinder.shared->name());
    if (!made) return;
    made->setPlace(victim.root().place());
    made->attachLater(victim.root(), {at, {}});
    victim.notes.get<world::IsBurning>().on = true;
    auto* func = dynamic_cast<Cinder*>(made->find("dp_cinder", false));
    if (!func) return;
    if (by) func->by = by, func->weapon = weapon, func->points = points;
    if (asPart) func->asPart = true;
}

void putOut(world::Pack& burner) {
    std::vector<world::Pack*> all;
    burner.allPacks(all);
    for (const world::Pack* one : all)
        if (one->kind() == 5 && one->shared->hold == 3)
            if (auto* cinder = dynamic_cast<Cinder*>(one->find("dp_cinder", false))) cinder->putOut = true;
}

double Cinder::edge() const { return part(box_.half, axis_); }

void Cinder::packActive(bool active) {
    if (active) return begin();
    end();
    by = nullptr, weapon = nullptr, burner_ = nullptr;
}

void Cinder::begin() {
    world::Pack* const holder = pack()->holder();
    if (ready_ || !holder) return;
    ready_ = true, over_ = false;
    burner_ = holder;
    box_ = boxAtRest(*burner_);
    box_.half = {box_.half.x * 0.875, box_.half.y * 0.875, box_.half.z * 0.875};
    const V3& half = box_.half;
    axis_ = half.x < half.y || half.x < half.z ? (half.z < half.y ? 1 : 2) : 0;
    normal_ = {axis_ == 0 ? 1.0 : 0.0, axis_ == 1 ? 1.0 : 0.0, axis_ == 2 ? 1.0 : 0.0};
    was_ = way_ = edge();
    const V3 from = pointBack(burner_->root().place(), worldPoint());
    if (from.z * normal_.z + from.y * normal_.y + from.x * normal_.x < 0) normal_ = -normal_;
    if (!asPart)
        if (Fire* fire = fireOf(*pack())) world::sendSwitch(*fire, 1);
    if (burner_->isRoot() && !asPart) {
        burner_->notes.get<world::IsBurning>().on = true;
        burner_->notes.get<world::CannotPickUpFlags>().on = true;
        if (heard_) listenTo(*heard_, false);
        heard_ = burner_;
        listenTo(*heard_, true);
        uint32_t& cues = burner_->notes.get<world::DriverCues>().bits;
        cues = (cues & ~world::DriverCues::kFellBack) | 2u << world::DriverCues::kFellBackShift | world::DriverCues::kHelpless | world::DriverCues::kThreatened;
    }
    tell(dataOf(*this).startBurn);
}

// The place that the messages get is its pack's
void Cinder::tell(world::MessageList& list) {
    const world::Delivery from{pack()->root().place(), pack()->root().speed(), nullptr, nullptr};
    world.send(list, this, frame.get(), &from);
}

void Cinder::end() {
    if (!ready_ || over_) return;
    over_ = true;
    if (asPart && !putOut) crumble();
    burner_->notes.remove<world::LaserHits>();
    burner_->notes.remove<world::IsBurning>();
    burner_->notes.remove<world::CannotPickUpFlags>();
    if (heard_) listenTo(*heard_, false), heard_ = nullptr;
    if (asPart || putOut || !burner_->active) return;
    world::Object* with = weapon.get();
    for (size_t i = 0; !with && i < pack()->funcs.size(); i++) with = dynamic_cast<Weapon*>(pack()->funcs[i].get());
    burner_->setDamage(5, by.get(), with, points);
}

void Cinder::finish() {
    end();
    pack()->detachLater(true);
}

void Cinder::step() {
    if (!ready_ || over_) return;
    was_ = way_;
    if (!burner_ || !burner_->active) return end();
    if ((world.ticks() & 63) == 0 && !putOut)
        if (auto* flags = dynamic_cast<world::FlagCarrier*>(burner_->find("rh_flagHandler", false))) flags->loseFlag(nullptr, true);
    if (burning_) {
        const double way = world.stepLength() * static_cast<double>(dataOf(*this).burnSpeed);
        if (putOut) {
            way_ = way + way + way_;
            stop(fireOf(*pack()), world);
        } else {
            way_ = way_ - way;
            spread();
            if (-edge() < way_ && !asPart && burner_->active) {  // 0x8fe30: the fire stays on the plane
                V3& place = pack()->body->place.position;
                place = box_.centre + normal_ * (way_ + 0.125);
                place.z = box_.half.z * 0.75 + place.z;
            }
        }
        if (!putOut) {
            if (edge() * -0.875 < way_) return;
            stop(fireOf(*pack()), world);
            burning_ = false;  // 0x905e0
            tell(dataOf(*this).stopBurn);
            tell(dataOf(*this).startAsh);
            return;
        }
    } else {
        if (asPart && !putOut) return;
        const double way = world.stepLength() * kAshSpeed;
        way_ = putOut ? way_ - (way + way) : way + way_;
        if ((world.ticks() & 7) == 0) puff();
        if (putOut) {
            if (-edge() < way_) return;
            return finish();
        }
    }
    if (way_ < edge()) return;
    finish();
}

void Cinder::spread() {
    for (size_t i = 0; i < burner_->children.size(); i++) {
        world::Pack& other = *burner_->children[i];
        if (world::marked<world::IsBurning>(other.notes) || (other.kind() != 9 && other.kind() != 10)) continue;
        const V3 at = pointBack(burner_->root().place(), other.root().place().position);
        const double past = (at.x - box_.centre.x) * normal_.x + normal_.z * (at.z - box_.centre.z) + normal_.y * (at.y - box_.centre.y);
        if (!(0 < past - way_)) continue;
        other.notes.get<world::CanBurn>().on = true;
        ignite(other, *pack(), nullptr, nullptr, pointBack(other.root().place(), worldPoint()), true, 0);
    }
}

void Cinder::puff() {
    if (!world.onAScreen(*burner_)) return;
    const physics::Pose place = burner_->root().place();
    const V3 speed = burner_->root().speed().linear;
    const physics::Q4 turn = physics::along(rotate(place.turn, normal_));
    V3 at = point(place, box_.centre);
    const V3 across = axisX(turn);
    at = {across.x * way_ + at.x, across.y * way_ + at.y, static_cast<double>(f32(across.z * way_)) + at.z};
    std::array<Particle, 20> all;
    for (Particle& one : all) {
        V3 p;
        p.x = aside(world.random) * box_.half.x * 0.125;
        p.z = (aside(world.random) * 0.5 + 0.25) * box_.half.z;
        p.y = aside(world.random) * box_.half.y * 0.75;
        one = {rotate(turn, p), speed};
    }
    burst(world, dataOf(*this).ash, at, all);
}

void Cinder::crumble() {
    if (!world.onAScreen(*burner_)) return;
    tell(dataOf(*this).stopBurn);
    if (!asPart) return;
    const physics::Pose place = burner_->root().place();
    std::array<Particle, 20> all;
    for (Particle& one : all) {
        const V3 p = rotate(place.turn, aside(world.random, {}, box_.half));
        one = {p, p};
    }
    burst(world, dataOf(*this).ash, point(place, box_.centre), all);
}

physics::Answer Cinder::contact(const physics::Contact& contact) {
    const world::Delivery there = deliveryOf(contact);
    world::Pack& other = *there.from->pack->rootPack();
    if (!other.driven && !world::marked<world::CanBurn>(other.notes)) return physics::Answer::Go;
    const world::Pack* holder = pack()->holder();
    if (!burning_ || by.get() == &other || !holder) return physics::Answer::Go;
    // Fire on a detached laser wreck is visual. It cannot start a second, unscored kill.
    if (world.setup.rules.overdrive() && holder->shared->name() == "dwslicedcar0") return physics::Answer::Go;
    const V3 at = pointBack(holder->root().place(), there.place.position);
    const double off = (box_.centre.x - at.x) * normal_.x + normal_.z * (box_.centre.z - at.z) + normal_.y * (box_.centre.y - at.y) + way_;
    if (std::abs(off) < 0.125)
        ignite(other, *pack(), pack()->rootPack(), nullptr, pointBack(other.root().place(), there.place.position), false, points);
    return physics::Answer::Go;
}

void Cinder::show(world::Picture& picture) const {
    if (!ready_ || over_ || !burner_) return;
    const CinderShared& s = dataOf(*this);
    const auto* texture = dynamic_cast<const world::Resource*>((burning_ ? s.burnt : s.ashes).get());
    picture.burns.push_back({burner_->id, texture ? &texture->data : nullptr, box_.centre, normal_, static_cast<float>(was_), static_cast<float>(way_), !burning_});
}

void Cinder::drop() {
    by = nullptr, weapon = nullptr, burner_ = nullptr, heard_ = nullptr;
    Func::drop();
}

void Cinder::state(world::StateHash& h) const {
    Func::state(h);
    h.add(ready_), h.add(over_), h.add(asPart), h.add(burning_), h.add(putOut);
    h.add(axis_), h.add(burner_), h.add(by), h.add(weapon), h.add(heard_), h.add(points);
    h.add(box_.centre), h.add(box_.half), h.add(normal_), h.add(way_);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_cinder, rerun::funcs::CinderShared, rerun::funcs::Cinder);
}

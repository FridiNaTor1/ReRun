// A shelf with a weapon: it jumps up when the last taker is wrecked or far away, and hangs itself on the car that drives through.
// The later versions' running target has one too: who catches it gets health and the car's own weapon (PS2 0x20e7b0, 0x20f280)
#include <algorithm>
#include <array>
#include <optional>

#include "data/disc.h"
#include "data/weapon_signs.h"
#include "funcs/car.h"
#include "funcs/dance.h"
#include "world/camera.h"
#include "funcs/marks.h"
#include "funcs/match_parts.h"
#include "funcs/mount.h"
#include "funcs/moves.h"
#include "funcs/shelf.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/match_shelves.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::funcs {
namespace {

using physics::V3;

constexpr size_t kPersonal = 23;   // the car's own one
constexpr size_t kHealth = 0x100;  // no weapon (HD 0x37adb4)
constexpr std::array kNames = {
    "l1_00_MortarPid",       "l1_01_UnusedPid",      "l1_02_AxePid",           "l1_03_BaseballBatPid",          "l1_04_GrenadePid",         "l1_05_BoxingGlovesPid",
    "l1_06_BroadsidePid",    "l1_07_ChainGunPid",    "l1_08_ChainSawPid",      "l1_09_ClusterBombsPid",         "l1_10_CrossbowWithDynamitePid", "l1_11_WoodchipperPid",
    "l1_12_FlagVacuumPid",   "l1_13_UnusedPid",      "l1_14_FreezeRayPid",     "l1_15_HammerPid",               "l1_16_HarpoonPid",         "l1_17_HelicopterBladesPid",
    "l1_18_UnusedPid",       "l1_19_ButcherBladesPid", "l1_20_UnusedPid",      "l1_21_BuzzSawPid",              "l1_22_NuclearMinePid",     "l1_23_PersonalWeaponPid",
    "l1_24_PortableHolePid", "l1_25_RocketBoosterPid", "l1_26_SeekingMissilePid", "l1_27_ShrinkRayPid",         "l1_28_TommyGunPid",        "l1_29_SpringPid",
    "l1_30_UnusedPid",       "l1_31_LaserPid"};

// HD 37ad30–37adac. A weapon waits for a distance over 32, health
// for over 64. Round each sum to float as on HD.
bool inReach(const V3& at, const V3& there, bool health, bool overdrive, double part) {
    if (overdrive) {
        const float x = there.x.value() - at.x.value(), y = there.y.value() - at.y.value(), z = there.z.value() - at.z.value();
        const physics::f32 xy = static_cast<double>(x) * x + y * y;
        const physics::f32 distance = static_cast<double>(z) * z + xy;
        return distance <= (health ? 4096.0 : 1024.0) * part * part;
    }
    const double x = static_cast<double>(there.x) - at.x, y = static_cast<double>(there.y) - at.y, z = static_cast<double>(there.z) - at.z;
    return z * z + y * y + x * x <= 625.0 * part * part;
}

struct ShelfShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    std::vector<std::string> weapons;  // +34, by number; "" for those that do not exist
    std::vector<uint32_t> ring;        // PS2 37c2f0, one rotation for the arena
    world::Ref<ShelfShared> catalogue;  // +13c on later shelves, names on the shared screen pack
    int32_t health = 0;                // HD +138: the shelves with health of the later versions' arenas; how many hundredths of a life

    void load(world::Fields& f) override {
        if (world.setup.rules.overdrive()) drawsInWorld = true;  // Xbox has no callback for a visible sign
        for (const char* field : kNames) f(field, weapons.emplace_back());
        if (f.has("healthPoints")) f("healthPoints", health);
        // The Xbox files leave the later versions' numbers empty. They have their weapon when it is there and the rules are the later ones; who does not want it takes its number
        // off the list as with every other weapon
        if (world.setup.rules.overdrive())
            for (const LaterWeapon& later : kLaterWeapons)
                if (weapons[later.number].empty() && world.data().hasBatch(later.batch)) weapons[later.number] = later.batch;
    }

    // PS2 20ec80. The level's shelves still have their own health
    // and display fields. Only the batch names come from dw_pil.
    void bind() {
        if (catalogue || !world.level) return;
        for (const auto& p : world.level->packs) {
            if (p->kind() != 7) continue;
            const auto* f = p->find("rh_unlockedWeaponSpawn", false);
            if (f && f->shared.get() != this) catalogue = static_cast<ShelfShared*>(f->shared.get());
        }
    }

    ShelfShared& choices() { return catalogue ? *catalogue : *this; }

    // 0x77150. The original shuffles when it loads the arena (0x77f90), with whatever its random numbers are then. Here the match's seed decides, and
    // the match's own numbers stay as they are
    uint32_t next() {
        if (ring.empty()) ring = world.shelfOrder;
        if (ring.empty()) {
            for (uint32_t i = 0; i < weapons.size(); i++) ring.push_back(i);
            world::Random random;
            random.set(world.setup.seed);
            for (int times = 0; times < 3; times++)
                for (uint32_t& one : ring) std::swap(one, ring[random.next() % ring.size()]);
        }
        std::rotate(ring.begin(), ring.begin() + 1, ring.end());
        return ring.back();
    }
};

class Shelf final : public world::Func {
public:
    using Func::Func;

    void load(world::Fields& f) override {
        f("isPersonal", personal_);
        if (f.has("forceWeapon")) f("forceWeapon", forced_);
        if (forced_ != UINT8_MAX && forced_ >= kNames.size()) throw FormatError("invalid fixed shelf weapon");
    }
    void personal(bool on) { personal_ = on; }
    bool personal() const { return personal_; }
    void drop() override {
        taker_ = nullptr;
        Func::drop();
    }
    void state(world::StateHash& h) const override {
        Func::state(h);
        if (world.setup.rules.overdrive()) h.add(lastWanted_);
        h.add(taker_), h.add(offer_ ? static_cast<int32_t>(*offer_) : -1);
        for (const uint32_t one : lists().choices().ring) h.add(one);
    }

    void runs(bool on) override {  // 0x77850
        if (!on) taker_ = nullptr;
        else if (isShelf()) {
            if (pack()->shared->data.layout != pita::Layout::Xbox) lists().bind();
            empty();
        } else offer_ = kPersonal;
    }

    void step() override {  // 0x77680
        if (!isShelf()) return;
        if (world.setup.rules.overdrive()) {
            if (world.stepCount() - lastWanted_ < 4) dance(*frame);
            else pack()->setSignal(1, 0.5f);
            if (offer_ == kHealth) pack()->setSignal(1, 3);
        }
        if ((world.ticks() & 7) || offer_) return;
        if (taker_) {
            if (!taker_->active) taker_ = nullptr;
            else if (inReach(worldPoint(), taker_->root().place().position, lists().health != 0, world.setup.rules.overdrive(), world.standsWait)) return;
        }
        if (lists().health && !world.setup.rules.overdrive()) return;
        offer_ = lists().health ? kHealth : personal_ && allowed(kPersonal) ? kPersonal : another();
        if (!offer_) return world::sendSwitch(*this, 0);
        world::Pack& own = *pack();
        world.space->fade(*own.body, false);
        own.hidden = false;
        // The old shelf is upright along local Z and has only four control points.
        auto& bodies = world.space->softBodies();
        auto& soft = world.setup.rules.overdrive() && own.shared->data.layout == pita::Layout::Xbox
                         ? bodies.change(*frame->body, {2, physics::SoftForm::Curved})
                         : bodies.force(*frame->body);
        // Changing the bend discards the collision shapes. A fixed shelf never
        // takes a physics step to rebuild them, so settle it in place now.
        if (!own.body->solidsMade) world.space->setPlace(*own.body, own.root().place(), false);
        if (soft.priority <= 2) {
            soft.priority = 2;
            soft.setSpring(6.0, 0.0);
        }
        // PS2 0x20e420. The later shelf starts at its foot and grows along local X.
        if (world.setup.rules.overdrive() && own.shared->data.layout != pita::Layout::Xbox) soft.scale({0.0625, 0.5, 0.5}, {});
        else soft.scale({0.5, 0.5, 0.0625}, {0, 0, static_cast<double>(soft.shape->centre.z) - soft.shape->half.z});
        world.raise({0x1a, &own, frame.get(), {frame->place(), {}}});
    }

    physics::Answer contact(const physics::Contact& c) override {  // 0x77b00
        if (!offer_) return physics::Answer::Go;
        if (c.otherShape->byte(0x0f) & 0x10) return physics::Answer::Ignore;
        const world::Delivery there = deliveryOf(c);
        world::Pack& car = *there.from->pack->rootPack();
        if (car.kind() != 6) return physics::Answer::Go;
        if (const auto* cannot = car.notes.find<world::CannotPickUp>(); cannot && cannot->on) return physics::Answer::Go;
        if (const auto* flat = car.notes.find<world::IsFlattened>(); flat && flat->on) return physics::Answer::Go;
        uint32_t& cues = car.notes.get<world::DriverCues>().bits;
        cues = (cues & ~world::DriverCues::kPleased) | 1u << world::DriverCues::kPleasedShift | world::DriverCues::kTook;
        if (lists().health && world.setup.rules.overdrive()) {  // HD 0x37a650. By the original's rules the running target has only the weapon: life grows by itself
            if (Car* takes = carOf(car)) takes->heal(lists().health / 100.0);
            // HD 0x37a6e8 checks the player bit on the car after granting its shield and charge.
            if (car.player) world.raise({0x28, &car, nullptr, {car.root().place(), car.root().speed()}});
        }
        if (*offer_ == kHealth) {
            take(car, there);
            return physics::Answer::Stop;
        }

        std::string batch;
        if (*offer_ != kPersonal) batch = lists().choices().weapons[*offer_];
        else if (const auto* custom = dynamic_cast<const CustomCar*>(car.find("dp_CustomCar", false))) batch = custom->ownWeapon();
        if (batch.empty()) return physics::Answer::Go;
        const world::Ref<world::Pack> weapon = world.makeBatch(batch);
        if (!weapon) return physics::Answer::Go;
        Mount* mount = findMount(car, *weapon);
        if (!mount) return physics::Answer::Go;
        mount->hang(*weapon);
        if (isShelf()) take(car, there);
        else caught(car);
        return physics::Answer::Stop;
    }

    void show(world::Picture& picture) const override {  // 0x779f0, 0x778b0: numbers without a weapon have no picture
        if (!isShelf() || !offer_ || *offer_ == kHealth) return;
        // The sign sheet is a property of the artwork, even under Xbox rules.
        if (laterSigns(world.data(), pack()->shared->data).part) {
            picture.packs.back().picture = static_cast<uint32_t>(*offer_);
            return;
        }
        uint32_t number = 0;
        for (size_t i = 0; i < *offer_; i++) number += i == kPersonal || !lists().choices().weapons[i].empty();
        picture.packs.back().picture = number;
    }

    uint16_t offer() const { return static_cast<uint16_t>(offer_.value_or(UINT16_MAX)); }
    void showOffer(uint16_t number) {
        if (number == offer()) return;
        if (number == UINT16_MAX) {
            offer_.reset();
            empty();
        } else if (number == kHealth || (number < kNames.size() &&
                   (number == kPersonal || !lists().choices().weapons[number].empty()))) {
            taker_ = nullptr;
            offer_ = number;
            world.space->fade(*pack()->body, false);
            pack()->hidden = false;
        }
    }

private:
    ShelfShared& lists() const { return static_cast<ShelfShared&>(*shared); }

    bool allowed(size_t weapon) const { return !world.setup.rules.weaponsOff.has(weapon) && !world.lockedWeapons.has(weapon); }        // 0x773a0: the arena has opened its own
    std::optional<size_t> another() {                                                                                                 // 0x774f0
        // HD 37ae00, 37a2ec. A fixed offer and the personal draw
        // both leave the next regular weapon in place.
        if (world.setup.rules.overdrive()) {
            if (forced_ != UINT8_MAX) return forced_;
            if (allowed(kPersonal) && world.random.below(8) == 0) return kPersonal;
        }
        ShelfShared& all = lists().choices();
        for (size_t tries = 0; tries < all.weapons.size(); tries++)
            if (const uint32_t one = all.next(); allowed(one) && !all.weapons[one].empty()) return one;
        return allowed(kPersonal) ? std::optional(kPersonal) : std::nullopt;
    }
    void take(world::Pack& car, const world::Delivery& there) {
        taker_ = &car;
        world.ending++;  // PS2 0x20f280
        world.send(pack()->shared->whenDestroyed, this, frame.get(), &there);
        world.ending--;
        empty();
        offer_.reset();
    }
    void caught(world::Pack& car) {  // PS2 0x181f10
        taker_ = &car;
        pack()->burst();
    }
    // 0x20e330, 0x20e420. The original stamps the last draw for a driver who can use it.
    // Use the simulation cameras once a step, even when the picture is skipped.
    void drawn() override {
        if (!world.setup.rules.overdrive() || !isShelf() || !offer_) return;
        for (const auto& camera : world.cameras) {
            auto* car = camera->watched.get();
            if (!car || !camera->sees(frame->place().position, pack()->shared->seenWithin, world.cameraNearness())) continue;
            if (lists().health) {
                if (car->life >= 1) continue;
            } else if (std::ranges::any_of(car->children, [](const auto& child) { return child->kind() == 9; })) continue;
            lastWanted_ = world.stepCount();
            break;
        }
    }

    uint32_t lastWanted_ = 0;  // +20
    bool isShelf() const { return pack()->kind() == 8; }
    void empty() {
        world.space->fade(*pack()->body, true);
        pack()->hidden = true;
    }

    bool personal_ = false;          // +14
    uint8_t forced_ = UINT8_MAX;    // +15
    world::Ref<world::Pack> taker_;  // +18
    std::optional<size_t> offer_;    // +1c
};

}  // namespace

uint16_t offerOn(const world::Pack& pack) {
    for (const auto& func : pack.funcs)
        if (auto* shelf = dynamic_cast<Shelf*>(func.get())) return shelf->offer();
    return UINT16_MAX;
}

void setOffer(world::Pack& pack, uint16_t offer) {
    for (const auto& func : pack.funcs)
        if (auto* shelf = dynamic_cast<Shelf*>(func.get())) shelf->showOffer(offer);
}

void equip(world::Pack& car, uint8_t number) {
    auto& game = car.world;
    if (number >= kNames.size() || game.setup.rules.weaponsOff.has(number)) return;
    for (const auto& pack : game.level->packs)
        for (const auto& func : pack->funcs) {
            auto* lists = dynamic_cast<ShelfShared*>(func->shared.get());
            if (!lists) continue;
            std::string batch = lists->choices().weapons[number];
            if (number == kPersonal)
                if (const auto* custom = dynamic_cast<const CustomCar*>(car.find("dp_CustomCar", false))) batch = custom->ownWeapon();
            if (batch.empty()) continue;
            if (const auto weapon = game.makeBatch(batch))
                if (Mount* mount = findMount(car, *weapon)) mount->hang(*weapon);
            return;
        }
}

}  // namespace rerun::funcs

namespace rerun::world {
void setPersonalShelf(Pack& pack, bool personal) {
    if (auto* shelf = as<funcs::Shelf>(pack.find("rh_unlockedWeaponSpawn", false))) shelf->personal(personal);
}

bool personalShelf(const Pack& pack) {
    const auto* shelf = as<funcs::Shelf>(pack.find("rh_unlockedWeaponSpawn", false));
    return shelf && shelf->personal();
}

RERUN_FUNC(rh_unlockedWeaponSpawn, rerun::funcs::ShelfShared, rerun::funcs::Shelf);
}

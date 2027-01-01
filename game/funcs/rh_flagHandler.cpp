// The flags on a car (0x80220): one to four, shown by a pack of its own for each number, and lost when it is hurt.
// In Overdrive (PS2 0x1f7de0) they are worth points as soon as they are brought in. In 52 Pickup the same function keeps the car's cents
#include <algorithm>
#include <array>

#include "funcs/coins.h"
#include "funcs/match_parts.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"

namespace rerun::world {
namespace {

constexpr int kMost = 4;

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    std::array<std::string, 8> shown;  // +34: for 1 to 8 flags; there are never more than four
    void load(Fields& f) override {
        constexpr std::array kNames = {"flag_pid_1", "flag_pid_2", "flag_pid_3", "flag_pid_4", "flag_pid_5", "flag_pid_6", "flag_pid_7", "flag_pid_8"};
        for (size_t i = 0; i < kNames.size(); i++) f(kNames[i], shown[i]);
    }
};

struct FlagHandler : Func, FlagCarrier {
    using Func::Func;
    int32_t flags = 0;       // +14
    Weak<Pack> shown;        // +18
    Weak<Func> controller;   // +1c

    FlagSpawner* spawner() const { return dynamic_cast<FlagSpawner*>(controller.get()); }

    int32_t purse = 0;       // PS2 +20: 52 Pickup

    int flagsCarried() const override { return flags; }
    int cents() const override { return purse; }
    void takeCents(int value) override {
        purse += value;
        coins::count(world, *pack()->rootPack(), purse);
    }
    // PS2 0x1f81e0: as many cents as the hit is worth smacks, all with the car
    void loseCents(int value) {
        value = std::min<int>(value, purse);
        if (value <= 0) return;
        FlagSpawner* const from = spawner();
        if (!from) return;
        takeCents(-value);
        from->throwCoins(value, *pack()->rootPack(), worldPoint());
    }
    void takeFlag() override { set(flags + 1); }
    void haveFlags(int count) override {
        if (count != flags) set(std::clamp(count, 0, kMost));
    }
    Pack* loseFlag(FlagCarrier* to, bool thrown) override {  // 0x7fdd0
        if (flags <= 0) return nullptr;
        set(flags - 1);
        if (to) {
            to->takeFlag();
            return nullptr;
        }
        FlagSpawner* const from = spawner();
        if (!from) return nullptr;
        const physics::Pose place = worldPlace();
        return thrown ? from->throwAround(1, place) : from->spawn(1, &place);
    }

    void set(int32_t now) {  // 0x800e0
        const int32_t before = flags;
        flags = now;
        FlagSpawner* const from = spawner();
        const bool overdrive = world.setup.rules.overdrive();
        if (flags > kMost) {
            if (from && !overdrive) from->spawn(flags - kMost);
            flags = kMost;
        }
        match::Standing* const standing = world.setup.flags() ? world.standingOf(*pack()->rootPack()) : nullptr;
        if (standing && !overdrive) standing->score = flags;
        if (shown) {
            const Ref<Pack> old = shown.get();
            old->detachLater(false);
            old->deactivate();
        }
        shown = {};
        const auto wouldWin = [&](int count) { return standing && standing->score + pointsForFlags(count) >= world.setup.rules.goal(pita::GameMode::Flags); };  // PS2 0x1fe0a0
        if (overdrive && now < before && wouldWin(before)) {
            if (delivers) return;
            if (from) from->fourFlags(true);
        }
        if (flags < 1) return;  // without a word, also when they were four
        if (const Ref<Pack> next = world.makeBatch(static_cast<const Shared&>(*shared).shown[static_cast<size_t>(flags) - 1])) {
            next->attachLater(*frame, shared->place);
            shown = next.get();
        }
        if (!from) return;
        if (overdrive) {
            if (now > before && wouldWin(flags)) from->fourFlags(false);
            return;
        }
        if (flags >= kMost) from->fourFlags(false);
        else if (before >= kMost) from->fourFlags(true);
    }

    void scatter(int count) {
        Pack* const car = pack()->rootPack();
        physics::Pose place = worldPlace();
        if (!world.setup.rules.overdrive())
            if (const Camera* camera = world.cameraOf(car)) place = {worldPoint(), camera->place.turn};
        set(flags - count);
        if (FlagSpawner* const to = spawner()) to->throwAround(count, place, car);
    }

    void receive(const Message& message, const Delivery& delivery) override {  // 0x80400
        if (message.kind == MessageKind::Damage && world.setup.coins()) {
            if (static_cast<const Damage&>(message).newState == 5) loseCents(purse);
        } else if (message.kind == MessageKind::Damage && flags > 0) {
            const int32_t state = static_cast<const Damage&>(message).newState;
            if (state == 5) scatter(flags);  // PS2 0x1f8080, when the car leaves
            else if (state == 3 && !world.setup.rules.overdrive()) scatter(1);
        } else if (message.kind == MessageKind::Spawned) {
            flags = 0;
            delivers = false;
            if (!controller) world.after(0, {[](World&, Object* self, int) { static_cast<FlagHandler&>(*self).find(); }, this, 0});
        }
        Func::receive(message, delivery);
    }
    void find() {  // 0x802e0
        controller = findInWorld(world, "rh_flagSpawnController");
        if (!controller) sendSwitch(*this, 0);
    }

    void show(Picture& picture) const override {
        const uint32_t car = pack()->rootPack()->id;
        for (SeenCar& seen : picture.cars)
            if (seen.identity == car) seen.flags = static_cast<uint8_t>(flags);
    }
    void drop() override {
        shown = {}, controller = {};
        Func::drop();
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(flags), h.add(shown), h.add(controller);
        if (delivers) h.add(delivers);
        if (world.setup.coins()) h.add(purse);
    }
};

}  // namespace

// PS2 0x1f81e0 compares the two life bands once per message, even if
// several boundaries were crossed. A full player's bar is in band 3.
void flagHit(Pack& car, float before, int points) {
    if (car.world.setup.mode != pita::GameMode::Flags || !car.world.setup.rules.overdrive()) return;
    auto* handler = dynamic_cast<FlagHandler*>(car.find("rh_flagHandler", false));
    if (handler && handler->acts() && car.world.setup.coins()) return handler->loseCents(points);
    if (!handler || !handler->acts() || handler->flags == 0) return;
    const auto band = [&](float life) {
        return car.player ? std::min(3, static_cast<int>(life * 4)) : static_cast<int>(life * 8 + 0.5f);
    };
    if (band(car.life) < band(before)) handler->scatter(1);
}

// A hit by the original's rules, where many a one wrecks: then all of it goes with the car. What it leaves costs its smacks as in the later versions
void coinHit(Pack& car, int points) {
    if (auto* handler = dynamic_cast<FlagHandler*>(car.find("rh_flagHandler", false)); handler && handler->acts()) handler->loseCents(points);
}

// The Xbox saucer carries flags on the fourth frame. The sheep
// carries the same eight flag batches, with a different mount.
void ufoFlags(Pack& ufo, const Pack& sheep) {
    const auto* source = sheep.find("rh_flagHandler", false);
    if (!source || ufo.frames.size() != 4) throw FormatError("missing UFO flag mount");
    Ref<Shared> data = new Shared(ufo.world);
    data->made = source->shared->made;
    data->shown = static_cast<const Shared&>(*source->shared).shown;
    data->frame = 3;
    data->place.position.z = 2.75;
    Ref<FlagHandler> handler = new FlagHandler(ufo.world);
    handler->shared = data;
    handler->frame = ufo.frames[3].get();
    ufo.funcs.push_back(handler);
}

RERUN_FUNC(rh_flagHandler, Shared, FlagHandler);

}  // namespace rerun::world

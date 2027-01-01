// Flag Rally: how many flags there are and where they come from (0x70fa0). At the start some at places chosen by chance, one more every
// `flagIncrementFrequency` seconds, and those that cars lose. It never takes one away.
// In 52 Pickup it does the same with coins (funcs/coins.h).
// Overdrive (PS2 0x201960) keeps as many as there are at the start: each new one comes where neither cars nor flags are near
#include <algorithm>
#include <cmath>
#include <limits>

#include "funcs/car.h"
#include "funcs/coins.h"
#include "funcs/match_parts.h"
#include "funcs/walker.h"
#include "physics/number.h"
#include "world/behaviours.h"
#include "world/births.h"
#include "world/fields.h"
#include "world/picture.h"

namespace rerun::world {
namespace {

using physics::f32;

constexpr int kTries = 256;  // so often it looks for a free place, for all flags of one call together
constexpr float kLooksAgain = 4;  // seconds, Overdrive

// Coins are the later versions' under either rule set: the original has none
bool later(const World& world) { return world.setup.rules.overdrive() || world.setup.coins(); }

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string flag;                // +34
    Ref<Object> fourth, lostFourth;  // +3c, +44
    void load(Fields& f) override {
        f("l1_flagPid", flag);
        f("l1_warningSound", fourth);
        f("l1_lost4thFlagSound", lostFourth);
    }
};

struct FlagSpawnController : Func, FlagSpawner {
    using Func::Func;
    int32_t total = 0;               // +14; in 52 Pickup cents
    std::vector<Weak<Func>> places;  // +20

    Shared& data() const { return static_cast<Shared&>(*shared); }
    void load(Fields& f) override { f("l0_totalFlags", total); }

    void runs(bool on) override {  // 0x71810
        if (!on) {  // the places stay, and the search for them goes on
            flags.clear();
            world.forget(this, first);
            world.forget(this, more);
            world.forget(this, keep);
            return;
        }
        const match::Rules& rules = world.setup.rules;
        if (rules.flagsAtStart > 0) total = rules.flagsAtStart;
        world.after(0, {look, this, 0});
        if (later(world)) return;
        world.after(0.1f, {first, this, 0});
        if (rules.secondsPerFlag > 0) world.after(rules.secondsPerFlag, {more, this, 0});
    }
    void receive(const Message& message, const Delivery& delivery) override {  // 0x6ff70
        if (message.kind == MessageKind::SetSwitch && static_cast<const SetSwitch&>(message).value == 1 && world.setup.mode != pita::GameMode::Flags) return;
        Func::receive(message, delivery);
    }

    static void look(World& world, Object* object, int) {  // 0x70bb0
        auto& self = static_cast<FlagSpawnController&>(*object);
        for (const Ref<Pack>& pack : world.active)
            for (const Ref<Func>& func : pack->funcs)
                if (dynamic_cast<FlagPlace*>(func.get()) && func->acts()) self.places.emplace_back(func.get());
        if (self.places.empty()) return sendSwitch(self, 0);
        if (!later(world)) return;
        if (world.setup.coins()) {
            self.total = coins::kAtStart;
            coins::layOut(self, self, self.places);
        } else for (int i = 0; i < self.total; i++) self.bring(nullptr, {}, nullptr);
        world.after(kLooksAgain, {keep, object, 0});
    }
    // PS2 0x201560
    static void keep(World& world, Object* object, int) {
        auto& self = static_cast<FlagSpawnController&>(*object);
        if (world.setup.coins()) {
            if (!world.opening) self.total = std::min(self.total + coins::kMore, coins::kAtMost);
            coins::bringBack(self, self, self.places, self.total);
            world.after(kLooksAgain, {keep, object, 0});
            return;
        }
        std::erase_if(self.flags, [](const Weak<Pack>& flag) { return !flag || !flag->active; });
        int all = static_cast<int>(self.flags.size());
        for (const Ref<Pack>& pack : world.active)
            if (const auto* carrier = dynamic_cast<const FlagCarrier*>(pack->find("rh_flagHandler", false))) all += carrier->flagsCarried();
        if (all < self.total) self.bring(nullptr, {}, nullptr);
        world.after(kLooksAgain, {keep, object, 0});
    }
    // Where cars and loose flags are far; a car counts as if it was twice as far as a flag
    physics::Pose lonelyPlace() const {
        physics::Pose best;
        f32 most = 0;
        for (const Weak<Func>& place : places) {
            if (!place) continue;
            const physics::Pose here = place->worldPlace();
            float nearest = std::numeric_limits<float>::max();
            const auto near = [&](const Pack& pack) {
                const physics::V3 way = pack.root().place().position - here.position;
                const float x = way.x.value(), y = way.y.value(), z = way.z.value();
                const f32 xy = static_cast<double>(x) * x + y * y;
                const float square = static_cast<float>(static_cast<double>(z) * z + xy);
                nearest = std::min(nearest, pack.kind() == 6 ? square * 4 : square);
            };
            // HD 0x362d18, PAL 0x2009f0: the driven list. Shelves
            // and health have kind 8 too, but are on the pickup list only.
            for (const Ref<Pack>& pack : world.active)
                if (pack->driven && (pack->kind() == 6 || pack->kind() == 8)) near(*pack);
            for (const Weak<Pack>& flag : flags)  // on the PS2 one that has just been made stands in that list at once
                if (flag && !flag->active && flag->shallBeActive) near(*flag);
            if (nearest > most) most = nearest, best = here;
        }
        return best;
    }
    // PS2 0x2009f0: one flag; without a place, to a lonely one
    Pack* bring(const physics::Pose* at, const physics::Motion& speed, Pack* loser) {
        const Ref<Pack> flag = world.makeBatch(data().flag);
        if (!flag) return nullptr;
        const physics::Pose place = at ? *at : lonelyPlace();
        flags.emplace_back(flag.get());
        flag->setPlace(place);
        flag->setSpeed(speed);
        Births::record(pack(), *flag, "flag");
        flag->activate();
        world.bursts.star(*flag, 0x4040ff);  // HD 0x362e58
        auto* const loose = dynamic_cast<LooseFlag*>(flag->find("rh_flagRunner"));
        if (!loose) return nullptr;
        loose->spawner = this;
        loose->thrower = loser;
        if (at) stiffen(*flag, *loose, place.position);
        return flag.get();
    }
    // PS2 0x2009f0 asks for whoever drives it (0x1c7b20), and the later versions' flag has legs: for two seconds it only flies and rolls.
    // Its walker forgets everything when it becomes active, so this comes behind that
    static void stiffen(Pack& flag, LooseFlag& loose, const physics::V3& from) {
        using Control = physics::CarControl;
        constexpr uint8_t kLeftAlone = Control::kStiff | Control::kDisableDriving | Control::kDisableStickiness | Control::kDisableFlightStabilizer;
        if (funcs::walkerOf(flag)) {
            flag.world.later({[](World&, Object* pack, int) {
                                  if (auto* const walker = funcs::walkerOf(static_cast<Pack&>(*pack))) walker->takeOver(2.0, 2, kLeftAlone);
                              }, &flag, 0});
        } else if (auto* const car = dynamic_cast<funcs::Car*>(flag.find("rtf_car"))) {
            car->takeOver(2.0, 2, kLeftAlone);
        }
        loose.thrown(from);
    }
    static void first(World& world, Object* object, int) {  // 0x715a0
        auto& self = static_cast<FlagSpawnController&>(*object);
        if (self.places.empty()) return;
        for (size_t i = 0; i < self.places.size(); i++) {
            const Ref<Func> place = self.places[i].get();
            auto* const point = dynamic_cast<FlagPlace*>(place.get());
            if (!point || !point->always) continue;
            const Ref<Pack> flag = world.makeBatch(self.data().flag);
            if (!flag) return;
            self.flags.emplace_back(flag.get());
            if (!point->take(*flag)) continue;
            // The original does not tell the flag where it comes from: it stays in the list when somebody has got it
            flag->setPlace(place->worldPlace());
            flag->returnPlace = {place->worldPlace(), nullptr};
            Births::record(self.pack(), *flag, "flag");
            flag->activate();
        }
        self.spawn(self.total, nullptr, {});
    }
    static void more(World& world, Object* object, int) {  // 0x71510
        static_cast<FlagSpawnController&>(*object).spawn(1, nullptr, {});
        world.after(world.setup.rules.secondsPerFlag, {more, object, 0});
    }

    Pack* spawn(int count, const physics::Pose* at, const physics::Motion& speed) override {
        if (places.empty()) return nullptr;  // the original divides by their number
        Pack* last = nullptr;
        if (world.setup.rules.overdrive()) {
            for (int i = 0; i < count; i++) last = bring(at, speed, nullptr);
            return last;
        }
        for (int i = 0, tries = 0; i < count && tries < kTries; i++) {
            const Ref<Pack> flag = world.makeBatch(data().flag);
            if (!flag) return nullptr;
            // Also a flag that is thrown takes a place, where it comes back when it is lost
            Ref<Func> place;
            for (bool taken = false; !taken;) {
                place = places[world.random.below(static_cast<uint32_t>(places.size()))].get();
                tries++;
                auto* const point = dynamic_cast<FlagPlace*>(place.get());
                taken = point && point->take(*flag);
                if (!taken && tries >= kTries) return last;
            }
            flags.emplace_back(flag.get());
            flag->setPlace(at ? *at : place->worldPlace());
            if (at) flag->setSpeed(speed);
            Births::record(pack(), *flag, "flag");
            flag->activate();
            flag->returnPlace = {place->worldPlace(), nullptr};
            auto* const loose = dynamic_cast<LooseFlag*>(flag->find("rh_flagRunner"));
            if (!loose) return nullptr;
            // The original also notes who has thrown it (+24), so that he has to wait a second longer until he may take it back. But it compares him
            // with the flag instead of with the taker (0x7de0b): nobody waits
            loose->spawner = this;
            last = flag.get();
            if (at) stiffen(*flag, *loose, at->position);
        }
        return last;
    }

    // The first one goes 6 fast and the others 28, all 10 upwards. The angles should begin with the turn of `from`, but the original takes that turn as
    // seen from itself (0x713aa): they always begin along x
    Pack* throwAround(int count, const physics::Pose& from, Pack* loser) override {
        if (world.setup.rules.overdrive()) return throwBack(count, from, loser);
        Pack* last = nullptr;
        const float part = 6.2831855f / static_cast<float>(count);
        for (int i = 0; i < count; i++) {
            const double angle = static_cast<double>(i) * part, out = i ? 28.0 : 6.0, turning = i ? 0.125 : 1.0, step = world.stepLength();
            physics::Motion speed;
            speed.linear = {physics::cosine(angle) * out, physics::sine(angle) * out, 10.0};
            speed.angular = {-(speed.linear.y * turning), speed.linear.x * turning, 0.0};
            const f32 y = speed.linear.y * step, z = speed.linear.z * step;
            physics::Pose place = from;
            place.position = {speed.linear.x * step + from.position.x, static_cast<double>(y) + from.position.y, static_cast<double>(z) + from.position.z};
            if (Pack* const flag = spawn(1, &place, speed)) last = flag;
        }
        return last;
    }

    // PS2 0x2010e0: 4 fast and 16 upwards, all around from somewhere on
    Pack* throwBack(int count, const physics::Pose& from, Pack* loser) {
        if (count <= 0 || places.empty()) return nullptr;
        Pack* last = nullptr;
        if (loser) world.bursts.star(*loser, 0x4040ff);  // HD 0x365104
        if (Pack* const by = loser && loser->lastDamage ? loser->lastDamage->by.get() : nullptr; by && by->active) {
            count--;
            const physics::V3 way = aim(by->root().place().position - from.position, by->root().speed().linear);
            if (Pack* const flag = bring(&from, {way, {way.y * -0.125, way.x * 0.125, 0}}, loser)) last = flag;
        }
        const f32 first = static_cast<double>(world.random.next()) * 0x1p-14f - 1.0;
        for (int i = 0; i < count; i++) {
            const f32 angle = 6.2831855f / static_cast<float>(count) * static_cast<double>(i) - first;
            const physics::V3 way{physics::cosine(angle) * 4.0, physics::sine(angle) * 4.0, 16};
            const double turning = i ? 0.125 : 1.0;
            if (Pack* const flag = bring(&from, {way, {-(way.y * turning), way.x * turning, 0}}, loser)) last = flag;
        }
        return last;
    }
    // PS2 0x1dedb0: the speed of what shall meet somebody who is so far away and moves so
    physics::V3 aim(physics::V3 way, physics::V3 speed) const {
        constexpr double kFar = 48, kFast = 24;
        physics::limitLength(way, kFar);
        const double square = speed.x * speed.x + speed.y * speed.y + speed.z * speed.z, most = 0.75 * kFast;
        if (square >= most * most) speed = speed * (most / std::sqrt(square));
        const double a = 1 - std::min(square, most * most) / (kFast * kFast);
        const double b = 2 * (way.x * speed.x + way.y * speed.y + way.z * speed.z) / (kFast * kFast);
        const double c = (way.x * way.x + way.y * way.y + way.z * way.z) / (kFast * kFast);
        const double sum = b + std::sqrt(b * b + 4 * a * c), time = sum > 0 ? sum / (2 * a) : 0;
        way = way + speed * time;
        physics::normalize(way);
        return way * kFast - world.gravity() * (0.5 * time);
    }

    // The original would bring a new one a second later for one that is lost without a taker (0x714c0). Nobody ever says so
    void taken(Pack& flag) override {
        const auto it = std::find_if(flags.begin(), flags.end(), [&](const Weak<Pack>& f) { return f == &flag; });
        if (it != flags.end()) flags.erase(it);
    }
    void fourFlags(bool lost) override {
        if (world.setup.demo) return;
        if (const auto* sound = as<Resource>((lost ? data().lostFourth : data().fourth).get())) world.hear(*this, {&sound->data, worldPoint(), {}});
    }

    void throwCoins(int cents, Pack& loser, const physics::V3& from) override { coins::throwOut(*this, *this, cents, loser, from); }

    void show(Picture& picture) const override {
        for (const Weak<Pack>& flag : flags)  // not those that are on their way into a car or out of the world
            if (flag && (!later(world) || flag->body->contactClass != 0)) {
                picture.flags.push_back(flag->middle());
                if (!world.setup.coins()) continue;
                const auto* coin = dynamic_cast<const LooseFlag*>(flag->find("rh_flagRunner", false));
                picture.coins.push_back(static_cast<uint8_t>(coin ? coin->cents : 0));
            }
    }
    void drop() override {
        flags.clear(), places.clear();
        Func::drop();
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(total);
        h.add(static_cast<uint32_t>(flags.size())), h.add(static_cast<uint32_t>(places.size()));
        for (const Weak<Pack>& flag : flags) h.add(flag);
        for (const Weak<Func>& place : places) h.add(place);
    }
};

}  // namespace

RERUN_FUNC(rh_flagSpawnController, Shared, FlagSpawnController);

}  // namespace rerun::world

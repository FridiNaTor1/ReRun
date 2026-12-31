// The flag that lies or runs about: its film (signal 1) is where its feet are. From 0 to 0.52 they run, round and round, as fast as it goes; from 0.54
// to 1.25 it brakes; 0.125 is any time that they do not touch the ground. It jumps with a cry when somebody comes near who wants it
#include <bit>

#include "funcs/car.h"
#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "funcs/switches.h"
#include "funcs/walker.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"

namespace rerun::world {
namespace {

using physics::f32;

constexpr float kInTheAir = 0.125f;                // 0x27b8f4
constexpr float kRound = 0.52f;                    // 0x27b8f0: both feet once
constexpr float kBrakes = 0.54f, kStands = 1.25f;  // 0x27b8f8, 0x27b8fc
constexpr uint8_t kPriority = 5;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    std::array<Ref<Object>, 5> steps;  // +34
    std::array<Ref<Object>, 4> cries;  // +5c
    void load(Fields& f) override {
        f("soundStep0", steps[0]), f("soundStep1", steps[1]), f("soundStep2", steps[2]), f("soundStep3", steps[3]), f("soundStep4", steps[4]);
        f("soundYell0", cries[0]), f("soundYell1", cries[1]), f("soundYell2", cries[2]), f("soundYell3", cries[3]);
    }
};

struct FlagAnimator final : Func {
    using Func::Func;

    enum class Feet : int32_t { Run, Brake, Begin };
    float at = 0;              // +14: signal 1
    float jumpsUntil = 0;      // +18
    Feet feet = Feet::Run;     // +1c

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(at), h.add(jumpsUntil), h.add(static_cast<uint8_t>(feet));
    }

    void runs(bool on) override {  // 0x6f620
        if (!on) return;
        Pack& own = *pack();
        funcs::switchSlot(*own.rootPack(), 0xf, true);
        at = kStands, feet = Feet::Begin;
        // Its cloth is bigger the more players share the screen: a frame of a frame of its own
        const auto childOf = [](const physics::Frame* of) { return of && !of->children.empty() ? of->children.front() : nullptr; };
        const physics::Frame* cloth = childOf(childOf(frame->body));
        if (!cloth) return;
        for (const Ref<Func>& func : own.funcs) {
            auto* swings = func->frame && func->frame->body == cloth ? dynamic_cast<Cloth*>(func.get()) : nullptr;
            if (!swings) continue;
            constexpr std::array<float, 3> kSizes{1, 1.25f, 1.5f};  // 0x27b940
            const size_t players = world.players.size();
            swings->setSize(kSizes[players < 2 ? 0 : players == 2 ? 1 : 2]);
            return;
        }
    }

    void step() override {  // 0x6f780
        Pack& root = *pack()->rootPack();
        if (root.damage == 4) return;
        if (&root != pack()) return show(root, kInTheAir);  // it hangs on somebody
        Frame& self = root.root();
        const funcs::Car* car = funcs::carOf(root);
        // HD 0x78f94 tests the ground vector of rtf_controller (0x28f9c8).
        // The later flags have a biped controller. Only a car can brake.
        const auto* walker = !car && world.setup.rules.overdrive() ? funcs::walkerOf(root) : nullptr;
        const bool onGround = car ? funcs::standsOnGround(root) : walker && physics::squared(walker->ground) != 0;
        auto& cues = root.notes.get<DriverCues>();
        const bool jumps = cues.bits & DriverCues::kThreatened && onGround;
        if (jumps) {
            play(data().cries[world.random.next() & 3]);
            jumpsUntil = static_cast<float>(static_cast<double>(world.time()) + 0.375);
            physics::pushToSpeed(*self.body, {{0, 0, 24}, {}}, kPriority);
        }
        cues.bits = 0, cues.who = {};
        if (jumpsUntil >= world.time()) {
            if (!jumps && static_cast<double>(world.time()) + 0.125 <= static_cast<double>(jumpsUntil))
                physics::pushToSpeed(*self.body, {{0, 0, (1.0 - static_cast<double>(world.stepLength()) * 16.0) * self.speed().linear.z}, {}}, kPriority);
            return show(root, kInTheAir);
        }
        if (!onGround) return show(root, kInTheAir);
        if (car && car->car.state == physics::CarState::Brake) {
            if (feet == Feet::Brake) {
                at = std::min(f32(static_cast<double>(world.stepLength()) + static_cast<double>(at)).value(), kStands);
            } else {
                feet = Feet::Brake, at = kBrakes;
            }
        } else if (runsOn(self)) {
            play(data().steps[world.random.next() % 5]);
        }
        show(root, at);
    }

    void show(Picture& picture) const override {  // 0x6f340
        if (!frame->body || !(world.time() < jumpsUntil)) return;
        const physics::V3 place = frame->place().position;
        picture.fumes.push_back({pack()->id, std::bit_cast<uint32_t>(jumpsUntil), place, {place.x, place.y, place.z + 0.75}, jumpsUntil - world.time()});
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    void play(const Ref<Object>& sound) {
        if (const auto* one = dynamic_cast<const Resource*>(sound.get())) world.hear(*this, {&one->data, worldPoint(), {}});
    }
    void show(Pack& root, float film) {
        at = film;
        root.setSignal(1, film);
    }

    // A foot comes down
    bool runsOn(const Frame& self) {
        bool steps = feet != Feet::Run;
        if (steps) feet = Feet::Run, at = 0;
        const physics::V3 ahead = physics::axisX(self.place().turn);  // 0x1a5c10
        const physics::V3& speed = self.speed().linear;
        const double fast = speed.z * ahead.z + speed.y * ahead.y + speed.x * ahead.x, step = static_cast<double>(world.stepLength());
        if (!(std::abs(fast) > 1.0)) {
            at = f32(std::max(static_cast<double>(at) - (step + step), 0.0)).value();
            return steps;
        }
        constexpr double kAll = static_cast<double>(kRound), kHalf = kAll * 0.5;
        const double now = f32(std::clamp(f32(fast).value(), -5.0f, 5.0f)) / 4.0 * step + static_cast<double>(at);
        steps |= (static_cast<double>(at) - kHalf) * (now - kHalf) < 0;
        at = f32(now).value();
        if (now > kAll) {
            steps = true;
            double rest = static_cast<double>(at);
            do rest -= kAll;
            while (rest > kAll);
            at = f32(rest).value();
        }
        if (at < 0) {
            steps = true;
            double rest = static_cast<double>(at);
            do rest += kAll;
            while (rest < 0);
            at = f32(rest).value();
        }
        return steps;
    }
};

}  // namespace

RERUN_FUNC(dp_flagAnimator, Shared, FlagAnimator);

}  // namespace rerun::world

// DS1's falling weight (0x1088d0): it hangs, falls when told to, flattens the cars below it and is pulled up again. A signal of the pack moves it.
#include <algorithm>
#include <utility>
#include <vector>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/explosion.h"
#include "funcs/flatten.h"
#include "funcs/kill_commentary.h"
#include "funcs/marks.h"
#include "funcs/switches.h"
#include "funcs/throw.h"
#include "funcs/whose.h"
#include "physics/constraints.h"
#include "funcs/wound.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t signal = 0, sensor = 0;                              // +34, +38
    float falls = 0, rises = 0, low = 0, high = 0, lies = 0, hangs = 0;  // +3c to +50: seconds and heights; hangs below 0: until it is told to fall
    float flat = 0;                                              // +54: for so long the victim is
    bool looks = false;                                          // +58: the victim's camera goes to
    V3 from;                                                     // +5c
    int32_t score = 0;                                           // +68
    V3 shake;                                                    // +6c
    bool draws = false;                                          // +78: a line between the targets
    int32_t group = 0, first = 0, second = 0;                    // +7c, +80, +84
    float width = 0;                                             // +88
    V3 colour;                                                   // +8c
    MessageList falling, fallen, rising, risen;                  // +98 to +b0
    void load(Fields& f) override {
        f("m1_zSignalId", signal), f("m1_smashingCollisionPrimId", sensor), f("m1_fallingTime", falls), f("m1_raisingTime", rises), f("m1_fallenZ", low);
        f("m1_raisedZ", high), f("m1_stayFallenTime", lies), f("m1_stayRaisedTime", hangs), f("m1_smashTime", flat), f("m1_moveVictimCamera", looks);
        f("m1_victimCameraLc", from), f("m1_killScoreId", score), f("m1_smashRumble", shake), f("m1_drawLine", draws), f("m1_lineTargetGroup", group);
        f("m1_lineStartTargetNumber", first), f("m1_lineEndTargetNumber", second), f("m1_lineThickness", width), f("m1_lineColor", colour);
        f("m1_startFallingMsgs", falling), f("m1_endFallingMsgs", fallen), f("m1_startRaisingMsgs", rising), f("m1_endRaisingMsgs", risen);
        MessageList smashes;  // +b8: the original never sends them
        f("m1_smashMsgs", smashes);
    }
};

struct Deadfall final : Func {
    using Func::Func;
    enum class Does { Nothing, Hangs, Falls, Lies, Rises };
    struct Victim {
        Weak<Pack> pack;
        float since = 0, seconds = 0;
    };
    MessageList falling, fallen, rising, risen;  // +18 to +30
    bool on = false;                             // +40
    std::array<Weak<Func>, 2> line;              // +44: the targets
    Weak<Pack> killer, next;                     // +4c, +50: who has let it fall, and who has told it to since
    std::vector<Victim> victims;                 // +54
    Does does = Does::Nothing;                   // +58
    float from = 0, to = 0, seconds = 0, since = 0;  // +5c to +68
    bool told = false;                           // +6c

    void load(Fields& f) override {
        bool setup = false;
        MessageList smashes;  // +38: never sent either
        f("m0_drawSetup", setup);  // +14: a picture for its makers
        f("m0_startFallingMsgs", falling), f("m0_endFallingMsgs", fallen), f("m0_startRaisingMsgs", rising), f("m0_endRaisingMsgs", risen), f("m0_smashMsgs", smashes);
    }
    void loaded() override { funcs::setKillLines(*pack(), {200, 201, 202, 203}); }
    void drop() override { killer = nullptr, next = nullptr, line = {}, victims.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on), h.add(killer), h.add(next), h.add(static_cast<uint32_t>(does)), h.add(from), h.add(to), h.add(seconds), h.add(since), h.add(told);
        for (const Victim& v : victims) h.add(v.pack), h.add(v.since), h.add(v.seconds);
    }

    void packActive(bool active) override {
        on = active;
        if (!active) {  // 0x107fa0
            line = {}, victims.clear();
            return;
        }
        const Shared& s = data();  // 0x107c90
        goes(Does::Hangs, s.high, s.high, s.hangs);
        if (s.draws) line = {Weak<Func>(funcs::findTarget(world, s.group, s.first)), Weak<Func>(funcs::findTarget(world, s.group, s.second))};
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Command && static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0) {
            next = funcs::whoseIs(*delivery.from->pack);
            if (seconds < 0) told = true;
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        if (!on || (does != Does::Falls && does != Does::Lies) || !funcs::isSensor(data().sensor, c)) return physics::Answer::Go;
        Pack& other = *c.other->pack->owner->rootPack();
        if (marked<CanTunnel>(other.notes)) return physics::Answer::Go;
        const bool under = other.root().place().position.z < worldPoint().z;
        if (under) smash(other);
        const physics::Answer answer = Func::contact(c);
        return under ? physics::Answer::Ignore : answer;
    }

    void step() override {  // 0x108170
        if (!on) return;
        look();
        Shared& s = data();
        float part = 0;
        if (seconds == 0) part = 1, told = true;
        else if (seconds > 0) part = static_cast<float>((static_cast<double>(world.time()) - since) / seconds);
        const double at = std::clamp(part, 0.0f, 1.0f);
        pack()->setSignal(s.signal >= 0 && s.signal <= 3 ? s.signal + 1 : 0, static_cast<float>((static_cast<double>(to) - from) * at + from));
        if (part < 1 && !told) return;
        switch (does) {
        case Does::Nothing: break;
        case Does::Hangs:  // 0x107d30
            killer = next.get();
            goes(Does::Falls, s.high, s.low, s.falls), tell(s.falling, falling);
            break;
        case Does::Falls:  // 0x107ab0
            goes(Does::Lies, s.low, s.low, s.lies), tell(s.fallen, fallen);
            break;
        case Does::Lies:  // 0x107ba0
            goes(Does::Rises, s.low, s.high, s.rises), tell(s.rising, rising);
            break;
        case Does::Rises:  // 0x107e40
            killer = nullptr, next = nullptr;
            goes(Does::Hangs, s.high, s.high, s.hangs), tell(s.risen, risen);
            break;
        }
    }

    void show(Picture& picture) const override {  // 0x1079c0
        const Shared& s = data();
        if (!on || !s.draws || !line[0] || !line[1]) return;
        SeenRod rod;
        for (size_t i = 0; i < 2; i++) {
            const physics::Frame& body = *line[i]->frame->body;
            const V3 own = pointBack(body.pose, line[i]->worldPoint());
            rod.now[i] = physics::softPoint(body, own);
            rod.before[i] = point(body.jumped ? body.pose : body.before, own) + (rod.now[i] - point(body.pose, own));
        }
        const auto byte = [](float part) { return static_cast<uint32_t>(funcs::whole(static_cast<double>(part) * 255.0)) & 0xff; };
        rod.colour = 0xff000000U | byte(s.colour.x) << 16 | byte(s.colour.y) << 8 | byte(s.colour.z);
        rod.width = s.width;
        picture.rods.push_back(rod);
    }

private:
    Shared& data() const { return static_cast<Shared&>(*shared); }

    void goes(Does what, float a, float b, float takes) { since = world.time(), does = what, from = a, to = b, seconds = takes, told = false; }
    void tell(MessageList& all, MessageList& own) { send(all, frame.get()), send(own, frame.get()); }

    void look() {  // 0x108020: the cameras of those that are flat
        const Shared& s = data();
        for (size_t i = victims.size(); i-- > 0;) {
            const Victim& v = victims[i];
            if (!(static_cast<float>(static_cast<double>(world.time()) - v.since) < v.seconds)) {
                victims.erase(victims.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            if (Camera* camera = s.looks && v.pack ? world.cameraOf(v.pack.get()) : nullptr) camera->goTo(point(worldPlace(), s.from), nullptr, false, 2);
        }
    }

    void smash(Pack& other) {  // 0x1086d0
        const Shared& s = data();
        const bool later = world.setup.rules.overdrive();
        if (!later && funcs::shielded(other)) return;
        const Ref<Pack> held = &other;
        if (auto* explodes = later ? nullptr : dynamic_cast<funcs::Exploder*>(other.find("jh_Exploder", false))) explodes->explode();
        if (std::any_of(victims.begin(), victims.end(), [&](const Victim& v) { return v.pack == &other; })) return;
        victims.push_back({&other, world.time(), s.flat});
        if (other.kind() == 6) {
            using Control = physics::CarControl;
            if (funcs::Car* car = funcs::carOf(other)) car->takeOver(s.flat, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer);
            world.shakePad(&other, s.shake.x, s.shake.y, s.shake.z, 8);
        }
        if (killer && killer != &other && other.kind() == 6) world.did({.kind = match::Deed::Kind::Weight, .player = 0}, *killer->rootPack(), &other);
        funcs::holdStill(other);
        Func* commentary = pack()->find("dwKillCommentary", false);
        const V3 down{0, 0, -1};
        if (later) {  // HD 0xe58f0, PS2 0x2b5b80. DS1 weight, score ID 39.
            funcs::impact(other, {1, 12, killer.get(), commentary}, down, 1, 1);
            return;
        }
        if (other.shared->brittle || other.find("rh_flagRunner", false)) {
            const V3 at = other.root().place().position;
            other.hurt(other.root(), 1, pack()->rootPack(), commentary, at, down);
        } else {
            funcs::flatten(other, down, s.flat, killer.get(), commentary, funcs::points(s.score));
        }
    }
};

}  // namespace

RERUN_FUNC(jh_Deadfall, Shared, Deadfall);

}  // namespace rerun::world

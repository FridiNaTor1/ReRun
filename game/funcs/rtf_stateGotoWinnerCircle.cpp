// The computer's driver has gathered enough and brings it to where it counts. In Overdrive (PS2 0x1dd8a0) one flag is enough: it goes at once and
// does nothing else
#include <algorithm>
#include <string>
#include <string_view>

#include "funcs/ai.h"
#include "funcs/driver_orders.h"
#include "funcs/match_parts.h"
#include "io/text.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

struct GotoWinnerCircle final : State {
    using State::State;

    world::Ref<world::Pack> circle;  // +28
    float enough = 16;               // +2c: worth
    float since = 0;                 // +30: it goes there from then on; 0: it has not enough

    void load(world::Fields& f) override {
        State::load(f);
        // Later editions store this state in a different file from the
        // flag sensor. Only Flag Rally keeps that target in the arena.
        if (pack()->shared->data.layout != pita::Layout::Xbox) {
            enough = f.number(0x20);
            if (world.level && world.setup.flags()) findCircle();
            return;
        }
        circle = world::as<world::Pack>(f.reference(0x28));
        enough = f.number(0x2c);
    }
    // A player's batch on Xbox has no link into the arena. Look up the
    // goal when the computer takes over a car that was made this way.
    void runs(bool on) override {
        if (!on || circle || !world.level || !world.setup.flags()) return;
        if (!world.setup.computers.empty()) return findCircle();
        for (const auto& seat : world.players)
            if (seat.away && seat.car == pack()) return findCircle();
    }
    void findCircle() { circle = goal(*world.level); }
    static world::Pack* goal(const world::Level& level) {
        for (const auto& target : level.packs)
            if (const auto* sensor = dynamic_cast<const world::FlagGoal*>(target->find("rh_flagSensor", false));
                sensor && sensor->endsTheLevel()) return target.get();
        return nullptr;
    }
    void judge(Ai&) override {  // 0x1d5930
        excluded = true;
        if (!circle || world.setup.coins()) return;
        if (!circle->active) {
            circle = {};
            return;
        }
        if (world.setup.rules.overdrive()) {
            if (worthOf(*pack()) < 1.0) return;
            excluded = false;
            score = 262144;
            return;
        }
        if (worthOf(*pack()) < enough) {
            since = 0;
            return;
        }
        const float now = world.time();
        if (since == 0) {
            constexpr float kLinger[2][3] = {{16, 2, 1}, {4, 0, 0}};  // 0x282624: by difficulty, and after 3 minutes
            // The world's time begins at 8192
            since = static_cast<float>(static_cast<double>(now) + kLinger[8192.0 + 180.0 < now][static_cast<size_t>(world.difficulty)]);
        }
        if (now < since) return;
        excluded = false;
        score = static_cast<float>(static_cast<double>(data().weight) + score);
    }
    void drive(Order& o) override {  // 0x1d5a20
        if (world.setup.rules.overdrive()) o.wanted *= 0.75;
        driveTo(circle.get(), o);
    }

    void drop() override {
        circle = {};
        State::drop();
    }
    void state(world::StateHash& h) const override {
        State::state(h);
        h.add(circle), h.add(since);
    }
};

}  // namespace rerun::funcs

namespace rerun::world {
Pack* flagCircle(Pack& car) {
    const auto* order = dynamic_cast<const funcs::GotoWinnerCircle*>(car.find("rtf_stateGotoWinnerCircle", false));
    // Xbox player batches do not carry the later shared order.
    if (order && order->circle) return order->circle.get();
    return funcs::GotoWinnerCircle::goal(*car.world.level);
}

bool bringsFlags(const Pack& car) {
    const auto* order = dynamic_cast<const funcs::GotoWinnerCircle*>(car.find("rtf_stateGotoWinnerCircle", false));
    return order && !order->switchedOff && order->circle;
}

// In the Xbox's arenas these computer cars have no pack at +28, or the state is off (JG1, JG2 and JG3 for the first): they collect flags but
// never bring them to the circle. The same in Xbox USA and Europe
static bool knowsNoCircle(const Pack& car) {
    struct Lost {
        std::string_view car, arenas;
    };
    constexpr Lost kLost[]{{"jhViolet", "ds1 ds2 ds4 jg1 jg2 jg3 sp2 tr1 tr2 tr3"}, {"jhTWrecks", "jg1 jg3"}, {"jhDominique", "ds2"}, {"jhCountEarl", "tr1"},
                           {"jhFowlmouth", "tr2"}};
    const std::string arena = lowerText(car.world.setup.level);
    return arena.size() > 6 && std::ranges::any_of(kLost, [&](const Lost& one) {
               return sameText(one.car, car.shared->name()) && one.arenas.find(arena.substr(3, 3)) != std::string_view::npos;
           });
}

void giveFlagOrders(Level& level) {
    giveOrders<funcs::GotoWinnerCircle>(level, "rtf_stateGotoWinnerCircle", [](auto& own, const auto& order) {
        const bool lost = !own.world.setup.rules.overdrive() && knowsNoCircle(*own.pack());
        own.circle = lost ? Ref<Pack>() : order.circle;
        own.enough = own.world.setup.rules.overdrive() ? order.enough : 16;  // +2c of every car on the Xbox disc
    });
}

RERUN_FUNC(rtf_stateGotoWinnerCircle, rerun::funcs::State::Shared, rerun::funcs::GotoWinnerCircle);
}

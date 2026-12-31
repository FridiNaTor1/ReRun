#include "funcs/race_state.h"

#include "funcs/driver_orders.h"
#include "io/text.h"
#include "world/behaviours.h"

namespace rerun::funcs {

void RaceState::runs(bool on) {
    if (on) to = {};
}

void RaceState::judge(Ai&) {
    excluded = !to || wait;
    if (!excluded) score = static_cast<float>(4096.0 * (weight != 0 ? weight : data().weight) + score);
    else if (wait) wait--;
}

void RaceState::drive(Order& o) {
    if (world.setup.rules.overdrive()) {
        if (const auto* gate = world::as<world::CheckPoint>(to.get())) o.ai.navigation.race(o, *gate);
        return;
    }
    world::Way& way = world::wayOf(o.pack);
    if (to && way.changed) {
        if (!route(way, o.pack, to.get())) {
            wait = 3;
            o.ai.nextChoice = 0;
        } else if (way.side == world::Way::To && !(world.random.next() & 0x1f)) {
            uint32_t& bits = pack()->notes.get<world::DriverCues>().bits;
            bits = (bits & ~world::DriverCues::kPleased) | 1u << world::DriverCues::kPleasedShift;
        }
    }
    if (wait) return;
    follow(way, o);
    if (const world::Path* path = way.path.get()) {
        const double from = path->from->data().pull;
        o.wanted = ((path->to->data().pull - from) * way.part + from) * o.wanted * 1.25;
    }
}

void RaceState::state(world::StateHash& h) const {
    State::state(h);
    h.add(to);
}

}  // namespace rerun::funcs

namespace rerun::world {
void giveRaceOrders(Level& level) {
    // rtf_state_race +40 of the Xbox USA cars
    constexpr std::pair<std::string_view, double> kWeights[]{
        {"jhViolet", 32}, {"jhBTBruno", 8}, {"jhSinder", 8}, {"jhDominique", 24}, {"jhFowlMouth", 12},
        {"jhFlemming", 32}, {"jhWhackAngus", 8}, {"jhTWrecks", 24}, {"jhCountEarl", 2048}, {"jhBrain", 32}};
    giveOrders<funcs::RaceState>(level, "rtf_state_race", [&](auto& own, const auto&) {
        if (own.world.setup.rules.overdrive()) return;
        const auto name = own.pack()->shared->data.name;
        for (const auto& [car, weight] : kWeights)
            if (sameText(car, name)) own.weight = weight;
        // Fowlmouth of the Xbox's SP3 does nothing but drive through gates: his two other states are off there
        if (sameText(name, "jhFowlmouth") && lowerText(own.world.setup.level).find("_sp3_") != std::string::npos)
            for (const char* other : {"rtf_statePickup", "rtf_state_attack"})
                if (Func* state = own.pack()->find(other, false)) state->switchedOff = true;
    });
}

RERUN_FUNC(rtf_state_race, rerun::funcs::State::Shared, rerun::funcs::RaceState);
}

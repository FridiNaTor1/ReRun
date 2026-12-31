#pragma once
// What a player has just done in a match, for whoever counts such things outside of it (shell/achievements.h). The simulation says it and never
// reads it, so it is in no hash. The kinds are the events that the HD version tells its trophies of; whoever ports one
// of the stunts says its deed where the HD version sends the event.
#include <cstddef>
#include <cstdint>

namespace rerun::match {

struct Deed {
    enum class Kind : uint8_t {
        Smacks,     // event 2: `amount` for hitting `victim` with `weapon`
        Flip,       // event 3: a forward flip that added to the boosts; not one with the stock full
        Boost,      // event 4: one was used
        Dodge,      // event 5: to the side, with its shield
        Flattened,  // event 6: `victim`, with the shield of such a dodge
        Delivered,  // event 7: `amount` flags brought in at once
        Weight,     // event 8: `victim` lies under the weight that this player has let fall
    } kind;
    size_t player;     // index in MatchSetup::players
    int amount = 0;
    int weapon = -1;   // its number, as in Rules::weaponsOff; -1: none that has one
    int victim = -1;   // index in MatchResult::standings
    bool slid = false;  // event 2, +2c: with double smacks for the slide of the later versions
};

}  // namespace rerun::match

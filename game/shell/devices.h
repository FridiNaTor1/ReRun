#pragma once
// Whose buttons the pages show. Each player holds something else: a page of one player has his, and one for all of them shows theirs in turn.
#include "shell/page.h"

namespace rerun::shell {

// Once a picture, by the devices that are plugged in and what has been used last
void lookAtDevices(State& state);

// Of everybody who plays, one after the other when they differ; of a page that listens to one player only (Page::who), his. `together`: those who have
// signed in are at the page, else it is for whoever comes
MenuButtons buttonsOf(const State& state, double now, int who, bool together);

}  // namespace rerun::shell

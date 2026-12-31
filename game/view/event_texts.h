#pragma once
// What the six events and the teams are called. The player's disc has the names of all in five languages, but an Xbox disc has not: they are ours,
// after those, in fifteen
#include "data/texts.h"
#include "match/match.h"

namespace rerun::view {

const std::string& eventName(const Texts& texts, match::Event event);

// A team as it is shown. The two of the original are orange and blue; every other has a colour and a sign, and those two get a sign beside them
const std::string& teamName(const Texts& texts, int team);
uint32_t teamColour(int team);     // as letters and on `ours-team`; the original's own two pictures are darker
inline constexpr const char* kCrown = "ours-team10";  // in the table of a tournament: who shares the first place, or has won
inline constexpr uint32_t kCrownColour = 0xffffd21e;
std::string teamSign(int team);    // a drawing, white where the colour goes

}  // namespace rerun::view

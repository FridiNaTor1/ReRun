#pragma once
// The program itself, as the system sees it.
#include <string>

namespace rerun::program {

// First of all. On Windows a program with a window has no console: when it was started from one, what it prints goes there.
// And Windows does not slow it down in the background, where a host still has a match to keep for others
void begin();
// A window of the system's with these words, for what nobody would find in the log. Waits until it is closed
void tell(const std::string& words);
// A program in the same folder, in the place of this one. False: there is none
bool instead(const std::string& name);

}  // namespace rerun::program

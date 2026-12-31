#pragma once
// Which pad somebody really holds. Steam Input puts a pad of its own (28de:11ff) in the place of every real one, and all of them look the same. Linux only:
// elsewhere SDL has the answer from the system or has none.
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "prompts/family.h"

namespace rerun::input {

// What Steam writes about the pad in one of its places ("[slot 1]" with name=, VID=, PID= and type=)
struct SteamSlot {
    uint16_t vendor = 0, product = 0;
    std::string name, type;
    Family family(bool onDeck) const;
};
std::map<int, SteamSlot> steamSlots(std::string_view text);

bool isSteamsOwn(uint16_t vendor, uint16_t product);

// The number at the end of "Microsoft X-Box 360 pad 1", by which Steam names its pads for Linux
std::optional<int> steamSlotOf(std::string_view name);

// A pad as SDL has it
struct SeenPad {
    std::string path;  // /dev/input/event16; may be empty
    std::string name;
    uint16_t vendor = 0, product = 0;
    Family likely = Family::Xbox;  // by SDL's own type
    bool steams = false;           // SDL says so: Steam has a handle for it
};

// Where things are looked up. Tests have folders of their own
struct PadPlaces {
    std::filesystem::path sys = "/sys", dev = "/dev";
    std::vector<std::filesystem::path> steamFiles;  // the first that is there counts
    bool onDeck = false;
};
PadPlaces usualPadPlaces();  // by the environment

struct HeldPad {
    enum class By : uint8_t { Itself, SteamsFile, Sdl, Arrival, Order, Nobody } by = By::Itself;
    Family family = Family::Xbox;
    bool steams = false;               // Steam's own pad in the place of a real one
    uint16_t vendor = 0, product = 0;  // of the real one; 0: not known
    bool operator==(const HeldPad&) const = default;
};
const char* wordOf(HeldPad::By by);  // for the log

// For all pads at once, because what Steam does not tell follows from the others: a real pad that arrived right before Steam's pad belongs to it, else
// they go by the order in which they came. Nobody: nothing is known, then a Deck shows its own buttons and every other computer an Xbox's
std::vector<HeldPad> whatIsHeld(std::span<const SeenPad> pads, const PadPlaces& places);

// One controller may be there twice, itself and as Steam's pad. For each pad the one whose seat it shares, itself if that is its own; none: it is left out.
// Of several alike nobody can tell which of Steam's pads belongs to which: then only those of one kind have seats, the kind of which there are more
std::vector<std::optional<size_t>> sharedSeats(std::span<const HeldPad> pads);

}  // namespace rerun::input

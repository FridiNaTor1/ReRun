#include "platform/real_pads.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>

#if defined(__linux__) && !defined(__ANDROID__)
#include <fcntl.h>
#include <sys/stat.h>
#endif

namespace rerun::input {
namespace {

namespace fs = std::filesystem;

std::string textOf(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::string out{std::istreambuf_iterator<char>(in), {}};
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

uint16_t number(std::string_view text, int base) {
    if (text.starts_with("0x") || text.starts_with("0X")) text.remove_prefix(2), base = 16;
    unsigned value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, base);
    return error == std::errc() && end == text.data() + text.size() && value <= 0xffff ? static_cast<uint16_t>(value) : uint16_t{0};
}

// Steam's words are SDL's, for pads that have no number
Family familyOfType(std::string_view type, bool onDeck) {
    if (type == "ps3" || type == "ps4") return Family::PlayStation4;
    if (type == "ps5") return Family::PlayStation5;
    if (type.starts_with("switch") || type.starts_with("joycon")) return Family::Nintendo;
    if (type.starts_with("steamdeck")) return Family::SteamDeck;
    if (type == "steam") return onDeck ? Family::SteamDeck : Family::SteamController;
    return Family::Xbox;
}

#if defined(__linux__) && !defined(__ANDROID__)

// Seconds; the system makes the node when the device comes. Its other times change with whoever sits at the computer
double arrival(const fs::path& node) {
    struct statx about {};
    if (statx(AT_FDCWD, node.c_str(), 0, STATX_BTIME | STATX_MTIME, &about) != 0) return 0;
    const auto seconds = [](const statx_timestamp& t) { return static_cast<double>(t.tv_sec) + t.tv_nsec * 1e-9; };
    const double written = seconds(about.stx_mtime);
    return about.stx_mask & STATX_BTIME ? std::min(seconds(about.stx_btime), written) : written;
}

std::vector<std::string> namesIn(const fs::path& folder, std::string_view beginning) {
    std::vector<std::string> out;
    std::error_code error;
    for (fs::directory_iterator at(folder, error), end; !error && at != end; at.increment(error))
        if (std::string name = at->path().filename().string(); name.starts_with(beginning)) out.push_back(std::move(name));
    return out;
}

// capabilities/key: words of a long each, the highest first. 0x130 is the lower button of every pad
bool hasPadButtons(const std::string& keys) {
    constexpr size_t kButton = 0x130, kBits = 8 * sizeof(long);
    std::istringstream in(keys);
    const std::vector<std::string> words{std::istream_iterator<std::string>(in), {}};
    if (words.size() <= kButton / kBits) return false;
    const std::string& word = words[words.size() - 1 - kButton / kBits];
    unsigned long bits = 0;
    std::from_chars(word.data(), word.data() + word.size(), bits, 16);
    return bits >> kButton % kBits & 1;
}

struct RealPad {
    Family family = Family::Xbox;
    double since = 0;
    std::string path;
    bool certain = true;  // else a receiver, which is there without its controller too
};

std::vector<RealPad> realPads(const PadPlaces& places) {
    std::vector<RealPad> out;
    const fs::path inputs = places.sys / "class/input";
    for (const std::string& event : namesIn(inputs, "event")) {
        const fs::path device = inputs / event / "device";
        const uint16_t vendor = number(textOf(device / "id/vendor"), 16), product = number(textOf(device / "id/product"), 16);
        if (!vendor || isSteamsOwn(vendor, product) || !hasPadButtons(textOf(device / "capabilities/key"))) continue;
        const fs::path node = places.dev / "input" / event;
        out.push_back({padFamily(vendor, product, textOf(device / "name"), places.onDeck), arrival(node), node.string(), true});
    }
    // While Steam runs, Valve's own controllers are no pads for Linux, only what they send as such
    std::set<uint16_t> valves;
    for (const std::string& raw : namesIn(places.sys / "class/hidraw", "hidraw")) {
        std::istringstream about(textOf(places.sys / "class/hidraw" / raw / "device/uevent"));
        for (std::string line; std::getline(about, line);) {
            unsigned bus = 0, vendor = 0, product = 0;
            if (std::sscanf(line.c_str(), "HID_ID=%x:%x:%x", &bus, &vendor, &product) != 3 || vendor != 0x28de || product > 0xffff) continue;
            const Family family = padFamily(static_cast<uint16_t>(vendor), static_cast<uint16_t>(product), "", false);
            if (family == Family::Xbox || !valves.insert(static_cast<uint16_t>(product)).second) continue;
            const bool known = std::any_of(out.begin(), out.end(), [&](const RealPad& p) { return p.family == family; });
            if (!known) out.push_back({family, arrival(places.dev / raw), "", family == Family::SteamDeck});
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const RealPad& a, const RealPad& b) { return a.since < b.since; });
    return out;
}

// Steam's pads that nobody has told us about, in the order in which they came
struct Unknown {
    size_t pad;
    double since;
};

void guess(std::vector<Unknown> unknown, std::vector<RealPad> real, std::vector<HeldPad>& out) {
    constexpr double kTogether = 5;  // seconds that Steam takes at most to answer a new pad with its own
    std::stable_sort(unknown.begin(), unknown.end(), [](const Unknown& a, const Unknown& b) { return a.since < b.since; });
    const auto take = [&](const Unknown& u, std::vector<RealPad>::iterator from, HeldPad::By by) {
        out[u.pad].by = by, out[u.pad].family = from->family;
        real.erase(from);
    };
    std::erase_if(unknown, [&](const Unknown& u) {
        const auto near = [&](const RealPad& p) { return p.certain && p.since <= u.since + 0.5 && u.since - p.since < kTogether; };
        if (!u.since || std::count_if(real.begin(), real.end(), near) != 1) return false;
        take(u, std::find_if(real.begin(), real.end(), near), HeldPad::By::Arrival);
        return true;
    });
    // A receiver counts only when there are more of Steam's pads than real ones without it
    if (static_cast<size_t>(std::count_if(real.begin(), real.end(), [](const RealPad& p) { return p.certain; })) >= unknown.size())
        std::erase_if(real, [](const RealPad& p) { return !p.certain; });
    for (const Unknown& u : unknown)
        if (!real.empty()) take(u, real.begin(), HeldPad::By::Order);
}

#endif

}  // namespace

bool isSteamsOwn(uint16_t vendor, uint16_t product) { return vendor == 0x28de && product == 0x11ff; }

Family SteamSlot::family(bool onDeck) const { return padFamily(vendor, product, name, onDeck, familyOfType(type, onDeck)); }

std::map<int, SteamSlot> steamSlots(std::string_view text) {
    std::map<int, SteamSlot> out;
    SteamSlot* slot = nullptr;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.starts_with('[')) {
            slot = nullptr;
            int at = 0;
            if (!line.starts_with("[slot ")) continue;
            const auto [rest, error] = std::from_chars(line.data() + 6, line.data() + line.size(), at);
            if (error == std::errc() && rest != line.data() + line.size() && *rest == ']') slot = &out[at];
            continue;
        }
        const size_t sign = line.find('=');
        if (!slot || sign == std::string_view::npos) continue;
        const std::string_view key = line.substr(0, sign), value = line.substr(sign + 1);
        if (key == "name") slot->name = value;
        else if (key == "type") slot->type = value;
        else if (key == "VID") slot->vendor = number(value, 10);
        else if (key == "PID") slot->product = number(value, 10);
    }
    std::erase_if(out, [](const auto& s) { return !s.second.vendor && s.second.name.empty() && s.second.type.empty(); });
    return out;
}

std::optional<int> steamSlotOf(std::string_view name) {
    const size_t at = name.rfind("pad ");
    if (at == std::string_view::npos) return std::nullopt;
    int slot = 0;
    const char *from = name.data() + at + 4, *end = name.data() + name.size();
    const auto [rest, error] = std::from_chars(from, end, slot);
    return error == std::errc() && rest == end && slot >= 0 ? std::optional(slot) : std::nullopt;
}

const char* wordOf(HeldPad::By by) {
    constexpr const char* kWords[] = {"by itself", "from Steam's file", "from SDL", "by its arrival", "by the order of arrival", "nothing known"};
    return kWords[static_cast<size_t>(by)];
}

PadPlaces usualPadPlaces() {
    PadPlaces out;
    const auto from = [](const char* name) { const char* value = std::getenv(name); return std::string(value ? value : ""); };
    out.onDeck = from("SteamDeck") == "1";
#if defined(__linux__) && !defined(__ANDROID__)
    // Steam names the file to what it starts. A program that has lost that, or cannot see the path from its container, finds it where Steam keeps it
    if (const std::string named = from("SteamVirtualGamepadInfo"); !named.empty()) out.steamFiles.emplace_back(named);
    if (const std::string home = from("HOME"); !home.empty())
        for (const char* steam : {".steam/steam", ".steam/root", ".local/share/Steam", ".var/app/com.valvesoftware.Steam/.local/share/Steam", "snap/steam/common/.local/share/Steam"})
            out.steamFiles.push_back(fs::path(home) / steam / "config/virtualgamepadinfo.txt");
#endif
    return out;
}

std::vector<HeldPad> whatIsHeld(std::span<const SeenPad> pads, const PadPlaces& places) {
    std::vector<HeldPad> out(pads.size());
    std::map<int, SteamSlot> slots;
    for (const fs::path& file : places.steamFiles) {
        std::error_code error;
        if (!fs::is_regular_file(file, error)) continue;
        slots = steamSlots(textOf(file));
        break;
    }
#if defined(__linux__) && !defined(__ANDROID__)
    std::vector<Unknown> unknown;
    std::set<std::string> open;  // real pads that are seats of their own
#endif
    for (size_t i = 0; i < pads.size(); i++) {
        const SeenPad& pad = pads[i];
        uint16_t vendor = pad.vendor, product = pad.product;
        std::string name = pad.name;
#if defined(__linux__) && !defined(__ANDROID__)
        // SDL gives Steam's pad the numbers and the name of the real one as soon as it has read about it: the system says what it is
        const fs::path node = pad.path, device = places.sys / "class/input" / node.filename() / "device";
        if (node.filename().string().starts_with("event"))
            if (const uint16_t own = number(textOf(device / "id/vendor"), 16)) vendor = own, product = number(textOf(device / "id/product"), 16), name = textOf(device / "name");
#endif
        const Family bySdl = padFamily(pad.vendor, pad.product, pad.name, places.onDeck, pad.likely);
        if (!isSteamsOwn(vendor, product) && !pad.steams) {
            out[i] = {HeldPad::By::Itself, bySdl, false, vendor, product};
#if defined(__linux__) && !defined(__ANDROID__)
            open.insert(pad.path);
#endif
            continue;
        }
        const std::optional<int> slot = steamSlotOf(name);
        if (const auto told = slot ? slots.find(*slot) : slots.end(); told != slots.end()) out[i] = {HeldPad::By::SteamsFile, told->second.family(places.onDeck), true, told->second.vendor, told->second.product};
        else if (!isSteamsOwn(pad.vendor, pad.product)) out[i] = {HeldPad::By::Sdl, bySdl, true, pad.vendor, pad.product};
        else if (pad.likely != Family::Xbox) out[i] = {HeldPad::By::Sdl, bySdl, true};
        else {
            out[i] = {HeldPad::By::Nobody, bySdl, true};
#if defined(__linux__) && !defined(__ANDROID__)
            unknown.push_back({i, arrival(places.dev / "input" / fs::path(pad.path).filename())});
#endif
        }
    }
#if defined(__linux__) && !defined(__ANDROID__)
    if (!unknown.empty()) {
        std::vector<RealPad> real = realPads(places);
        std::erase_if(real, [&](const RealPad& p) { return open.contains(p.path); });
        // Those that Steam has told of are taken
        for (const HeldPad& held : out)
            if (held.by == HeldPad::By::SteamsFile || held.by == HeldPad::By::Sdl)
                if (const auto taken = std::find_if(real.begin(), real.end(), [&](const RealPad& p) { return p.family == held.family; }); taken != real.end()) real.erase(taken);
        guess(std::move(unknown), std::move(real), out);
    }
#endif
    return out;
}

std::vector<std::optional<size_t>> sharedSeats(std::span<const HeldPad> pads) {
    std::vector<std::optional<size_t>> out(pads.size());
    for (size_t i = 0; i < pads.size(); i++) out[i] = i;
    // A controller of Valve's has other numbers by cable, by Bluetooth and through its receiver
    const auto alike = [](const HeldPad& a, const HeldPad& b) {
        constexpr uint16_t kValve = 0x28de;
        return a.vendor && a.vendor == b.vendor && (a.product == b.product || (a.vendor == kValve && a.family == b.family));
    };
    std::vector<bool> done(pads.size());
    for (size_t i = 0; i < pads.size(); i++) {
        if (done[i]) continue;
        std::vector<size_t> real, steams;
        for (size_t j = i; j < pads.size(); j++)
            if (j == i || (!done[j] && alike(pads[i], pads[j]))) done[j] = true, (pads[j].steams ? steams : real).push_back(j);
        if (real.empty() || steams.empty()) continue;
        if (real.size() == 1 && steams.size() == 1) out[std::max(real[0], steams[0])] = std::min(real[0], steams[0]);
        else
            for (const size_t j : steams.size() >= real.size() ? real : steams) out[j].reset();
    }
    return out;
}

}  // namespace rerun::input

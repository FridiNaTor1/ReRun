#include "shell/machine.h"

#include <algorithm>
#include <locale>
#include <sstream>
#include <utility>

#include "data/texts.h"
#include "io/file.h"
#include "platform/log.h"

namespace rerun::shell {
namespace {

constexpr int kPadTable = 2;  // 1: until the later versions' table became the usual one

constexpr std::string_view kWindows[] = {"window", "borderless", "fullscreen"};

}  // namespace

WindowPlan planOf(const DisplaySettings& d, const Ability& ability) {
    WindowPlan out;
    out.kind = d.window;
    out.monitor = d.monitor >= 0 && d.monitor < ability.monitors ? d.monitor : 0;
    if (d.window != WindowKind::FullScreen || out.monitor != d.monitor || static_cast<size_t>(out.monitor) >= ability.sizes.size()) return out;
    const std::vector<ScreenSize>& sizes = ability.sizes[static_cast<size_t>(out.monitor)];
    const ScreenSize wanted{d.width, d.height};
    if (std::find(sizes.begin(), sizes.end(), wanted) != sizes.end()) out.size = wanted;
    return out;
}

// A line for each thing, `key value ...`
std::string write(const Machine& machine) {
    const DisplaySettings& d = machine.display;
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "window " << kWindows[static_cast<size_t>(d.window)] << "\nmonitor " << d.monitor << "\nresolution " << d.width << ' ' << d.height << "\naspect " << d.wide << ' ' << d.high
        << "\nscale " << d.scale << "\nsamples " << d.samples << "\nvsync " << d.vsync << "\nrate " << d.rate << "\nscore-size " << d.scoreSize << "\nscore-aspect " << d.scoreWide << ' '
        << d.scoreHigh << "\nview " << d.view << "\nhd-lighting " << d.hdLighting << "\noriginal-letters " << d.originalLetters << "\ntelevision " << d.television << "\nsound-behind " << machine.soundBehind << "\nachievement-messages " << machine.awardMessages << '\n';
    out << "language " << (machine.language.empty() ? "system" : machine.language) << '\n';
    const TouchSettings& touch = machine.touch;
    out << "touch-size " << touch.size << "\ntouch-inset " << touch.inset << "\ntouch-lift " << touch.lift << '\n';
    out << "touch-opacity " << touch.opacity << "\ntouch-left " << touch.leftHanded << '\n';
    const ControlSettings& c = machine.controls;
    out << "buttons " << (c.buttons ? wordOf(*c.buttons) : "automatic") << "\ndead-zone " << c.deadZone << "\nkeyboard-alone " << c.keyboardAlone << '\n';
    out << "pad-table " << kPadTable << '\n';
    // Of all pads. `pad2.` and so on are free for the day when each player has his own
    for (const auto& [device, bindings] : {std::pair{"key.", &c.keys}, std::pair{"pad.", &c.pad}})
        for (size_t a = 0; a < kActions; a++) {
            out << device << kActionNames[a];
            for (const Source source : bindings->of[a]) out << ' ' << wordOf(source);
            out << '\n';
        }
    return out.str();
}

Machine readMachine(std::string_view text) {
    Machine out;
    DisplaySettings& d = out.display;
    std::array<std::array<bool, kActions>, 2> named{};  // keys, pad
    int padTable = 1;
    std::istringstream in{std::string(text)};
    for (std::string line; std::getline(in, line);) {
        std::istringstream row(line);
        row.imbue(std::locale::classic());
        std::string key;
        row >> key;
        const auto number = [&](int& value, int least, int most) {
            if (int v = 0; row >> v) value = std::clamp(v, least, most);
        };
        const auto pair = [&](int& a, int& b, int most) {
            int x = 0, y = 0;
            if (row >> x >> y && x >= 0 && y >= 0 && x <= most && y <= most && !x == !y) a = x, b = y;
        };
        const auto yes = [&](bool& value) {
            if (int v = 0; row >> v) value = v != 0;
        };
        if (key == "window") {
            std::string kind;
            row >> kind;
            const auto found = std::find(std::begin(kWindows), std::end(kWindows), kind);
            if (found != std::end(kWindows)) d.window = static_cast<WindowKind>(found - std::begin(kWindows));
        } else if (key == "monitor") number(d.monitor, 0, 63);
        else if (key == "resolution") pair(d.width, d.height, 16384);
        else if (key == "aspect") pair(d.wide, d.high, 100);
        else if (key == "scale") number(d.scale, 50, 200);
        else if (key == "samples") number(d.samples, 1, 8);
        else if (key == "vsync") yes(d.vsync);
        else if (key == "rate") {
            number(d.rate, DisplaySettings::kNoLimit, 1000);
            if (d.rate > 0) d.rate = std::max(d.rate, 30);
        } else if (key == "score-size") number(d.scoreSize, 50, 150);
        else if (key == "score-aspect") pair(d.scoreWide, d.scoreHigh, 100);
        else if (key == "view") number(d.view, 80, 130);
        else if (key == "hd-lighting") yes(d.hdLighting);
        else if (key == "original-letters") yes(d.originalLetters);
        else if (key == "television") yes(d.television);
        else if (key == "sound-behind") yes(out.soundBehind);
        else if (key == "achievement-messages") yes(out.awardMessages);
        else if (key == "touch-size") number(out.touch.size, 70, 110);
        else if (key == "touch-inset") number(out.touch.inset, 0, 8);
        else if (key == "touch-lift") number(out.touch.lift, 0, 10);
        else if (key == "touch-opacity") number(out.touch.opacity, 20, 90);
        else if (key == "touch-left") yes(out.touch.leftHanded);
        else if (key == "language") {
            std::string tag;
            row >> tag;
            out.language = Texts::tagOf(tag);
        } else if (key == "buttons") {
            std::string kind;
            row >> kind;
            out.controls.buttons = input::familyOf(kind);
        } else if (key == "dead-zone") number(out.controls.deadZone, 0, 40);
        else if (key == "keyboard-alone") yes(out.controls.keyboardAlone);
        else if (key == "pad-table") number(padTable, 1, 1000);
        else if (const bool pad = key.starts_with("pad."); pad || key.starts_with("key.")) {
            const auto action = std::find(kActionNames.begin(), kActionNames.end(), key.substr(4));
            if (action == kActionNames.end()) continue;
            std::array<std::string, kPlaces> words;
            for (std::string& word : words) row >> word;
            // A line that names nothing we know leaves the usual ones; an empty place is a wish as well
            std::array<Source, kPlaces> sources;
            for (size_t i = 0; i < kPlaces; i++) sources[i] = input::sourceOf(words[i], pad);
            if (!sources[0] && !sources[1] && words[0] != "-") continue;
            const auto a = static_cast<size_t>(action - kActionNames.begin());
            (pad ? out.controls.pad : out.controls.keys).of[a] = sources, named[pad][a] = true;
        }
    }
    // The Xbox version's table, with what is not in the file as well. When that was the usual one the file does not say `pad-table`, and nobody has
    // changed it since: the new usual one
    const auto& pad = out.controls.pad.of;
    if (std::equal(pad.begin(), pad.begin() + static_cast<size_t>(Action::View), xboxPad().of.begin()))
        out.controls.pad = padTable < kPadTable ? usualPad() : xboxPad(), named[1].fill(true);
    // What came into the game after the file was written has its usual keys, as far as they are free
    for (size_t a = 0; a < kActions; a++) {
        if (!named[0][a]) out.controls.keys.giveWay(static_cast<Action>(a));
        if (!named[1][a]) out.controls.pad.giveWay(static_cast<Action>(a));
    }
    return out;
}

Machine MachineFile::load() const {
    std::error_code error;
    if (file_.empty() || !std::filesystem::exists(file_, error)) return {};
    try {
        const std::vector<uint8_t> data = readFile(file_);
        return readMachine({reinterpret_cast<const char*>(data.data()), data.size()});
    } catch (const std::exception& e) {
        log::print("settings: %s", e.what());
        return {};
    }
}

void MachineFile::save(const Machine& machine) const {
    if (file_.empty()) return;
    std::error_code error;
    std::filesystem::create_directories(file_.parent_path(), error);
    std::filesystem::path fresh = file_;
    fresh += ".new";
    const std::string text = write(machine);
    if (writeFile(fresh, text.data(), text.size())) std::filesystem::rename(fresh, file_, error);
    else error = std::make_error_code(std::errc::io_error);
    if (error) log::print("settings: cannot write %s", file_.string().c_str());
}

}  // namespace rerun::shell

// ReRun: the menus and what follows from them. An option that names a match, a recording or a thing of the disc goes past the
// menus straight to it.
#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <memory>
#include <sstream>
#include <string>

#include "platform/frame_pacer.h"
#include "platform/input.h"
#include "platform/crash.h"
#include "platform/log.h"
#include "platform/language.h"
#include "platform/paths.h"
#include "platform/program.h"
#include "platform/this_thread.h"
#include "platform/vk_display.h"
#include "platform/vk_gpu.h"
#include "platform/window.h"
#include "play/controls.h"
#include "play/measure.h"
#include "play/pace.h"
#include "shell/run.h"
#include "sim_rate.h"
#include "view/viewer.h"
#ifdef RERUN_LOCAL_PLAY
#include "online/crowd.h"
#include "online/local.h"
#include "online/spy/config.h"
#include "online/spy/directory.h"
#endif

using namespace rerun;

namespace {

struct Options {
#ifdef RERUN_LOCAL_PLAY
    online::LocalOptions local;
    std::array<size_t, 3> crowd{};
    bool roomPages = false;
    online::spy::Start spy;
    bool whichServer = false;
#endif
    std::filesystem::path data, later;
    view::ViewerOptions viewer;
    bool viewing = false;  // not the menus
    shell::RunOptions game;
    bool hidden = false, vsync = true;
    bool ownDisplay = false;  // the command line says how it is shown: nobody's settings are read or changed
    std::filesystem::path settings, matches;
    std::string language;
    int width = 1280, height = 720, samples = 4;
    int rate = 0;  // pictures a second: 0 as many as the display shows; hidden: 30
    std::filesystem::path screenshot;
    std::string press;  // hidden: keys at some of the pictures, such as 10:N,20:M
    play::Steps steps = play::Steps::Choose;  // to test: where the match's are worked out
    play::Measure measure;  // hidden: pictures are drawn and timed; then the program ends
    int screenshotAt = 1;  // the picture that is kept, counted from 1; the program ends after it
};

#ifdef RERUN_LOCAL_PLAY
std::optional<online::spy::Config> serverOf(const Options& options) {
    switch (online::spy::chooseServer(options.spy)) {
        case online::spy::Choice::File: return online::spy::readConfig(options.spy.file);
        case online::spy::Choice::Public: return online::spy::publicConfig();
        case online::spy::Choice::None: break;
    }
    return {};
}
#endif

constexpr char kHelp[] =
    "rerun --data DIR [--saves DIR] [--unlock-all] [--language TAG] [--page NUMBER] [--film NAME] [--keep FILE] [--press PICTURE:KEY,...]\n"
    "      --unlock-all opens all weapons, arenas, characters, looks and films in the menus for this run; no profile keeps it.\n"
    "      --settings FILE takes the window, picture and sound settings from there. Without it they are settings.txt beside the profiles, and with --hidden, --size,\n"
    "      --samples, --rate or --no-vsync the usual ones: then no file is read or written, and no recordings of the last matches are kept.\n"
    "      --later DIR has the PS2 or PS3 version: its five weapons join those of the Xbox version under the Overdrive rules.\n"
    "      --keep writes the recording of the last match, for --replay. --matches DIR has the list of the last matches, also in such a run.\n"
    "      Hidden, --press gives keys: up down left right a b x start help radar view older newer taunt, with a 2 to 4 before it for the other\n"
    "      players and a + (down) or - (up again) before that; +drive: the first player's car goes after the others by itself; load keeps a picture of the arena's loading;\n"
    "      bind:NAME answers a page that asks for a key;\n"
    "      shot keeps this picture too, as FILE-1, FILE-2, ...\n"
    "      --hold xbox,playstation-5,... what the players hold in a hidden run: keyboard xbox playstation-4 playstation-5 nintendo steam-deck steam-controller steam-controller-2026\n"
    "Past the menus, with at least one of these:\n"
    "      [--level NAME] [--mode smacks|race|flags|team-smacks|team-race|pickup] [--teams N] [--player CHARACTER]... [--demo] [--no-computers] [--rules xbox|overdrive] [--seed HEX]\n"
    "      [--record FILE] [--replay FILE] [--skip STEPS] [--view PLAYER]\n"
    "      [--pack NAME] [--state FILE] [--spin DEGREES] [--camera X,Y,Z,TURN,TILT] [--no-outlines] [--no-shadows]\n"
    "      [--look cartoon|plastic|pencil]\n"
    "      [--picture FILE] [--text LINE] [--font NAME] [--press PICTURE:KEY,...] (shot as above)\n"
#ifdef RERUN_LOCAL_PLAY
    "Online menu: with --online, or without --data, on the public WarriorSpy server; never with --hidden. --warriorspy FILE uses a private one instead.\n"
    "      [--original-content] starts the settings of a new room there. --which-server only says which server it would be and ends.\n"
    "Local play: --host 127.0.0.1:PORT or --join 127.0.0.1:PORT [--player CHARACTER] [--same-edition-only] [--original-content] [--online-steps N] [--online-pages]\n"
    "      [--crowd OWN,OTHERS[,LATE]] shows the page of an online room with so many players in this program.\n"
#endif
    "Always:\n"
    "      [--size WxH] [--samples N] [--rate PICTURES] [--no-vsync] [--hidden --screenshot FILE N]\n"
    "      [--hidden --measure N] draws N pictures, --rate (240) of them a second, and prints what they took; the menus' from picture N of --screenshot on.\n"
    "      [--steps-here | --steps-aside] works out the match's steps in the pictures or on a thread of their own, however fast the machine is.\n"
    "      Hidden there is never a sound; the menus' --sound FILE.wav keeps what would be heard until picture N.\n";

bool parse(int argc, char** argv, Options& out) {
    match::MatchSetup& match = out.viewer.match;
    match.level = "dw_DS1_Arena";
    [[maybe_unused]] bool online = false;
    for (int i = 1; i < argc; i++) {
        const std::string name = argv[i];
        const auto next = [&] { return i + 1 < argc ? argv[++i] : ""; };
        for (const char* viewing : {"--level", "--mode", "--player", "--demo", "--no-computers", "--rules", "--teams", "--seed", "--record", "--replay", "--skip", "--view", "--state", "--pack", "--camera", "--picture", "--text"})
            out.viewing |= name == viewing;
        for (const char* shown : {"--hidden", "--size", "--samples", "--rate", "--no-vsync"}) out.ownDisplay |= name == shown;
        if (name == "--data") out.data = paths::fromUtf8(next());
        else if (name == "--online") online = true;
#ifdef RERUN_LOCAL_PLAY
        else if (name == "--host" || name == "--join") {
            if (!out.local.address.empty()) return false;
            out.local.address = next();
            if (out.local.address.empty()) return false;
            out.local.hosting = name == "--host";
            out.viewing = true;
        }
        else if (name == "--warriorspy") out.spy.file = paths::fromUtf8(next());
        else if (name == "--which-server") out.whichServer = true;
        else if (name == "--original-content") out.local.original = true;
        else if (name == "--same-edition-only") out.local.sameEditionOnly = true;
        else if (name == "--online-pages") out.roomPages = true;
        else if (name == "--crowd") {
            std::istringstream words(next());
            size_t at = 0;
            for (std::string word; at < out.crowd.size() && std::getline(words, word, ',');) out.crowd[at++] = std::strtoul(word.c_str(), nullptr, 10);
            if (!out.crowd[0] || out.crowd[0] > 4 || out.crowd[0] + out.crowd[1] + out.crowd[2] > match::kMaxPlayers) return false;
        }
        else if (name == "--online-steps") out.local.steps = static_cast<unsigned>(std::strtoul(next(), nullptr, 10));
#endif
        else if (name == "--later") out.later = paths::fromUtf8(next());
        else if (name == "--saves") out.game.saves = paths::fromUtf8(next());
        else if (name == "--touch") out.game.touch = true;
        else if (name == "--unlock-all") out.game.unlockAll = true;
        else if (name == "--hold") {
            std::istringstream words(next());
            for (std::string word; std::getline(words, word, ',');) {
                const auto family = input::familyOf(word);
                if (!family) return false;
                out.game.hold.push_back(*family);
            }
        }
        else if (name == "--sound") out.game.sound = paths::fromUtf8(next());
        else if (name == "--keep") out.game.keep = paths::fromUtf8(next());
        else if (name == "--matches") out.matches = paths::fromUtf8(next());
        else if (name == "--settings") out.settings = paths::fromUtf8(next());
        else if (name == "--language") out.language = next();
        else if (name == "--page") out.game.page = static_cast<int>(std::strtol(next(), nullptr, 0));
        else if (name == "--film") out.game.film = next();
        else if (name == "--level") match.level = next();
        else if (name == "--mode") {
            const auto event = match::eventNamed(next());
            if (!event) return false;
            match.set(*event);
        } else if (name == "--player") {
            out.viewer.drivers.push_back(std::string("rh_") + next());
        } else if (name == "--demo") match.demo = true;
        else if (name == "--no-computers") match.rules.computerCars = false;
        else if (name == "--rules") {
            match.rules.set = std::string(next()) == "overdrive" ? match::RuleSet::Overdrive : match::RuleSet::Xbox;
            match.rules.smacksToWin = match::Rules::usual(match.rules.set).smacksToWin;
        }
        else if (name == "--teams") match.teamCount = static_cast<uint8_t>(std::strtoul(next(), nullptr, 10));
        else if (name == "--seed") match.seed = static_cast<uint32_t>(std::strtoul(next(), nullptr, 16));
        else if (name == "--record") out.viewer.record = next();
        else if (name == "--replay") out.viewer.replay = next();
        else if (name == "--skip") out.viewer.skip = static_cast<uint32_t>(std::strtoul(next(), nullptr, 10));
        else if (name == "--view") out.viewer.view = std::strtoul(next(), nullptr, 10);
        else if (name == "--state") out.viewer.state = next();
        else if (name == "--pack") out.viewer.pack = next();
        else if (name == "--spin") out.viewer.spin = std::strtof(next(), nullptr);
        else if (name == "--no-outlines") out.viewer.outlines = false;
        else if (name == "--picture") out.viewer.picture = next();
        else if (name == "--text") out.viewer.text = next();
        else if (name == "--press") out.press = next();
        else if (name == "--font") out.viewer.font = next();
        else if (name == "--no-shadows") out.viewer.shadows = false;
        else if (name == "--look") {
            const std::string_view look = next();
            out.viewer.drawing = look == "plastic" ? view::Drawing::Plastic : look == "pencil" ? view::Drawing::Pencil : view::Drawing::Cartoon;
        }
        else if (name == "--no-vsync") out.vsync = false;
        else if (name == "--hidden") out.hidden = true;
        else if (name == "--samples") out.samples = std::atoi(next());
        else if (name == "--measure") out.measure.pictures = std::atoi(next());
        else if (name == "--steps-here") out.steps = play::Steps::Here;
        else if (name == "--steps-aside") out.steps = play::Steps::Aside;
        else if (name == "--rate") out.rate = std::atoi(next());
        else if (name == "--size") {
            if (std::sscanf(next(), "%dx%d", &out.width, &out.height) != 2) return false;
        } else if (name == "--camera") {
            float* c = out.viewer.camera;
            if (std::sscanf(next(), "%f,%f,%f,%f,%f", c, c + 1, c + 2, c + 3, c + 4) != 5) return false;
            out.viewer.hasCamera = true;
        } else if (name == "--screenshot") {
            out.screenshot = paths::fromUtf8(next());
            out.screenshotAt = std::atoi(next());
        } else return false;
    }
#ifdef RERUN_LOCAL_PLAY
    out.spy.hidden = out.hidden, out.spy.folder = !out.data.empty(), out.spy.online = online;
    if (out.whichServer) return true;
    if (out.roomPages) {
        if (out.local.address.empty()) return false;
        out.viewing = false;
    }
#endif
    if (out.rate) out.measure.rate = out.rate;
    out.measure.steps = out.game.steps = out.steps;
    if (match.demo && !out.viewer.drivers.empty()) return false;
    if (!match.demo && out.viewer.drivers.empty()) match.players.emplace_back();
    if (out.data.empty()) out.data = paths::dataFolder(out.hidden);
    return !out.data.empty() && out.width > 0 && out.height > 0 && out.rate >= 0 && (out.screenshot.empty() || out.screenshotAt > 0);
}

view::ViewerInput readInput() {
    view::ViewerInput in;
    const auto axis = [](SDL_Scancode less, SDL_Scancode more) { return static_cast<float>(input::held(more)) - static_cast<float>(input::held(less)); };
    const auto stick = [](float v) { return std::abs(v) > 0.15f ? v : 0.0f; };
    in.right = axis(SDL_SCANCODE_A, SDL_SCANCODE_D);
    in.forward = axis(SDL_SCANCODE_S, SDL_SCANCODE_W);
    in.up = axis(SDL_SCANCODE_Q, SDL_SCANCODE_E);
    in.turn = axis(SDL_SCANCODE_RIGHT, SDL_SCANCODE_LEFT) * 2.0f / kStepsPerSecond;
    in.tilt = axis(SDL_SCANCODE_DOWN, SDL_SCANCODE_UP) * 2.0f / kStepsPerSecond;
    in.fast = input::held(SDL_SCANCODE_LSHIFT) ? 4.0f : 1.0f;
    for (const input::Pad& pad : input::pads()) {
        in.right += stick(pad.axis[SDL_CONTROLLER_AXIS_LEFTX]);
        in.forward -= stick(pad.axis[SDL_CONTROLLER_AXIS_LEFTY]);
        in.up += pad.axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] - pad.axis[SDL_CONTROLLER_AXIS_TRIGGERLEFT];
        in.turn -= stick(pad.axis[SDL_CONTROLLER_AXIS_RIGHTX]) * 3.0f / kStepsPerSecond;
        in.tilt -= stick(pad.axis[SDL_CONTROLLER_AXIS_RIGHTY]) * 3.0f / kStepsPerSecond;
    }
    return in;
}

// True: something else is to be seen, and the last frame says nothing about it
bool change(view::Viewer& viewer, SDL_Scancode key, bool back) {
    switch (key) {
        case SDL_SCANCODE_N: viewer.nextArena(back ? -1 : 1); return true;
        case SDL_SCANCODE_M: viewer.nextMode(); return true;
        case SDL_SCANCODE_C: viewer.nextCar(back ? -1 : 1); return true;
        case SDL_SCANCODE_V: viewer.nextView(); return true;
        case SDL_SCANCODE_H: viewer.showHelp(!viewer.helpShown()); return true;
        default: return false;
    }
}

bool readChanges(view::Viewer& viewer) {
    static std::vector<input::Pad> before;
    const bool back = input::held(SDL_SCANCODE_LSHIFT) || input::held(SDL_SCANCODE_RSHIFT);
    bool changed = false;
    for (const SDL_Scancode key : {SDL_SCANCODE_N, SDL_SCANCODE_M, SDL_SCANCODE_C, SDL_SCANCODE_V, SDL_SCANCODE_H})
        if (input::pressed(key)) changed |= change(viewer, key, back);
    constexpr std::pair<int, SDL_Scancode> kButtons[] = {{SDL_CONTROLLER_BUTTON_A, SDL_SCANCODE_C}, {SDL_CONTROLLER_BUTTON_X, SDL_SCANCODE_N},
                                                         {SDL_CONTROLLER_BUTTON_Y, SDL_SCANCODE_M}, {SDL_CONTROLLER_BUTTON_BACK, SDL_SCANCODE_V},
                                                         {SDL_CONTROLLER_BUTTON_START, SDL_SCANCODE_H}};
    constexpr size_t kAlways = 3;  // from here on also while the pads drive
    const bool driving = viewer.driving();
    for (const input::Pad& pad : input::pads()) {
        const auto old = std::find_if(before.begin(), before.end(), [&](const input::Pad& p) { return p.id == pad.id; });
        for (size_t i = driving ? kAlways : 0; i < std::size(kButtons); i++) {
            const auto& [button, key] = kButtons[i];
            const auto b = static_cast<size_t>(button);
            if (pad.button[b] && (old == before.end() || !old->button[b])) changed |= change(viewer, key, false);
        }
    }
    before = input::pads();
    return changed;
}

int runMeasured(const Options& options, view::Viewer& viewer) {
    viewer.record(options.width, options.height);
    play::Measured match;
    match.step = [&](bool here) { viewer.step({}, {}, here); };
    match.working = [&] { return viewer.working(); };
    match.ready = [&] { return viewer.ready(); };
    match.arrive = [&]() -> const play::RunningMatch& {
        viewer.arrive();
        viewer.record(options.width, options.height);
        return *viewer.match();
    };
    match.show = [](float between) { gpu::Get().SetFraction(between); };
    std::printf("%s, %dx%d, %d samples\n", vk::deviceName().c_str(), options.width, options.height, options.samples);
    if (!play::measure(match, options.measure)) return 1;
    return options.screenshot.empty() || vk::screenshot(options.screenshot) ? 0 : 1;
}

// Pictures at fixed times, the same in each run: picture n (from 0) stands n / rate seconds after the first step
int runHidden(const Options& options, view::Viewer& viewer) {
    const int rate = options.rate ? options.rate : kStepsPerSecond;
    long steps = 0;
    std::map<int, SDL_Scancode> keys;
    std::set<int> shots;  // these pictures too, as FILE-1, FILE-2, ... in the menus' way
    for (std::istringstream in(options.press); in;) {
        int picture = 0;
        std::string key;
        char colon = 0;
        if (!(in >> picture >> colon) || !std::getline(in, key, ',')) continue;
        if (key == "shot") shots.insert(picture);
        else keys[picture] = SDL_GetScancodeFromName(key.c_str());
    }
    int kept = 0;
    for (int picture = 0;; picture++) {
        // Between the steps `newest - 1` and `newest`
        const long parts = static_cast<long>(picture) * kStepsPerSecond, newest = parts / rate + 1;
        while (steps <= newest) {
            if (steps) viewer.step({}), viewer.arrive();
            viewer.record(options.width, options.height);
            steps++;
        }
        if (const auto key = keys.find(picture + 1); key != keys.end() && change(viewer, key->second, false)) viewer.record(options.width, options.height);
        gpu::Get().SetFraction(static_cast<float>(parts % rate) / static_cast<float>(rate));
        if (!vk::frame()) return 1;
        if (shots.contains(picture + 1) && !options.screenshot.empty()) {
            std::filesystem::path name = options.screenshot;
            name.replace_filename(name.stem().string() + "-" + std::to_string(++kept) + name.extension().string());
            if (!vk::screenshot(name)) return 1;
        }
        if (picture + 1 < options.screenshotAt) continue;
        if (!options.screenshot.empty() && !vk::screenshot(options.screenshot)) return 1;
        return viewer.strayed() ? 1 : 0;  // a recording that goes another way
    }
}

int runWindow(const Options& options, view::Viewer& viewer) {
    using Clock = play::Pace::Clock;
    FramePacer pacer;
    int width = 0, height = 0;
    vk::targetSize(&width, &height);
    viewer.record(width, height);
    play::Pace pace(Clock::now(), options.steps);
    float turn = 0, tilt = 0;  // of the mouse, until a step takes it
    const shell::ControlSettings usual;
    play::Controls controls(viewer.players(), usual);
    int pictures = 0;
    bool aside = false;  // the step begun last is worked out on the other thread
    for (;;) {
        pace.picture(Clock::now());
        controls.overdrive = viewer.overdrive();
        input::beginFrame();
        for (SDL_Event event; SDL_PollEvent(&event);) {
            if (event.type == SDL_QUIT) return 0;
            if (event.type == SDL_APP_WILLENTERBACKGROUND || event.type == SDL_APP_DIDENTERFOREGROUND) {
                const bool away = event.type == SDL_APP_WILLENTERBACKGROUND;
                vk::suspend(away);
                controls.drop();
                pace.restart(Clock::now());
            }
            if (window::handleEvent(event)) {
                window::drawableSize(&width, &height);
                vk::resize(width, height);
            }
            if (event.type == SDL_KEYDOWN && event.key.keysym.scancode == SDL_SCANCODE_RETURN && (event.key.keysym.mod & KMOD_ALT) && !event.key.repeat)
                window::toggleFullscreen();
            input::handleEvent(event);
            controls.look();
        }
        if (input::pressed(SDL_SCANCODE_ESCAPE)) return 0;
        if (readChanges(viewer)) {
            vk::targetSize(&width, &height);
            viewer.record(width, height);
            pace.restart(Clock::now());
            controls = play::Controls(viewer.players(), usual);
        }
        if (input::mouse().button[SDL_BUTTON_RIGHT] || input::mouse().button[SDL_BUTTON_LEFT]) turn -= input::mouse().x * 0.003f, tilt -= input::mouse().y * 0.003f;

        pace.held(Clock::now());
        const auto arrive = [&] {
            const bool match = viewer.working();
            viewer.arrive();
            if (match) pace.arrived(viewer.match()->worked(), aside);
            vk::targetSize(&width, &height);
            viewer.record(width, height);
        };
        // Those that are due by now, not while they are worked out: else a machine too slow for them would never get out of here
        const Clock::time_point due = Clock::now();
        while (pace.due(due)) {
            if (viewer.working()) arrive();
            view::ViewerInput in = viewer.driving() ? view::ViewerInput{} : readInput();
            in.turn += turn, in.tilt += tilt;
            turn = tilt = 0;
            viewer.step(in, controls.take(), !(aside = pace.delay() > 0));
            pace.begun();
            if (!viewer.working()) arrive();
        }
        if (viewer.working() && (!aside || (pace.needs(Clock::now()) && viewer.ready()))) arrive();
        gpu::Get().SetFraction(pace.between(Clock::now(), !viewer.working(), pace.delay()));
        if (!vk::frame()) return 1;
        pace.drawn();
        if (!options.screenshot.empty() && ++pictures == options.screenshotAt) return vk::screenshot(options.screenshot) ? 0 : 1;
        if (options.rate) pacer.Wait(options.rate, options.vsync);
    }
}

// The menus' settings: from the file, or those of the command line
void settle(Options& options) {
    shell::RunOptions& game = options.game;
    if (game.saves.empty()) {
        game.saves = paths::profiles();
        // What the program says about itself, beside the launcher's own: for whoever reports a fault
        const auto beside = game.saves.parent_path();
        if (!options.hidden) crash::watch(beside / "game-crash.txt", (std::string("ReRun " RERUN_VERSION " " RERUN_COMMIT ", the game, ") + SDL_GetPlatform()).c_str());
        if (!options.hidden && log::open(beside / "game.log")) {
            const auto name = [](const std::filesystem::path& folder) { return folder.filename().string(); };  // which copies, and nothing of where they are
            log::print("ReRun %s %s, %s, data: %s %s", RERUN_VERSION, RERUN_COMMIT, SDL_GetPlatform(), name(options.data).c_str(), name(options.later).c_str());
        }
    }
    if (!options.settings.empty()) game.machineFile = options.settings;
    else if (!options.ownDisplay) game.machineFile = game.saves / "settings.txt", game.matches = game.saves / "matches";
    if (!options.matches.empty()) game.matches = options.matches;
    game.version = RERUN_VERSION;
    game.data = options.data, game.later = options.later;
    if (!game.machineFile.empty()) game.machine = shell::MachineFile(game.machineFile).load();
    else {
        shell::DisplaySettings& d = game.machine.display;
        d.window = shell::WindowKind::Window, d.vsync = options.vsync, d.samples = options.samples, d.rate = options.rate;
    }
    options.vsync = game.machine.display.vsync, options.samples = game.machine.display.samples;
}

int run(Options& options) {
    std::vector<std::string_view> tags;
    for (const auto& one : Texts::languages()) tags.push_back(one.tag);
    if (!options.viewing) settle(options);
    else if (!options.settings.empty()) {
        const auto display = shell::MachineFile(options.settings).load().display;
        options.viewer.originalLetters = display.originalLetters;
        options.viewer.hdLighting = display.hdLighting;
    }
    auto& game = options.game;
    if (!options.hidden) game.language = chooseLanguage({}, tags);
    if (!options.language.empty()) game.machine.language = Texts::tagOf(options.language);
    else if (!options.hidden && options.settings.empty()) game.machine.language = Texts::tagOf(savedLanguage());
    options.viewer.language = game.machine.language.empty() ? game.language : game.machine.language;
    vk::Options display;
    display.width = options.width, display.height = options.height;
    display.vsync = options.vsync;
    const auto vulkanMissing = [&] {
        if (!options.hidden) program::tell(Texts::without(options.viewer.language, "no_vulkan"));
        return 1;
    };
    if (!vk::there()) return vulkanMissing();
    if (!options.hidden) {
        window::Options w;
        w.mode = window::Mode::Windowed;
        w.width = options.width, w.height = options.height;
        if (const shell::DisplaySettings& d = options.game.machine.display; !options.viewing && d.window != shell::WindowKind::Window)
            w.mode = static_cast<window::Mode>(d.window), w.width = d.width, w.height = d.height, w.monitor = d.monitor;
        if (!window::open(w)) return vulkanMissing();  // SDL asks for it too: without a driver there is no window
        input::open();
        display.window = window::handle();
        window::drawableSize(&display.width, &display.height);
    }
    int result = 1;
    const bool draws = vk::init(display) && vkgpu::init();
    if (draws) {
        log::print("%s", vk::deviceName().c_str());
        vkgpu::Options quality;
        quality.samples = options.samples;
        vkgpu::configure(quality);
        gpu::Get().SetFollowing(true);
        Disc disc(options.data);
        if (!options.later.empty()) disc.addLater(Disc(options.later));
        if (options.viewing) {
            view::ViewerOptions wanted = options.viewer;
            wanted.width = options.width, wanted.height = options.height;
            if (!options.hidden) vk::targetSize(&wanted.width, &wanted.height);
            wanted.help = !options.hidden;
            wanted.samples = std::min(options.samples, vkgpu::maxSamples());
#ifdef RERUN_LOCAL_PLAY
            if (!options.local.address.empty()) {
                auto& local = options.local;
                local.hidden = options.hidden;
                local.screenshot = options.screenshot;
                if (!local.steps && local.hidden) local.steps = options.screenshot.empty() ? 90u : static_cast<unsigned>(options.screenshotAt);
                result = online::localMatch(disc, local, wanted);
            } else
#endif
            {
                const auto viewer = std::make_unique<view::Viewer>(disc, wanted);
                result = options.hidden && options.measure.pictures > 0 ? runMeasured(options, *viewer) : options.hidden ? runHidden(options, *viewer) : runWindow(options, *viewer);
            }
        } else {
            game.hidden = options.hidden, game.rate = options.rate;
            game.width = options.width, game.height = options.height;
            game.measure = options.measure, game.press = options.press, game.screenshot = options.screenshot, game.screenshotAt = options.screenshotAt;
#ifdef RERUN_LOCAL_PLAY
            std::unique_ptr<online::spy::DirectoryOwner> network;
            const auto server = serverOf(options);
            if (server && !options.roomPages && !options.crowd[0])
                network = std::make_unique<online::spy::DirectoryOwner>(*server, disc, game, options.local.original);
            std::unique_ptr<online::LocalRoom> room;
            if (options.roomPages) {
                room = std::make_unique<online::LocalRoom>(disc, options.local, options.viewer);
                game.service = &room->service();
                game.poll = [&](uint64_t ms) { room->poll(ms); };
            }
            std::unique_ptr<online::Crowd> crowd;
            if (options.crowd[0]) {
                crowd = std::make_unique<online::Crowd>(disc, options.crowd[0], options.crowd[1], options.crowd[2]);
                game.service = &crowd->service();
                game.poll = [&](uint64_t ms) { crowd->poll(ms); };
            }
#endif
            result = shell::run(disc, game);
        }
    }
    vkgpu::shutdown();
    vk::shutdown();
    if (!draws) vulkanMissing();
    if (!options.hidden) input::close(), window::close();
    return result;
}

// The log has it already. A player who has started the game without the launcher would see a window go, and nothing else
void tellWhy(const Options& options, const char* key, const std::string& why) {
    log::print("%s", why.c_str());
    if (options.hidden || SDL_getenv("RERUN_UNDER_LAUNCHER")) return;
    std::string language = options.viewer.language;
    if (language.empty()) language = savedLanguage();
    if (language.empty()) {
        std::vector<std::string_view> tags;
        for (const auto& one : Texts::languages()) tags.push_back(one.tag);
        language = chooseLanguage({}, tags);
    }
    program::tell(Texts::fill(Texts::without(language, key), {why}));
}

}  // namespace

int main(int argc, char** argv) {
    program::begin();
    Options options;
    try {
        const bool understood = parse(argc, argv, options);
        // Whoever opens this file instead of the launcher's: only that one knows where the game is
        if (std::error_code error; argc == 1 && (!understood || !std::filesystem::is_directory(options.data, error)) && program::instead("rerun-launcher")) return 0;
        if (!understood) {
            std::fputs(kHelp, stderr);
            return 2;
        }
#ifdef RERUN_LOCAL_PLAY
        if (options.whichServer) {
            const auto server = serverOf(options);
            if (!server) return std::puts("none"), 0;
            const auto& s = server->server;
            const std::string address = s.host.empty() ? std::to_string(s.ip >> 24) + "." + std::to_string(s.ip >> 16 & 255) + "." + std::to_string(s.ip >> 8 & 255) + "." + std::to_string(s.ip & 255) : s.host;
            std::printf("%s %s %s %d %d %d %d %d %s\n", address.c_str(), s.pin.c_str(), s.titleKey.c_str(), s.master, s.nat, s.account, s.chat, s.list, server->relay ? "relay" : "auto");
            return 0;
        }
#endif
        if (std::error_code error; !std::filesystem::exists(options.data, error)) throw FormatError("there is no folder " + options.data.string());
        const int result = run(options);
#ifdef __ANDROID__
        log::print("ends with %d", result);  // nobody sees a program's result there
#endif
        return result;
    } catch (const FormatError& error) {
        tellWhy(options, "stopped_files", error.what());
    } catch (const std::exception& error) {
        tellWhy(options, "stopped", error.what());
    }
    return 1;
}

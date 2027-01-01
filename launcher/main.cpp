// ReRun's launcher: installs the game from the player's own copy, starts it, looks for newer versions
#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>

#ifndef _WIN32
#include <unistd.h>
#endif

#include "app/app.h"
#include "core/http.h"
#include "core/places.h"
#include "core/process.h"
#include "core/report.h"
#include "formats/image.h"
#include "platform/crash.h"
#include "platform/log.h"
#include "platform/paths.h"
#include "platform/program.h"
#include "platform/vk_display.h"
#include "platform/vk_gpu.h"
#include "platform/window.h"
#include "ui/assets.h"
#include "version.h"

namespace fs = std::filesystem;
using namespace rerun;
using namespace rerun::launcher;

namespace {

constexpr char kHelp[] =
    "rerun-launcher                      the launcher\n"
    "rerun-launcher --play               the game at once, without the launcher\n"
    "Without a window:\n"
    "  --install SOURCE                  from a disc image or a folder with its files\n"
    "  --list                            the versions that are installed\n"
    "  --verify [VERSION]                checks their files\n"
    "  --report                          the logs, settings and last recordings in one archive, and where it is\n"
    "  --check-update, --update          looks for a newer ReRun; and puts it in place of this one\n"
    "  --version\n"
    "Pictures of the pages:\n"
    "  --screenshot PAGE FILE [--size WxH] [--language TAG] [--pad KIND] [--calm] [--time SECONDS]\n"
    "  --press \"30:accept,60:down,90:picture\" FOLDER   the launcher itself, hidden, with these at these pictures\n"
    "  --film PAGE,PAGE,... FOLDER PICTURES      60 a second; the next page every 100 pictures\n";

struct Options {
    std::string screenshot, language, pad;
    fs::path file;
    int width = 1280, height = 800, pictures = 0;
    float time = 3;
    bool calm = false;
    std::vector<std::string> film;
    std::string press;
};

// The picture that the pages are drawn into
class Canvas {
public:
    ~Canvas() { let(); }
    void draw(ui::Paint& paint, int width, int height, const std::function<void(float, float)>& page) {
        gpu::Device& device = gpu::Get();
        if (width != width_ || height != height_) {
            let();
            gpu::TextureInfo info;
            info.width = width_ = width, info.height = height_ = height, info.target = info.scene = true;
            colour_ = device.CreateTexture(info, nullptr, "launcher");
            info.format = gpu::Format::Depth;
            depth_ = device.CreateTexture(info, nullptr, "launcher's stencil");
        }
        device.Begin();
        device.SetTarget(colour_, depth_);
        device.SetViewport({0, 0, width, height});
        device.Clear(7, 0xff000000, 1, 0);
        // 800 units high, and at least as wide as a screen of 4:3
        const float unit = std::min(static_cast<float>(height) / 800, static_cast<float>(width) / 1060), tall = static_cast<float>(height) / unit;
        paint.begin(width, height);
        {
            const auto keep = paint.with(ui::Transform::scale(unit, unit) * ui::Transform::move(0, (tall - 800) / 2));
            page(static_cast<float>(width) / unit, unit);
        }
        paint.end();
        device.End(colour_);
    }

private:
    void let() {
        if (colour_) gpu::Get().DestroyTexture(colour_), gpu::Get().DestroyTexture(depth_);
        colour_ = depth_ = 0;
    }
    gpu::Handle colour_ = 0, depth_ = 0;
    int width_ = 0, height_ = 0;
};

// As a player goes through it, without a window: down, up, left, right, accept, back, more; picture writes one; wait lasts until the work on the files is over.
// PLAY only says what it would start
int pressed(const Options& options, App& app, ui::Paint& paint, Canvas& canvas) {
    app.start();
    int picture = 0;
    bool ended = false;
    const auto draw = [&](const ui::Intent& intent) {
        canvas.draw(paint, options.width, options.height, [&](float width, float) { app.frame(intent, width, 1 / 60.0f); });
        picture++;
        if (const auto version = app.takePlay()) {
            const auto args = gameArguments(*version);
            std::printf("play %s", args[1].c_str());
            for (size_t i = 2; i < args.size(); i++) std::printf(" %s", args[i].c_str());
            std::puts("");
        }
        if (app.takeQuit()) std::printf("quit\n"), ended = true;
        if (const auto plan = app.takePlan()) std::printf("update to %s\n", plan->version.c_str()), update::finish(*plan, false), ended = true;
        return vk::frame();
    };
    const std::string all = options.press + ",";
    for (size_t at = 0, end; (end = all.find(',', at)) != std::string::npos; at = end + 1) {
        const std::string one = all.substr(at, end - at), what = one.substr(one.find(':') + 1);
        for (const int until = std::atoi(one.c_str()); picture < until && !ended;)
            if (!draw({})) return 1;
        if (ended) return 0;
        ui::Intent intent;
        intent.y = what == "down" ? 1 : what == "up" ? -1 : 0, intent.x = what == "right" ? 1 : what == "left" ? -1 : 0;
        intent.accept = what == "accept", intent.back = what == "back", intent.more = what == "more", intent.any = true;
        if (what == "wait") {
            for (int i = 0; app.works() && !ended && i < 60 * 600; i++, SDL_Delay(5))
                if (!draw({})) return 1;
        } else if (what == "picture") {
            char name[32];
            std::snprintf(name, sizeof name, "%05d.png", picture);
            if (!vk::screenshot(options.file / name)) return 1;
        } else if (!draw(intent)) return 1;
    }
    return 0;
}

int hidden(const Options& options) {
    net::onlyHere();
    vk::Options display;
    display.width = options.width, display.height = options.height;
    if (!vk::init(display) || !vkgpu::init()) return 1;
    vkgpu::configure({.samples = vkgpu::maxSamples()});
    int result = 0;
    {
        ui::Paint paint;
        ui::Controls controls;
        controls.show(input::familyOf(options.pad).value_or(input::Family::Xbox));
        App app(paint, controls);
        app.pretend(options.language, options.calm);
        Canvas canvas;
        if (!options.press.empty()) result = pressed(options, app, paint, canvas);
        else if (options.film.empty()) {
            app.show(options.screenshot), app.setTime(options.time);
            for (int i = 0; i < 40; i++) {
                canvas.draw(paint, options.width, options.height, [&](float width, float) { app.frame({}, width, i < 38 ? 1 / 30.0f : 0); });
                if (!vk::frame()) return 1;
            }
            result = vk::screenshot(options.file) ? 0 : 1;
        } else {
            app.show(options.film[0]), app.setTime(options.time);
            constexpr int kEach = 100;
            size_t page = 0;
            for (int i = 0; i < options.pictures; i++) {
                ui::Intent intent;
                // Down the signpost, or a little on each page and then to the next one
                if (options.film.size() == 1) intent.y = i % 48 == 40 ? 1 : 0;
                else if (i && i % kEach == 0) app.walk(options.film[++page % options.film.size()]);
                else intent.y = i % kEach == 60 || i % kEach == 78 ? 1 : 0;
                canvas.draw(paint, options.width, options.height, [&](float width, float) { app.frame(intent, width, 1 / 60.0f); });
                char name[32];
                std::snprintf(name, sizeof name, "%05d.png", i);
                if (!vk::frame() || !vk::screenshot(options.file / name)) return 1;
            }
        }
    }
    vkgpu::shutdown(), vk::shutdown();
    return result;
}

int windowed() {
    // The same name as the desktop entry has, so that the window gets its icon
    SDL_setenv("SDL_VIDEO_X11_WMCLASS", "fo.fridinator.ReRun", 0), SDL_setenv("SDL_VIDEO_WAYLAND_WMCLASS", "fo.fridinator.ReRun", 0);
    SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
    const bool whole = inGameMode();
    bool wanted = whole || onDeck() || loadSettings().wholeScreen;
    const auto vulkanMissing = [] {
        Words words;
        words.select(languageFor(loadSettings().language));
        program::tell(words("no_vulkan"));
        return 1;
    };
    if (!vk::there()) return vulkanMissing();
    window::Options w;
    w.mode = wanted ? window::Mode::Borderless : window::Mode::Windowed;
    w.width = 1280, w.height = 800, w.title = "ReRun";
    if (!window::open(w)) return vulkanMissing();  // SDL asks for it too: without a driver there is no window
    [[maybe_unused]] const auto file = ui::asset("icon/256.png");
#ifndef _WIN32  // which takes the small ones out of the program itself
    if (Image icon = readPng({file.data(), file.size()}); !icon.levels.empty()) {  // for desktops that don't go by the entry
        SDL_Surface* picture = SDL_CreateRGBSurfaceWithFormatFrom(icon.levels[0].rgba.data(), static_cast<int>(icon.width()), static_cast<int>(icon.height()), 32, static_cast<int>(icon.width()) * 4, SDL_PIXELFORMAT_RGBA32);
        SDL_SetWindowIcon(window::handle(), picture), SDL_FreeSurface(picture);
    }
#endif
    input::open();
    SDL_setenv("RERUN_UNDER_LAUNCHER", "1", 1);  // the game: we are still there when it ends, and say so
    vk::Options display;
    display.window = window::handle();
    window::drawableSize(&display.width, &display.height);
    if (!vk::init(display) || !vkgpu::init()) return vulkanMissing();
    vkgpu::configure({.samples = std::min(4, vkgpu::maxSamples())});
    std::optional<update::Plan> plan;
    {
        ui::Paint paint;
        ui::Controls controls;
#ifdef __ANDROID__
        controls.touching = true;  // until a button is pressed
#endif
        App app(paint, controls);
        Canvas canvas;
        app.start();
        bool setting = app.settings().wholeScreen;
        using Clock = std::chrono::steady_clock;
        Clock::time_point last = Clock::now(), started;
        ChildProcess game;
        enum class Turn : uint8_t { Ours, Coming, Theirs } turn = Turn::Ours;  // the game's window comes, or is there
        std::optional<SDL_TouchFingerEvent> finger, tap;
        float scroll = 0;
        bool dragging = false;
        for (bool goes = true; goes;) {
            input::beginFrame();
            const bool rests = turn == Turn::Theirs || (turn == Turn::Ours && app.resting());
            SDL_Event event;
            bool any = rests ? SDL_WaitEventTimeout(&event, turn == Turn::Theirs ? 200 : 100) : SDL_PollEvent(&event);
            for (; any; any = SDL_PollEvent(&event)) {
                if (event.type == SDL_QUIT) {
#ifdef __ANDROID__
                    // SDLActivity is waiting to join this thread. No window remains for a confirmation.
                    goes = false;
#else
                    if (turn == Turn::Ours) app.wantsToQuit();
                    else goes = false;
#endif
                }
                if (event.type == SDL_APP_WILLENTERBACKGROUND || event.type == SDL_APP_DIDENTERFOREGROUND) {
                    vk::suspend(event.type == SDL_APP_WILLENTERBACKGROUND);
                    finger.reset(), tap.reset(), scroll = 0;
                }
                if (event.type == SDL_FINGERDOWN) finger = event.tfinger, dragging = false, controls.touching = true;
                if (event.type == SDL_CONTROLLERBUTTONDOWN || event.type == SDL_KEYDOWN || event.type == SDL_MOUSEBUTTONDOWN)
                    controls.touching = false;
                if ((event.type == SDL_FINGERMOTION || event.type == SDL_FINGERUP) && finger && event.tfinger.fingerId == finger->fingerId) {
                    const auto& point = event.tfinger;
                    if (std::abs(point.y - finger->y) > 0.02f || std::abs(point.x - finger->x) > 0.02f) dragging = true;
                    if (dragging) scroll -= point.dy * 24;
                    else if (event.type == SDL_FINGERUP) tap = point;
                    if (event.type == SDL_FINGERUP) finger.reset();
                }
                if (window::handleEvent(event)) {
                    window::drawableSize(&display.width, &display.height);
                    vk::resize(display.width, display.height);
                }
                if (event.type == SDL_KEYDOWN && event.key.keysym.scancode == SDL_SCANCODE_RETURN && (event.key.keysym.mod & KMOD_ALT) && !event.key.repeat && !whole) app.setWholeScreen(!wanted);
                input::handleEvent(event), controls.event(event);
            }
            if (!goes) break;
            if (!whole && turn == Turn::Ours && app.settings().wholeScreen != setting) {
                setting = wanted = app.settings().wholeScreen;
                window::setMode(wanted ? window::Mode::Borderless : window::Mode::Windowed);
            }

            const Clock::time_point now = Clock::now();
            const float dt = std::min(0.1f, std::chrono::duration<float>(now - last).count());
            last = now;
            if (turn != Turn::Ours) {
                if (!game.running()) {
                    // Back from the game: the window is where it was, and what is still held down says nothing
                    if (turn == Turn::Theirs) {
                        if (!whole) SDL_ShowWindow(window::handle());
                        SDL_RaiseWindow(window::handle());
                    }
                    turn = Turn::Ours;
                    controls.forget(), app.gameEnded(game.exitCode());
                    window::drawableSize(&display.width, &display.height), vk::resize(display.width, display.height);
                    continue;
                }
                // Our picture stays until the game has a window of its own over it. In Game Mode it stays below that too: with no window for a moment the player would see Steam
                const auto since = now - started;
                if (turn == Turn::Coming && ((since > std::chrono::milliseconds(300) && !window::hasFocus()) || since > std::chrono::seconds(20))) {
                    turn = Turn::Theirs;
                    if (!whole) SDL_HideWindow(window::handle());
                }
                if (turn == Turn::Theirs) continue;
            }
            if (SDL_GetWindowFlags(window::handle()) & SDL_WINDOW_MINIMIZED) SDL_Delay(50);
            int points = 0, width = 0, height = 0;
            SDL_GetWindowSize(window::handle(), &points, nullptr);
            vk::targetSize(&width, &height);
            if (width > 0 && height > 0) {
                canvas.draw(paint, width, height, [&](float wide, float unit) {
                    ui::Intent intent = controls.read(window::handle(), unit, points > 0 ? static_cast<float>(width) / static_cast<float>(points) : 1, dt);
                    if (tap) {
                        intent.pointer = {tap->x * static_cast<float>(width) / unit, tap->y * static_cast<float>(height) / unit};
                        intent.pointerMoved = intent.click = intent.any = true;
                        tap.reset();
                    }
                    intent.scroll += scroll;
                    scroll = 0;
                    intent.pointer.y -= (static_cast<float>(height) / unit - 800) / 2;
                    if (turn != Turn::Ours) intent = {};
                    app.frame(intent, wide, dt);
                });
                if (!vk::frame()) break;
            }
            if (const auto version = app.takePlay()) {
                std::string error;
                const fs::path program = gameProgram();
                if (program.empty()) app.gameFailed("");
                else if (!game.start(program, gameArguments(*version), &error)) app.gameFailed(error);
                else turn = Turn::Coming, started = now;
            }
            if ((plan = app.takePlan()) || app.takeQuit()) goes = false;
        }
    }
    vkgpu::shutdown(), vk::shutdown(), input::close(), window::close();
    if (plan) update::finish(*plan, true);
    return 0;
}

// ---------------------------------------------------------------- without a window

int installFrom(const fs::path& source) {
    const install::Source found = install::identify(source);
    if (found.status != install::Status::Ok) return std::fprintf(stderr, "not a version of the game that ReRun knows: %s %s\n", textOf(source).c_str(), found.file.c_str()), 1;
    const fs::path to = folderOf(loadSettings(), found.version);
    std::printf("%s to %s\n", std::string(install::versionId(found.version)).c_str(), textOf(to).c_str());
    const install::Result result = install::install(source, to);
    if (result.status != install::Status::Ok) return std::fprintf(stderr, "not installed: status %d %s\n", static_cast<int>(result.status), result.file.c_str()), 1;
    std::printf("%u files written, %u were there\n", result.filesWritten, result.filesKept);
    return 0;
}

int verifyAll(const std::string& only) {
    int out = 0, seen = 0;
    for (const InstalledVersion& one : installedVersions(loadSettings())) {
        const std::string id(install::versionId(one.version));
        if (!only.empty() && id != only) continue;
        seen++;
        const install::Result result = install::verify(one.folder);
        std::printf("%s: %s\n", id.c_str(), result.status == install::Status::Ok ? "all files are in order" : "not in order");
        for (const std::string& file : result.damaged) std::printf("  %s\n", file.c_str());
        if (result.status != install::Status::Ok) out = 1;
    }
    if (!seen) std::fputs("nothing is installed\n", stderr);
    return seen ? out : 1;
}

int updateNow(bool replaces) {
    try {
        const update::Release release = update::fetchLatest();
        const bool newer = update::compareVersions(release.version, update::currentVersion()) > 0;
        std::printf("this is %s, the newest is %s\n", update::currentVersion().c_str(), release.version.c_str());
        if (!newer || !replaces) return 0;
        const update::Plan plan = update::stage(release, update::detectInstall(), {}, nullptr, [](const std::string& line) { log::print("%s", line.c_str()); });
        update::takeResult();  // of an update before this one
        if (update::finish(plan, false)) {  // and the helper still needs the staged files
            std::printf("%s is ready and takes the place of this version as soon as this program has ended. The launcher says at its next start what came of it\n", release.version.c_str());
            return 0;
        }
        update::cleanup(update::detectInstall());
        const auto result = update::takeResult();
        std::printf("%s\n", result && result->ok ? "replaced" : "not replaced");
        return result && result->ok ? 0 : 1;
    } catch (const std::exception& error) {
        return std::fprintf(stderr, "%s\n", error.what()), 1;
    }
}

int playAtOnce() {
    const auto version = versionToPlay(loadSettings());
    const fs::path program = gameProgram();
    if (!version || program.empty()) return windowed();  // which says what is missing
#ifndef _WIN32
    std::vector<std::string> all = gameArguments(*version);
    all.insert(all.begin(), program.string());
    std::vector<char*> argv;
    for (std::string& a : all) argv.push_back(a.data());
    argv.push_back(nullptr);
    execv(argv[0], argv.data());
    return windowed();
#else
    ChildProcess game;
    std::string error;
    if (!game.start(program, gameArguments(*version), &error)) return windowed();
    while (game.running()) SDL_Delay(200);
    return game.exitCode();
#endif
}

int run(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    Options options;
    for (size_t i = 0; i < args.size(); i++) {
        const std::string& a = args[i];
        const auto next = [&] { return i + 1 < args.size() ? args[++i] : std::string(); };
        if (a == "--version") return std::printf("ReRun %s %s\n", kVersion, kCommit), 0;
        else if (a == "--help") return std::fputs(kHelp, stdout), 0;
        else if (a == "--play") return playAtOnce();
        else if (a == "--install") return installFrom(paths::fromUtf8(next()));
        else if (a == "--verify") return verifyAll(next());
        else if (a == "--report") {
            const fs::path file = report::save(loadSettings());
            return file.empty() ? (std::fputs("the report cannot be written\n", stderr), 1) : (std::printf("%s\n", textOf(file).c_str()), 0);
        } else if (a == "--check-update") return updateNow(false);
        else if (a == "--update") return updateNow(true);
        else if (a == "--apply-update") return update::applyMain({args.begin() + static_cast<long>(i), args.end()});
        else if (a == "--list") {
            for (const InstalledVersion& one : installedVersions(loadSettings())) std::printf("%s\t%s\t%s\n", std::string(install::versionId(one.version)).c_str(), one.complete ? "complete" : "unfinished", textOf(one.folder).c_str());
            return 0;
        } else if (a == "--screenshot") options.screenshot = next(), options.file = paths::fromUtf8(next());
        else if (a == "--film") {
            const std::string pages = next() + ",";
            for (size_t at = 0, end; (end = pages.find(',', at)) != std::string::npos; at = end + 1) options.film.push_back(pages.substr(at, end - at));
            options.file = paths::fromUtf8(next()), options.pictures = std::atoi(next().c_str());
        } else if (a == "--press") options.press = next(), options.file = paths::fromUtf8(next());
        else if (a == "--size") {
            if (std::sscanf(next().c_str(), "%dx%d", &options.width, &options.height) != 2 || options.width < 64 || options.height < 64) return std::fputs(kHelp, stderr), 2;
        } else if (a == "--language") options.language = next();
        else if (a == "--pad") options.pad = next();
        else if (a == "--calm") options.calm = true;
        else if (a == "--time") options.time = std::strtof(next().c_str(), nullptr);
        else return std::fputs(kHelp, stderr), 2;
    }
    if (!options.press.empty()) return hidden(options);
    if (!options.screenshot.empty() || !options.film.empty()) {
        const auto& names = App::pageNames();
        for (const std::string& page : options.film.empty() ? std::vector{options.screenshot} : options.film)
            if (std::find(names.begin(), names.end(), page) == names.end()) {
                for (const std::string& name : names) std::fprintf(stderr, "%s ", name.c_str());
                return std::fputc('\n', stderr), 2;
            }
        return hidden(options);
    }
    crash::watch(userFolder() / "launcher-crash.txt", (std::string("ReRun ") + kVersion + " " + kCommit + ", the launcher, " + SDL_GetPlatform()).c_str());
    if (log::open(userFolder() / "launcher.log")) log::print("ReRun %s %s, the launcher, %s", kVersion, kCommit, SDL_GetPlatform());
    return windowed();
}

}  // namespace

int main(int argc, char** argv) {
    program::begin();
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        log::print("%s", error.what());
        return 1;
    }
}

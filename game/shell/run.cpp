#include "shell/run.h"

#ifdef RERUN_SESSION_PAGES
#include <thread>

#include "online/content.h"
#include "online/session/timeline.h"
#include "shell/party_page.h"
#include "shell/rooms.h"
#include "shell/theatre.h"
#endif

#include <SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <set>
#include <sstream>

#include "io/file.h"
#include "pita/parts.h"
#include "platform/audio.h"
#include "platform/frame_pacer.h"
#ifdef RERUN_FRAME_TIMES
#include "platform/frame_times.h"
#endif
#include "platform/input.h"
#include "platform/log.h"
#include "platform/language.h"
#include "platform/vk_display.h"
#include "platform/vk_gpu.h"
#include "platform/window.h"
#include "play/chaser.h"
#include "play/controls.h"
#include "play/pace.h"
#include "play/running_match.h"
#include "shell/devices.h"
#include "shell/film_play.h"
#include "shell/keeper.h"
#include "shell/keyboard.h"
#include "shell/shell.h"
#include "sim_rate.h"
#include "sound/output.h"
#include "play/rumble.h"
#include "view/match_view.h"
#include "view/television.h"

namespace rerun::shell {
namespace {

using AllHands = std::array<Hands, kSeats>;

// Hidden, what the menus ask for is printed too
class Told : public Sounds {
public:
    explicit Told(sound::Output* output) : output_(output) {}
    void play(std::string_view name) override {
        say("sound", name);
        if (output_) output_->play(name);
    }
    void music(std::string_view name) override {
        say("music", name);
        if (output_) output_->music(name);
    }
    void once(std::string_view name, std::string_view after) override {
        say("music", name), say("then", after);
        if (output_) output_->once(name, after);
    }
    void endMusic() override {
        say("music", "off");
        if (output_) output_->endMusic();
    }
    void endEffects(float seconds) override {
        if (output_) output_->endEffects(seconds);
    }
    void from(const LevelData& data) override {
        if (output_) output_->from(data);
    }
    void film(const LevelData& film, std::string_view name, float loudness) override {
        say("film", name);
        if (output_) output_->film(film, name, loudness);
    }

private:
    static void say(const char* kind, std::string_view name) { std::printf("%s %.*s\n", kind, static_cast<int>(name.size()), name.data()), std::fflush(stdout); }
    sound::Output* output_;
};

// A window on a machine without a sound device
struct Silence : Sounds {
    void play(std::string_view) override {}
    void music(std::string_view) override {}
    void once(std::string_view, std::string_view) override {}
    void endMusic() override {}
    void endEffects(float) override {}
    void from(const LevelData&) override {}
    void film(const LevelData&, std::string_view, float) override {}
};

struct Picture {  // a target of the size of the window
    gpu::Handle colour = 0, depth = 0;
    int width = 0, height = 0;
    void size(int w, int h) {
        if (w == width && h == height) return;
        gpu::Device& device = gpu::Get();
        if (colour) device.DestroyTexture(colour), device.DestroyTexture(depth);
        gpu::TextureInfo info;
        info.width = width = w, info.height = height = h;
        info.target = info.scene = true;
        colour = device.CreateTexture(info, nullptr, "picture");
        info.format = gpu::Format::Depth, info.discardDepth = true;
        depth = device.CreateTexture(info, nullptr, "depth");
    }
};

// The menus and the match that they lead to
class Game {
public:
    // `sound`: null when nobody hears it
    Game(const Disc& disc, view::Flat& flat, Shell& shell, Sounds& sounds, sound::Output* sound, const RunOptions& wanted)
        : menus(shell), disc_(disc), flat_(flat), sounds_(sounds), view_(disc, flat), sound_(sound), options_(wanted)
#ifdef RERUN_SESSION_PAGES
        , editions_(disc.edition(), wanted.data, wanted.later)
#endif
    {
        if (!wanted.matches.empty()) keeper_.emplace(wanted.matches);
#ifdef RERUN_SESSION_PAGES
        if (wanted.service) rooms_.emplace(shell.pageContext(), wanted.service, nullptr);
        if (wanted.directory) linked_.emplace(shell.pageContext(), *wanted.directory);
        Replays& replays = shell.state().replays;
        replays.folder = wanted.matches;
        replays.settle = [this] { if (keeper_) keeper_->settle(); };
        replays.plays = [this](const std::string& edition) { return editions_.has(edition); };
#endif
    }

    using Inputs = std::array<match::PlayerInput, kSeats>;  // by the pad

    void finger(const SDL_TouchFingerEvent& finger, Hands& hands) {
        if (screen_.w <= 0 || screen_.h <= 0) return;
        Touch& touch = menus.touch;
        const float x = (finger.x * target_.width - screen_.x) / screen_.w;
        const float y = (finger.y * target_.height - screen_.y) / screen_.h;
        if (finger.type == SDL_FINGERDOWN) menus.state().touchScreen = touch.shown = true;
        if (!touch.shown) return;
        if (!driving()) {
            touch.menu(finger, x, y, hands);
            if (hands.back && menus.state().asked.of != Asked::Of::Nothing) {
                menus.state().asked = {};
                hands.back = false;
            }
            if (hands.tap && menus.inMatch() && !menus.halts() && !watches()) {
                if (menus.scene() && menus.scene()->replayAt(hands.x, hands.y)) hands.again = true;
                else hands.accept = true;
            }
        } else if (finger.type == SDL_FINGERDOWN) {
            const auto tapped = touch.down(finger.fingerId, x, y);
            hands.start |= tapped == Action::Pause;
            hands.view |= tapped == Action::View;
        } else if (finger.type == SDL_FINGERMOTION) touch.move(finger.fingerId, x, y);
        else touch.up(finger.fingerId);
    }

    bool typing() {
#ifdef RERUN_SESSION_PAGES
        if (party_) return party_->typing();
        if (rooms_) return rooms_->typing();
#endif
        return menus.typing() != nullptr;
    }
    bool typeEvent(const SDL_Event& event) {
#ifdef RERUN_SESSION_PAGES
        if (party_) return party_->typeEvent(event);
        if (rooms_) return rooms_->typeEvent(event);
#endif
        auto* keyboard = menus.typing();
        if (!keyboard) return false;
        const auto action = keyboard->event(event);
        if (action == Keyboard::Edit::Submit) menus.submit();
        return action != Keyboard::Edit::Ignore;
    }

    bool driving() const { return (onlinePlay_ && !celebrating()) || menus.driving(); }
    bool celebrating() const {  // the winner's scene of a match over the network
#ifdef RERUN_SESSION_PAGES
        return rooms_ && rooms_->celebrating();
#else
        return false;
#endif
    }
    bool overdrive() const { return (match_ || onlinePlay_) && departure_.setup.rules.overdrive(); }
    bool plays() const { return match_ && !menus.halts(); }
    // A kept match is shown in place of the menus
    bool watches() const {
#ifdef RERUN_SESSION_PAGES
        return theatre_.has_value();
#else
        return false;
#endif
    }
    bool clicks() const {  // the mouse is a finger here
        return watches() || (!roomed() && !match_ && !film_ && menus.page() == PageId::Replays);
    }
    // `x`, `y`: 0 to 1, of the window
    void click(float x, float y, bool pressed, Hands& hands) {
        if (screen_.w <= 0 || screen_.h <= 0 || !clicks()) return;
#ifdef RERUN_SESSION_PAGES
        if (theatre_) theatre_->wake();
#endif
        if (!pressed) return;
        const auto w = static_cast<float>(screen_.w), h = static_cast<float>(screen_.h), scale = std::min(w / 640, h / 480);
        hands.x = (x * static_cast<float>(target_.width) - static_cast<float>(screen_.x) - w / 2) / scale + 320;
        hands.y = (y * static_cast<float>(target_.height) - static_cast<float>(screen_.y) - h / 2) / scale + 240;
        hands.tap = true;
    }
    const play::RunningMatch* match() const { return match_.get(); }

#ifdef RERUN_SESSION_PAGES
    // For the friends and the play time
    void tellDoing() {
        using online::spy::Doing;
        if (!options_.directory || !options_.directory->doing) return;
        Doing now;
        const auto word = [](pita::GameMode mode, match::Variant variant) { return std::string(match::kEventNames[match::eventNumber(mode, variant)]); };
        const auto* service = rooms_ ? rooms_->service() : nullptr;
        if (service && service->state().phase != online::Phase::Joining && service->state().phase != online::Phase::Failed) {
            const auto& state = service->state();
            const bool runs = state.phase == online::Phase::Playing;  // who only watches is in the lobby
            now.state = runs ? Doing::State::Match : Doing::State::Lobby;
            now.mode = word(state.room.settings.mode, state.room.settings.variant), now.place = state.room.settings.arena;
        } else if (match_ && !departure_.setup.demo) {
            now.state = Doing::State::Match;
            now.mode = word(departure_.setup.mode, departure_.setup.variant), now.place = departure_.setup.level;
        }
        options_.directory->doing(std::move(now));
    }
#endif

    // 1/30 s of the menus. A match that plays begins its step with them, `here` or on its own thread; what follows from it comes in arrive()
    void step(const AllHands& all, const Inputs& inputs, bool here = true) {
        arrive();
        if (sound_) {
            const Settings& s = menus.state().settings;
            sound_->setVolumes({s.music, s.effects, s.voices});
            sound_->menuStep();
        }
#ifdef RERUN_SESSION_PAGES
        tellDoing();
        const Shown shown = theatre_ ? theatre_->shown() : party_ ? party_->shown() : rooms_ ? rooms_->shown() : menus.shown();
        const AllHands hands = friends(presses_.take(all, shown));
        if (rooms_) return onlineStep(hands, inputs);
        if (options_.directory && options_.poll) options_.poll(roomTime_);
        if (linked_) linked_->step(false);
        if (theatre_) return watchStep(hands);
        if (party_) return;
#else
        const AllHands hands = presses_.take(all, menus.shown());
#endif
        const auto language = menus.state().machine.language;
        menus.step(hands, match_ && match_->picture().opening.runs);
        const auto& chosen = menus.state().machine.language;
        if (!options_.hidden && language != chosen && !saveLanguage(chosen)) log::print("cannot save language");
        const Shell::Order order = menus.order();
#ifdef RERUN_SESSION_PAGES
        if (std::exchange(menus.state().onlineRequested, false)) {
            linked_.reset();
            rooms_.emplace(menus.pageContext(), nullptr, options_.directory);
            return;
        }
#endif
        ends_ |= order == Shell::Order::End;
        if (std::optional<Shell::FilmWanted> next = menus.film()) return beginFilm(*next);
        if (film_) return stepFilm();
#ifdef RERUN_SESSION_PAGES
        if (const auto file = std::exchange(menus.state().replays.wanted, {})) return void(theatre_.emplace(menus.pageContext(), editions_, *file, options_.hidden));
#endif
        if (std::optional<Departure> next = menus.departure()) {
            departure_ = std::move(*next);
            begin();
            return;
        }
        if (!match_) return;
        switch (order) {
            case Shell::Order::Restart: return begin();
            case Shell::Order::Leave:
                keep();
                if (keeper_) keeper_->ended();
                match_.reset();
                if (sound_) sound_->leave();
                return menus.returned();
            case Shell::Order::End:
            case Shell::Order::None: break;
        }
        constexpr int kWait = static_cast<int>(match::PlayerInput::kTriggersWait) * kStepsPerSecond / 120;
        if (menus.halts()) return void((triggersWait_ = kWait, halted_++));
        match_->halted(std::exchange(halted_, 0));
        std::vector<match::PlayerInput> players(departure_.setup.players.size());
        for (const match::Seat& seat : departure_.seats) players[seat.player] = inputs[static_cast<size_t>(seat.pad)];
        idle(players);
        if (triggersWait_ > 0 && triggersWait_-- > 0)
            for (match::PlayerInput& input : players) input.release(match::PlayerInput::kTriggers);
        for (const match::Seat& seat : departure_.seats) match_->lookFrom(seat.player, menus.state().profiles[static_cast<size_t>(seat.pad)].view);
        match_->begin(players, here);
    }
#ifdef RERUN_SESSION_PAGES
    // The page of the friends, over whatever is open. What it gives back is for the page below
    AllHands friends(const AllHands& hands) {
        auto* directory = options_.directory;
        if (!directory) return hands;
        AllHands none;
        for (size_t i = 0; i < hands.size(); i++) none[i].there = hands[i].there;
        directory->elsewhere = match_ || film_ || theatre_;
        if (directory->called && !match_ && !film_ && !theatre_) {
            directory->called = false;
            if (!rooms_) {
                menus.toMain();
                linked_.reset();
                rooms_.emplace(menus.pageContext(), nullptr, directory);
            }
            party_.reset();
            return none;  // what is pressed was for the page before
        }
        if (rooms_ && (rooms_->playing() || rooms_->loading())) {
            party_.reset();
            return hands;
        }
        sign_.step(menus.pageContext(), *directory, party_.has_value());
        if (party_) {
            if (!rooms_) menus.pageContext().steps++;  // the clock of all pages
            if (party_->step(hands)) party_.reset();
            return none;
        }
        const auto page = menus.page();
        const bool open = rooms_ ? !rooms_->typing() && !directory->user.empty()
                                 : !match_ && !film_ && !theatre_ && !menus.typing() && menus.state().asked.of == Asked::Of::Nothing && page >= PageId::MainMenu && page != PageId::Demo && page != PageId::Saving && directory->available();
        const bool wanted = std::ranges::any_of(hands, [this](const Hands& h) { return h.friends || (h.tap && sign_.at(h.x, h.y)); });
        if (!open || !(wanted || std::exchange(directory->friendsWanted, false))) return hands;
        party_.emplace(menus.pageContext(), *directory, hands);
        return none;
    }
    // 1/30 s of a replay
    void watchStep(const AllHands& hands) {
        menus.pageContext().steps++;  // the clock of all pages
        drawn_ = false;
        theatre_->move(1, [this](const Theatre::Next& next) { present(next); });
        theatre_->step(hands);
        if (theatre_->over()) return watched();
        if (theatre_->opens()) return;
        if (!shows_) {
            shows_ = true;
            const auto& level = theatre_->level();
            departure_.setup = theatre_->setup();
            departure_.seats = {{theatre_->watched(), 0}};
            if (theatre_->disc()->edition() != disc_.edition()) stage_ = std::make_unique<Stage>(theatre_->disc());
            if (spoken_ != menus.language()) spoken_.clear();
            if (stage_) stage_->view.speak(menus.language());
            seen().start(*level, departure_.setup, departure_.seats);
            displaySounds_.start();
            if (television_) television_->rest();
            if (sound_) sound_->enter(*level, theatre_->disc().get());
            theatre_->arenaCanvas = [this] { return stage_ ? Canvas(stage_->flat, stage_->font, stage_->small, *theatre_->level()) : menus.canvasOf(*theatre_->level()); };
        } else if (theatre_->moment() && !drawn_) record(0, true);  // the bar goes on, and who is looked at may be another
    }
    // A step of it has come up
    void present(const Theatre::Next& next) {
        auto& [moment, cut, drawn] = next;
        follow();
        seen().step(moment.picture);
        if (sound_) {
            if (cut) sound_->jumped();
            sound_->paced(theatre_->even());
            const std::vector<size_t> ears{theatre_->watched()};
            std::vector<world::Heard> heard = displaySounds_.step(moment.picture, departure_.setup, ears);
            heard.insert(heard.end(), moment.heard.begin(), moment.heard.end());
            std::vector<world::Spoken> spoken = moment.spoken;
            if (const WinnersScene* scene = theatre_->scene()) {
                heard.insert(heard.end(), scene->heard().begin(), scene->heard().end());
                spoken.insert(spoken.end(), scene->spoken().begin(), scene->spoken().end());
            }
            if (theatre_->quiet()) heard.clear(), spoken.clear();
            sound_->step(moment.picture, heard, spoken, ears, moment.scene > 0);
        }
        if (cut) cut_ = true;
        if (drawn) record(0), drawn_ = true;
    }
    void follow() {
        if (departure_.seats.front().player == theatre_->watched()) return;
        departure_.seats.front().player = theatre_->watched();
        seen().sit(departure_.seats);
        displaySounds_.start();
    }
    void watched() {
        Replays& replays = menus.state().replays;
        if (theatre_->refused() != Refusal::None) replays.refused[replays.last] = {theatre_->refused(), theatre_->edition()};
        gpu::Get().SetFollowing(false);
        if (std::exchange(shows_, false)) {
            if (sound_) sound_->leave();
            menus.music();
        }
        theatre_.reset();
        stage_.reset();
        if (spoken_.empty()) view_.speak(spoken_ = menus.language());
    }
    // An arena of a match over the network is not looked at any more
    void leaveArena() {
        if (!onlineLevel_) return;
        if (sound_) sound_->leave();
        onlineLevel_.reset();
        onlinePlay_ = false, quiet_ = true;
    }
    // The menus' own, which has ended with the arena
    void music() {
        if (std::exchange(quiet_, false)) menus.music();
    }
    void onlineStep(const AllHands& hands, const Inputs& inputs) {
        // The same clock as menu input, including hidden runs. Keep receiving under every page.
        const uint64_t now = ++roomSteps_ * 1000 / kStepsPerSecond;
        const auto elapsed = static_cast<uint32_t>(now - std::exchange(roomTime_, now));
        if (options_.poll) options_.poll(now);
        if (auto* service = rooms_->service()) {
            std::vector<match::PlayerInput> held;
            if (onlinePlay_ && !service->state().local.empty())
                for (const match::Seat& seat : departure_.seats) held.push_back(inputs[static_cast<size_t>(seat.pad)]);
            service->advance(elapsed, held, tempered);
        }
        if (rooms_->step(hands)) {
            if (keeper_) keeper_->ended();
            leaveArena();
            if (options_.directory) {
                rooms_.reset();
                music();
                linked_.emplace(menus.pageContext(), *options_.directory);  // with what has changed there
                menus.open(PageId::MainMenu);
            } else ends_ = true;
            return;
        }
        auto* service = rooms_->service();
        if (rooms_->loading()) {
            try {
                onlineLevel_ = service->load(disc_);
            } catch (const FormatError& error) {
                rooms_->loadFailed(error.what());
                onlinePlay_ = false;
                return;
            }
            if (onlineLevel_) {
                rooms_->loaded();
                const auto& state = service->state();
                departure_.setup = state.setup;
                departure_.seats.clear();
                const auto pads = rooms_->pads();
                for (size_t i = 0; i < state.local.size(); ++i) departure_.seats.push_back({state.local[i], static_cast<int>(pads.at(i))});
                if (departure_.seats.empty() && !state.setup.players.empty()) departure_.seats.push_back({0, 0});
                view_.start(*onlineLevel_, departure_.setup, departure_.seats);
                displaySounds_.start();
                if (sound_) sound_->enter(*onlineLevel_);
                cut_ = rested_ = true;
                if (keeper_) keeper_->begin(about(*onlineLevel_, true, state.local));
            }
        }
        onlinePlay_ = (rooms_->playing() || rooms_->celebrating()) && onlineLevel_ && service->timeline();
        if (!onlinePlay_) {
            if (keeper_ && (!service || !service->timeline())) keeper_->ended();
            if (!service || !service->timeline()) leaveArena();
            // Not between two levels of a tournament
            using online::Phase;
            if (!service || service->state().phase == Phase::Lobby || service->state().phase == Phase::Waiting || service->state().phase == Phase::Failed) music();
            return;
        }
        const auto& timeline = *service->timeline();
        const auto& picture = timeline.picture();
        if (keeper_) keeper_->follow(timeline.recording(), timeline.result(), service->takeCorrections(), timeline.repairs());
        // The steps that were ahead of the old host are gone: another moment, not a way back
        const bool migrating = service->state().migrating;
        if (!std::exchange(migrating_, migrating) && migrating) cut_ = true;
        view_.step(picture);
        const auto& effects = timeline.effects();
        const bool over = timeline.result().over;
        if (effects.advanced) rooms_->celebrate([&] { return menus.canvasOf(*onlineLevel_); }, *onlineLevel_);
        if (sound_ && effects.advanced) {
            std::vector<size_t> ears;
            for (const auto& seat : departure_.seats) ears.push_back(seat.player);
            auto sounds = displaySounds_.step(picture, departure_.setup, ears);
            sounds.insert(sounds.end(), effects.heard.begin(), effects.heard.end());
            auto spoken = effects.spoken;
            if (const WinnersScene* scene = over ? rooms_->scene() : nullptr) {
                sounds.insert(sounds.end(), scene->heard().begin(), scene->heard().end());
                spoken.insert(spoken.end(), scene->spoken().begin(), scene->spoken().end());
            }
            sound_->step(picture, sounds, spoken, ears, over);
        }
    }
#endif

    // How fast the local steps have to follow each other online. Only for a loop that sets `tempered`
    double tempo() const {
#ifdef RERUN_SESSION_PAGES
        if (const auto* service = rooms_ ? rooms_->service() : nullptr) return service->tempo();
#endif
        return 1;
    }
    bool tempered = false;

    bool working() const { return match_ && match_->working(); }  // a step of the match is on its way
    bool ready() const { return match_ && match_->ready(); }
    // It is worked out, or is waited for: pictures lie between it and the one before from now on
    void arrive() {
        if (!working()) return;
        match_->finish();
#ifdef RERUN_FRAME_TIMES
        if (timing) timing->step(match_->worked());
#endif
        if (keeper_ && !departure_.setup.demo) keeper_->follow(match_->recording(), match_->result());
        view_.step(match_->picture());
        menus.watch(match_->result(), match_->deeds(), weapons_);
        menus.celebrate(match_->picture(), *level_);
        if (menus.scene() && menus.scene()->atTable()) match_->showTable();
        listen();
        record(0);
    }

    // What its file says of the match that begins
    match::ReplayAbout about(const LevelData& level, bool online, const std::vector<size_t>& seats) const {
        match::ReplayAbout out;
        out.program = options_.version, out.edition = disc_.edition();
        out.original = level.arenaContent() == ArenaContent::Xbox;
        out.content = online::contentOf(level);
        out.online = online;
        for (const size_t seat : seats) out.seats.push_back(static_cast<uint8_t>(seat));
        out.setup = departure_.setup;
        return out;
    }

    // What was played so far
    void keep() {
        if (keeper_) keeper_->ended();
        if (match_) match_->finish();
        if (!match_ || !match_->steps() || options_.keep.empty()) return;
        const std::vector<uint8_t> file = match::writeRecording(match_->recording());
        if (writeFile(options_.keep, file.data(), file.size())) log::print("%s: %u steps", options_.keep.string().c_str(), match_->steps());
    }

    // The next picture, `ahead` of the last step, 0 to 1
    void show(float ahead) {
#ifdef RERUN_SESSION_PAGES
        if (theatre_ && shows_) {
            theatre_->move(ahead, [this](const Theatre::Next& next) { present(next); });
            if (theatre_->moment()) return gpu::Get().SetFraction(theatre_->between());
        }
#endif
        if (follows()) gpu::Get().SetFraction(ahead);  // between the last two steps
        else record(ahead);
    }
    void size(int width, int height) { target_.size(width, height); }
    bool ends() const { return ends_; }  // the menus have ended the program
    // Another window has the keyboard now. The match waits; a demonstration goes on
    void left() {
        arrive(), menus.pause(-1);
#ifdef RERUN_SESSION_PAGES
        if (theatre_) theatre_->pause();
#endif
    }
    // The pads of who plays, after each step; they rest behind a page (0x39200) and another window
    void shake(play::Motors& motors, bool behind) {
#ifdef RERUN_SESSION_PAGES
        if (onlinePlay_ && !behind) {
            const auto* service = rooms_->service();
            if (service->state().local.empty()) return motors.stop();
            const auto& effects = service->timeline()->effects();
            if (!effects.advanced) return;
            if (std::exchange(rested_, false)) motors.begin();
            motors.step(effects.shaken, departure_.seats, menus.state().machine.controls, menus.state().settings.vibration, static_cast<float>(service->timeline()->steps()) / kStepsPerSecond);
            return;
        }
#endif
        if (!plays() || !match_->steps() || behind || departure_.setup.demo) return motors.stop();
        if (match_->steps() == 1) motors.begin();
        motors.step(match_->shaken(), departure_.seats, menus.state().machine.controls, menus.state().settings.vibration, static_cast<float>(match_->steps()) / kStepsPerSecond);
    }

#ifdef RERUN_SESSION_PAGES
    const WinnersScene* onlineScene() const { return rooms_ ? rooms_->scene() : nullptr; }
#endif

    std::function<void()> onLoading;  // when a picture of it is there
    Shell& menus;
#ifdef RERUN_FRAME_TIMES
    FrameTimes* timing = nullptr;
#endif

private:
    // The device makes the pictures between two steps itself. Not while a demonstration closes: there the view's edges move too
    bool follows() const { return plays() && menus.demoLeft(0).value_or(1) >= 0.5f; }
    view::Television& television() {
        if (!television_) television_ = std::make_unique<view::Television>();
        return *television_;
    }
    void beginFilm(const Shell::FilmWanted& wanted) {
        const auto start = std::chrono::steady_clock::now();
        try {
            if (!tools_) tools_ = std::make_unique<FilmTools>(disc_, flat_, menus.level());
            film_ = std::make_unique<FilmPlay>(*tools_, wanted.name, sounds_);
            if (const gpu::Rect screen = shaped(); menus.state().machine.display.television) television().prepare(screen.w, screen.h);
        } catch (const FormatError& error) {
            log::print("film %s: %s", wanted.name.c_str(), error.what());
            return menus.filmOver();
        }
        const double loading = options_.hidden ? 0 : std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        filmWait_ = std::max(0L, std::lround((static_cast<double>(wanted.after) - loading) * kStepsPerSecond));
    }
    void stepFilm() {
        const bool skip = menus.filmSkipped();
        if (filmWait_ > 0) {  // loaded, still showing the studio logo
            if (!skip) {
                --filmWait_;
                return;
            }
            filmWait_ = 0;
        }
        film_->step(skip && filmRuns_);  // one press ends just what was on screen
        filmRuns_ = true;
        if (!film_->over()) return;
        film_.reset(), filmRuns_ = false;
        if (television_) television_->rest();
        menus.filmOver();
    }
    void begin() {
        gpu::Get().SetFollowing(false);
        keep();
        match_.reset();
        if (sound_) sound_->endMusic();  // the console starts another program here
        loading(0);
        const std::string& level = departure_.setup.level;
        const bool coins = departure_.setup.coins();
        if (!level_ || level != levelName_ || (coins && !level_->hasCoins())) {
            auto data = std::make_unique<LevelData>(disc_.level(level));
            if (coins) disc_.addCoins(*data);
            loading(0.5f);
            view_.start(*data, departure_.setup, departure_.seats);
            level_ = std::move(data), levelName_ = level;
        } else view_.start(*level_, departure_.setup, departure_.seats);
        weapons_ = arenaWeapons(*level_, level, departure_.lockedWeapons);
        // The original's comes from its clock; hidden, every run is the same
        departure_.setup.seed = options_.hidden ? 1 : static_cast<uint32_t>(std::chrono::system_clock::now().time_since_epoch().count());
        match_ = std::make_unique<play::RunningMatch>(*level_, departure_.setup);
        std::vector<size_t> here;
        for (const match::Seat& seat : departure_.seats) here.push_back(seat.player);
        if (keeper_ && !departure_.setup.demo) keeper_->begin(about(*level_, false, here));
        if (keeper_ || !options_.keep.empty()) match_->keep();
        if (departure_.setup.demo) match_->step({});  // there its camera comes with the first step
        view_.step(match_->picture());
        displaySounds_.start();
        loading(1);
        if (television_) television_->rest();
        if (sound_) sound_->enter(*level_), listen();
        idle_ = 0, triggersWait_ = 0, halted_ = 0;
        menus.restarted();
        cut_ = true;
        record(0);
    }
    void listen() {
        if (!sound_) return;
        std::vector<size_t> ears;
        for (const match::Seat& seat : departure_.seats) ears.push_back(seat.player);
        if (departure_.setup.demo) ears = {0};  // its camera
        std::vector<world::Heard> heard(match_->heard().begin(), match_->heard().end());
        std::vector<world::Spoken> spoken(match_->spoken().begin(), match_->spoken().end());
        const std::vector<world::Heard> display = displaySounds_.step(match_->picture(), departure_.setup, ears);
        heard.insert(heard.end(), display.begin(), display.end());
        if (const WinnersScene* scene = menus.scene()) {
            heard.insert(heard.end(), scene->heard().begin(), scene->heard().end());
            spoken.insert(spoken.end(), scene->spoken().begin(), scene->spoken().end());
        }
        sound_->step(match_->picture(), heard, spoken, ears, match_->result().over);
    }
    void loading(float done) {
        gpu::Device& device = gpu::Get();
        device.Begin();
        // The HD version has its television around this page too (0x326d5c)
        television().draw(target_.colour, target_.depth, shaped(), !menus.state().machine.display.television, [&](const gpu::Rect& part) {
            device.SetViewport(part);
            menus.drawLoading(part.w, part.h, done);
        });
        device.End(target_.colour);
        vk::frame();
        if (done == 0.5f && onLoading) onLoading();
    }
    void idle(const std::vector<match::PlayerInput>& players) {
        if (players.empty()) return;
        const bool nothing = std::all_of(players.begin(), players.end(), [](const match::PlayerInput& p) { return p == match::PlayerInput{}; });
        idle_ = nothing ? idle_ + 1 : 0;
        constexpr long kDelay = 1800 * kStepsPerSecond;  // `playerIdleDelay` 0x285e54
        if (idle_ >= kDelay) idle_ = 0, menus.pause(departure_.seats.back().pad);
    }
public:
    bool roomed() const {  // the pages of an online room are open, or its match
#ifdef RERUN_SESSION_PAGES
        return rooms_.has_value();
#else
        return false;
#endif
    }
private:
    // The part of the target with the shape that the player wants, in the middle; black around it
    gpu::Rect shaped() const {
        const DisplaySettings& d = menus.state().machine.display;
        gpu::Rect out{0, 0, target_.width, target_.height};
        if (!d.wide) return out;
        out.w = std::min(out.w, static_cast<int>(std::lround(static_cast<double>(target_.height) * d.wide / d.high)));
        out.h = std::min(out.h, static_cast<int>(std::lround(static_cast<double>(target_.width) * d.high / d.wide)));
        out.x = (target_.width - out.w) / 2, out.y = (target_.height - out.h) / 2;
        return out;
    }
    void whole() {
        gpu::Device& device = gpu::Get();
        device.SetTarget(target_.colour, target_.depth);
        device.SetViewport({0, 0, target_.width, target_.height});
        device.Clear(7, 0xff000000, 1.0f, 0);
    }
    void drawTouch(const world::Picture& picture, const LevelData& level) {
        if (!menus.touch.shown || departure_.seats.empty()) return;
        const auto icon = [&](const pita::Object* object) {
            return object ? flat_.texture(level, pita::pictureOf(*object)) : nullptr;
        };
        const size_t player = departure_.seats.front().player;
        const world::SeenWeapon weapon = player < picture.weapons.size() ? picture.weapons[player] : world::SeenWeapon{};
        const auto* personal = icon(weapon.personal);
        menus.touch.draw(flat_, weapon.pickup ? icon(weapon.pickup) : personal, personal);
    }

    // `again`: the same step of a match once more, with something else over it
    void record(float ahead, bool again = false) {
#ifdef RERUN_FRAME_TIMES
        const auto started = FrameTimes::Clock::now();
#endif
        gpu::Device& device = gpu::Get();
        const bool replay = shows_ && watchedMoment(), loads = watches() && !replay;
        const bool plays = this->plays() || onlinePlay_ || replay, follows = this->follows() || onlinePlay_ || replay;
        device.SetFollowing(follows);
        device.Begin();
        if (again) device.Again();
        if (follows && std::exchange(cut_, false)) device.Cut();
        // The part of the screen that the player has chosen; black around it
        const Settings& s = menus.state().settings;
        const auto of = [](int size, float part) { return static_cast<int>(std::lround(static_cast<float>(size) * part)); };
        const DisplaySettings& d = menus.state().machine.display;
        // With scaling, MatchView clears this target when it returns from the world.
        const gpu::Rect part = shaped();
        const bool film = film_ && filmRuns_;
        // On screens with a room around the television the two logos before the opening are on it as well. HD shows them on the whole of its 16:9
        const bool logo = !film && !match_ && !roomed() && !watches() && (menus.page() == PageId::Publisher || menus.page() == PageId::Studio) && d.television &&
                          view::TelevisionPlan::of(part.w, part.h).kind == view::TelevisionPlan::Kind::Room;
        const bool shows = film || logo;
        if (((!match_ && !onlinePlay_ && !replay) || d.scale == 100) && !shows) whole();
        const gpu::Rect screen{part.x + of(part.w, (1 - s.screen) / 2 + s.screenRight), part.y + of(part.h, (1 - s.screen) / 2 + s.screenDown), of(part.w, s.screen), of(part.h, s.screen)};
        screen_ = screen;
        flat_.originalLetters(d.originalLetters);
        flat_.pictureHeight(screen.h);
        if (stage_) stage_->flat.originalLetters(d.originalLetters), stage_->flat.pictureHeight(screen.h);
        Touch::Use use = Touch::Use::Local;
#ifdef RERUN_SESSION_PAGES
        if (onlinePlay_) use = rooms_->service()->state().local.empty() ? Touch::Use::Watching : Touch::Use::Online;
#endif
        menus.touch.layout(screen.w, screen.h, menus.state().machine.touch, use);
        const int samples = std::min(d.samples, menus.state().ability.samples);
        const auto drawing = static_cast<view::Drawing>(s.look);  // the same three, in the same order
        if (spoken_ != menus.language()) view_.speak(spoken_ = menus.language());
        std::array<view::HudBounds, kSeats> hud{};
        if (match_ || onlinePlay_ || replay) {
            view::MatchView::Look look;
            look.hdLighting = d.hdLighting, look.beside = s.beside;
            look.drawing = drawing, look.halts = !plays, look.samples = samples;
            look.viewAngle = d.view, look.worldScale = static_cast<float>(d.scale) / 100, look.colour = target_.colour, look.depth = target_.depth;
            look.scoreSize = static_cast<float>(d.scoreSize) / 100, look.scoreAspect = d.scoreWide ? static_cast<float>(d.scoreWide) / static_cast<float>(d.scoreHigh) : 0;
            for (const match::Seat& seat : departure_.seats) look.radar.push_back(menus.state().radar[static_cast<size_t>(seat.pad)]);
            look.left = menus.demoLeft(ahead).value_or(1);
            if (driving()) look.touchArea = menus.touch.freeArea();
            if (replay) lookOn(look);
            seen().draw(screen, look, hud);
        }
#ifdef RERUN_SESSION_PAGES
        if (replay) {
            device.SetViewport(screen);
            if (theatre_->scene()) theatre_->scene()->draw(screen.w, screen.h, menus.touch.shown);
            auto& canvas = menus.pageCanvas();
            canvas.size(screen.w, screen.h);
            canvas.buttons = {menus.state().shown};
            canvas.touching = menus.touch.shown;
            theatre_->draw(canvas, menus.pageContext().now());
        } else if (loads) television().draw(target_.colour, target_.depth, part, !d.television, [&](const gpu::Rect& glass) {
            device.SetViewport(glass);
            menus.drawLoading(glass.w, glass.h, theatre_->opened(), theatre_->setup().level);
        });
        else if (rooms_) {
            device.SetViewport(screen);
            if (!onlinePlay_) {
                auto& canvas = menus.pageCanvas();
                canvas.size(screen.w, screen.h);
                canvas.buttons = {menus.state().shown};
                canvas.touching = menus.touch.shown;
                party_ ? party_->draw(canvas) : rooms_->draw(canvas, ahead);
                if (!party_ && options_.directory) sign_.draw(canvas, menus.pageContext(), *options_.directory, false);
            } else if (celebrating()) {
                if (rooms_->scene()) rooms_->scene()->draw(screen.w, screen.h, menus.touch.shown);
            } else if (const auto* service = rooms_->service(); !service->state().local.empty()) {
                drawTouch(service->timeline()->picture(), *onlineLevel_);
            } else if (menus.touch.shown) menus.touch.draw(flat_, nullptr, nullptr);
            if (onlinePlay_) {
                auto& canvas = menus.pageCanvas();
                canvas.size(screen.w, screen.h);
                canvas.buttons = {menus.state().shown};
                canvas.touching = menus.touch.shown;
                rooms_->drawSkip(canvas);
                rooms_->drawNote(canvas, menus.pageContext().now() + static_cast<double>(ahead) / kStepsPerSecond);
            }
        } else
#endif
        if (shows) television().draw(target_.colour, target_.depth, screen, !d.television, [&](const gpu::Rect& glass) {
            if (film) return film_->draw(glass, ahead, samples, drawing, d.hdLighting);
            device.SetViewport(glass);
            menus.draw(glass.w, glass.h, ahead, hud);
        });
        else {
            device.SetViewport(screen);
#ifdef RERUN_SESSION_PAGES
            auto& canvas = menus.pageCanvas();
            if (party_) {
                canvas.size(screen.w, screen.h);
                canvas.buttons = {menus.state().shown};
                canvas.touching = menus.touch.shown;
                party_->draw(canvas);
            } else
#endif
            menus.draw(screen.w, screen.h, ahead, hud);
#ifdef RERUN_SESSION_PAGES
            if (!party_ && !match_ && options_.directory && menus.page() >= PageId::MainMenu) sign_.draw(canvas, menus.pageContext(), *options_.directory, menus.page() == PageId::MainMenu);
#endif
            if (match_ && menus.driving()) drawTouch(match_->picture(), *level_);
        }
        device.End(target_.colour);
#ifdef RERUN_FRAME_TIMES
        if (timing) timing->picture(started);
#endif
    }

    const Disc& disc_;
    view::Flat& flat_;
    Sounds& sounds_;
    view::MatchView view_;
    // For a replay of another installed version: pictures of the same name are others there
    struct Stage {
        explicit Stage(std::shared_ptr<const Disc> from) : disc(std::move(from)), flat(*disc), font(*disc, flat, "CelDamage_16"), small(*disc, flat, "CelDamageS_16"), view(*disc, flat) {}
        std::shared_ptr<const Disc> disc;
        view::Flat flat;
        view::Text font, small;
        view::MatchView view;
    };
    std::unique_ptr<Stage> stage_;
    view::MatchView& seen() { return stage_ ? stage_->view : view_; }
    bool shows_ = false;   // the replay is there, and not its loading
    bool drawn_ = false;   // a picture of it was recorded in this step of the menus
    bool watchedMoment() const {
#ifdef RERUN_SESSION_PAGES
        return theatre_ && theatre_->moment();
#else
        return false;
#endif
    }
    void lookOn(view::MatchView::Look& look) {
#ifdef RERUN_SESSION_PAGES
        look.displays = !theatre_->above(), look.halts = false;
        if (theatre_->takeCut()) gpu::Get().Cut();
        follow();
#endif
    }
    std::string spoken_ = "en";  // view_'s texts
    view::DisplaySounds displaySounds_;
    sound::Output* sound_;
    const RunOptions& options_;
    std::optional<Keeper> keeper_;
    Presses presses_;
    bool onlinePlay_ = false;
    bool rested_ = false;  // the pads have not yet felt anything of this match
#ifdef RERUN_SESSION_PAGES
    std::optional<Rooms> rooms_;
    std::optional<Linked> linked_;  // while there are no rooms
    std::optional<PartyPage> party_;  // over the menus or rooms_
    PartySign sign_;
    std::shared_ptr<const LevelData> onlineLevel_;
    bool quiet_ = false;  // the menus have no music since onlineLevel_
    Editions editions_;
    std::optional<Theatre> theatre_;
    uint64_t roomTime_ = 0, roomSteps_ = 0;
#endif
    bool ends_ = false;
    Picture target_;
    gpu::Rect screen_{};
    Departure departure_;  // of the running match
    std::unique_ptr<LevelData> level_;
    std::string levelName_;
    std::vector<int> weapons_;
    std::unique_ptr<FilmTools> tools_;  // from the first film on
    std::unique_ptr<FilmPlay> film_;
    std::unique_ptr<view::Television> television_;  // from the first thing on that is shown in it
    long filmWait_ = 0;  // steps
    bool filmRuns_ = false;
    std::unique_ptr<play::RunningMatch> match_;  // of level_
    long idle_ = 0;
    int triggersWait_ = 0;  // steps after a page over the match
    uint32_t halted_ = 0;   // steps that such a page has taken
    bool cut_ = false, migrating_ = false;
};

void put(Hands& hands, match::PlayerInput& input, std::string_view key) {
    using match::PlayerInput;
    if (key == "up") hands.up = true;
    else if (key == "down") hands.down = true;
    else if (key == "left") hands.left = true;
    else if (key == "right") hands.right = true;
    else if (key == "a") hands.accept = hands.key = true;
    else if (key == "b") hands.back = true;
    else if (key == "x") hands.again = hands.accept = true;  // as on a pad
    else if (key == "friends") hands.friends = true;
    else if (key == "start") hands.start = hands.done = hands.accept = true;
    else if (key == "help") hands.help = hands.back = hands.again = true;
    else if (key == "radar") hands.radar = true;
    else if (key == "view") hands.view = true;
    else if (key == "older") hands.older = true;
    else if (key == "newer") hands.newer = true;
    if (key == "up") input.thrust = PlayerInput::kFull;
    else if (key == "down") input.reverse = PlayerInput::kFull;
    else if (key == "left") input.turn = PlayerInput::kFull;
    else if (key == "right") input.turn = -PlayerInput::kFull;
    else if (key == "a") input.buttons |= PlayerInput::kWeapon;
    else if (key == "b") input.buttons |= PlayerInput::kPersonalWeapon;
    else if (key == "taunt") input.buttons |= PlayerInput::kTaunt;
    if (key == "a" || key == "b" || key == "start" || key == "help") input.buttons |= PlayerInput::kSkip;
}

// The match that runs, by the clock; with `drive` everybody's pad goes after the others by itself
bool measured(const RunOptions& options, Game& game, bool drive, std::array<play::Chaser, kSeats>& chasers) {
    if (!game.plays()) return log::print("--measure: no match runs in picture %d", options.screenshotAt), false;
    play::Measured match;
    match.step = [&](bool here) {
        AllHands hands;
        Game::Inputs inputs{};
        const size_t players = std::min(kSeats, game.match()->setup().players.size());
        for (size_t p = 0; p < players; p++) {
            hands[p].there = true;
            if (drive) inputs[p] = chasers[p].drive(game.match()->picture(), static_cast<uint32_t>(p));
        }
        game.step(hands, inputs, here);
    };
    match.working = [&] { return game.working(); };
    match.ready = [&] { return game.ready(); };
    match.arrive = [&]() -> const play::RunningMatch& {
        game.arrive();
        return *game.match();
    };
    match.show = [&](float between) { game.show(between); };
    std::printf("%s, %dx%d, %d samples, %zu players here\n", vk::deviceName().c_str(), options.width, options.height, game.menus.state().machine.display.samples, game.match()->setup().players.size());
    return play::measure(match, options.measure);
}

int runHidden(const RunOptions& options, Game& game, sound::Output* sound) {
    Wave heard;
    heard.channels = 2, heard.rate = audio::Mixer::kRate;
    const auto keepSound = [&] {
        if (!sound) return;
        const std::vector<uint8_t> file = writeWav(heard);
        writeFile(options.sound, file.data(), file.size());
    };
    const int rate = options.rate ? options.rate : kStepsPerSecond;
    std::multimap<long, std::string> keys;  // by step: a key goes down for this one step; with a + until the same with a -
    std::set<std::string> held;
    std::set<int> shots;
    const auto beside = [&](const std::string& what) {
        std::filesystem::path name = options.screenshot;
        return name.replace_filename(name.stem().string() + "-" + what + name.extension().string());
    };
    size_t seats = 1;
    for (std::istringstream in(options.press); in;) {
        int picture = 0;
        std::string key;
        char colon = 0;
        if (in >> picture >> colon && std::getline(in, key, ',') && !key.empty()) {
            if (key == "shot") {
                shots.insert(picture);
                continue;
            }
            if (key == "load") {
                game.onLoading = [&] { vk::screenshot(beside("load")); };
                continue;
            }
            keys.emplace(static_cast<long>(picture) * kStepsPerSecond / rate, key);
            const char seat = key[key[0] == '+' || key[0] == '-'];
            if (seat >= '2' && seat <= '4') seats = std::max(seats, static_cast<size_t>(seat - '0'));
        }
    }
    // Without somebody's hands: the Xbox's pictures, unless the settings or the command line name others
    const auto hold = [&] {
        State& state = game.menus.state();
        for (size_t p = 0; p < kSeats; p++) {
            const auto& own = state.profiles[p].buttons;
            state.shownTo[p] = own ? *own : state.machine.controls.buttons ? *state.machine.controls.buttons : p < options.hold.size() ? options.hold[p] : input::Family::Xbox;
        }
        state.shown = state.shownTo[0], state.padShown = state.shown == input::Family::Keyboard ? input::Family::Xbox : state.shown;
    };
    hold();
    game.size(options.width, options.height);
    std::array<play::Chaser, kSeats> chasers;
    bool over = false;
    const auto tellEnd = [&](int picture) {  // and when the run ends in the middle of a match
        const bool now = game.match() && (game.match()->result().over || picture == options.screenshotAt);
        if (std::exchange(over, now) || !now) return;
        const match::MatchResult& result = game.match()->result();
        for (const match::Standing& s : result.standings) log::print("picture %d: %s, character %d: %d points, hit for points %d times", picture, s.player ? "player" : "computer", static_cast<int>(s.character), s.score, s.deaths);
    };
    long steps = 0;
    int kept = 0;
    long scriptDelay = 0;
#ifdef RERUN_SESSION_PAGES
    // A hidden press script may wait for a reply without stopping the match clock.
    auto reached = [&](std::string_view event) {
        const auto* d = options.directory;
        if (event == "mainmenu") return !game.roomed() && game.menus.page() == PageId::MainMenu;
        if (!d || d->busy) return false;
        if (event == "refused") return outdated(d->news);
        if (event == "account") return d->user.empty();
        if (event == "synced") return d->signedIn && !d->syncing && !d->received;
        if (event == "browser") return !d->user.empty() && !d->connected;
        if (event == "avatar") return d->avatar.value_or(avatars::kUsual) != avatars::kUsual;
        if (event == "cards") return d->own.has_value() && d->privacy.has_value();
        if (event == "hosts") return std::ranges::any_of(d->cards, [](const auto& one) { return one.second.here() && one.second.state == online::spy::Card::State::Lobby && !one.second.place.empty(); });
        if (event == "plays") return std::ranges::any_of(d->cards, [](const auto& one) { return one.second.here() && one.second.state == online::spy::Card::State::Match && !one.second.place.empty(); });
        if (event == "listed") return !d->games.empty();
        if (event.starts_with("befriended")) {
            const auto there = std::ranges::count_if(d->company.friends, [](const auto& f) { return f.bond == online::spy::Friend::Bond::Friend && f.doing != online::spy::Friend::Doing::Offline; });
            return std::to_string(there) == event.substr(10);
        }
        if (event == "alone") return d->company.mates.empty();
        if (event == "lost") return d->lost;
        if (event == "invited") return d->company.inviting() != nullptr;
        if (event.starts_with("friends")) return std::to_string(d->company.friends.size()) == event.substr(7);
        if (event.starts_with("party")) return std::to_string(d->company.mates.size()) == event.substr(5);
        if (event.starts_with("busy")) return std::to_string(std::ranges::count(d->company.mates, online::spy::Mate::Stand::Busy, &online::spy::Mate::stand)) == event.substr(4);
        if (!d->connected) return false;
        const auto& state = d->connected->state();
        if (event == "results") return state.phase == online::Phase::Results;
        // The winner's scene takes a press, on any of its pages or with the table
        const WinnersScene* scene = game.onlineScene();
        if (event == "asks") return state.phase == online::Phase::Results && (!scene || scene->listens());
        if (event.starts_with("level")) return state.phase == online::Phase::Playing && event == "level" + std::to_string(state.room.round + 1);
        if (event == "shown") return state.phase == online::Phase::Results && (state.champion || (scene && scene->settled()));
        if (event == "after") return state.phase == online::Phase::Playing ? state.room.round == online::lobby::kDecider : state.phase == online::Phase::Results && state.champion;
        if (event == "champion") return state.phase == online::Phase::Results && state.champion;
        if (event == "playing") return state.phase == online::Phase::Playing;
        if (event == "drives") return state.champion || (state.phase == online::Phase::Playing && !d->connected->timeline()->picture().opening.runs);
        if (event == "lobby") return state.phase == online::Phase::Lobby;
        if (event == "waiting") return state.phase == online::Phase::Waiting;
        if (event == "original") return state.original();
        if (event == "ready") return state.room.allReady();
        if (const auto wanted = match::eventNamed(event)) return match::Event{state.room.settings.mode, state.room.settings.variant} == *wanted;
        return event == std::to_string(state.room.players());
    };

    const auto began = std::chrono::steady_clock::now();
#endif
    for (int picture = 1;; picture++) {
        const long parts = static_cast<long>(picture) * kStepsPerSecond;
        for (; steps < parts / rate; steps++) {
#ifdef RERUN_SESSION_PAGES
            // Two hidden programs must not run down the connection timeout while the other is loading.
            if (options.poll && (options.service || options.directory))
                std::this_thread::sleep_until(began + std::chrono::milliseconds(steps * 1000LL / kStepsPerSecond));
#endif
            game.arrive();
            AllHands hands;
            Game::Inputs inputs{};
            for (size_t p = 0; p < seats; p++) hands[p].there = true;
            const auto press = [&](std::string_view name) {
                size_t seat = 0;
                if (name[0] >= '2' && name[0] <= '4') seat = static_cast<size_t>(name[0] - '1'), name.remove_prefix(1);
                if (name == "touch") game.menus.touch.shown = game.menus.state().touchScreen = true;
                else put(hands[seat], inputs[seat], name);
            };
            const auto [from, to] = keys.equal_range(steps + 1 - scriptDelay);
            Asked& asked = game.menus.state().asked;
            for (auto key = from; key != to; ++key) {
#ifdef RERUN_SESSION_PAGES
                if (key->second == "quit" && options.directory) return keepSound(), 0;
                if (key->second.starts_with("wait:")) {
                    if (!reached(std::string_view(key->second).substr(5))) ++scriptDelay;
                    continue;
                }
#endif
                if (key->second == "photo") shots.insert(picture);
                else if (key->second[0] == '+') held.insert(key->second.substr(1));
                else if (key->second[0] == '-') held.erase(key->second.substr(1));
                else if (key->second.starts_with("bind:")) asked.got = input::sourceOf(std::string_view(key->second).substr(5), asked.of == Asked::Of::Pad);
                else if (key->second.starts_with("award:")) {
                    for (const Achievement& a : achievements())
                        for (size_t p = 0; p < seats && a.id == key->second.substr(6); p++) game.menus.tell(p, a);
                } else press(key->second);
            }
            for (const std::string& key : held) press(key);
            if (held.contains("drive") && game.plays()) inputs[0] = chasers[0].drive(game.match()->picture(), 0);  // the first player's pad goes after the others by itself
#ifdef RERUN_SESSION_PAGES
            // Through the pages after an online match, however many there are
            if (held.contains("on") && steps % kStepsPerSecond == 0 && options.directory && options.directory->connected && options.directory->connected->state().phase == online::Phase::Results) {
                const WinnersScene* scene = game.onlineScene();
                if (!scene || scene->listens()) press("a");
            }
            if (held.contains("drive") && options.directory && options.directory->connected) {
                auto& service = *options.directory->connected;
                const auto& local = service.state().local;
                if (service.state().phase == online::Phase::Playing)
                    for (size_t p = 0; p < std::min(local.size(), kSeats); ++p)
                        inputs[p] = chasers[p].drive(service.timeline()->picture(), static_cast<uint32_t>(local[p]));
            }
#endif
            game.step(hands, inputs, options.steps != play::Steps::Aside);
            hold();
            if (options.steps != play::Steps::Aside) game.arrive();
            if (game.ends()) return log::print("picture %d: the menus end the program", picture), 0;
            tellEnd(picture);
            if (!sound) continue;
            std::array<float, 2 * audio::Mixer::kRate / kStepsPerSecond> part;
            sound->mixer().mix(part.data(), static_cast<int>(part.size() / 2));
            for (const float s : part) heard.samples.push_back(static_cast<int16_t>(std::lround(s * 32767)));
        }
        const bool shot = shots.contains(picture);
        if (!shot && picture < options.screenshotAt && !game.plays()) continue;
        game.show(static_cast<float>(parts % rate) / static_cast<float>(rate));
        if (!vk::frame()) return 1;
        if (picture < options.screenshotAt) {
            if (shot && !vk::screenshot(beside(std::to_string(++kept)))) return 1;
            continue;
        }
        keepSound();
        if (options.measure.pictures > 0) return measured(options, game, held.contains("drive"), chasers) ? 0 : 1;
        return options.screenshot.empty() || vk::screenshot(options.screenshot) ? 0 : 1;
    }
}

// What the window, the display and the disk have of the machine's settings; the pages only write down what is wanted
class Applied {
public:
    Applied(const RunOptions& options, const Ability& ability) : ability_(ability), file_(options.machineFile), applied_(options.machine), saved_(options.machine), wanted_(options.machine) {}

    // Once a picture. A window that jumps with every press while somebody goes through a list helps nobody: it waits for the end of that
    void follow(const Machine& machine) {
        const auto now = std::chrono::steady_clock::now();
        if (machine != wanted_) wanted_ = machine, changed_ = now;
        if (wanted_.display.vsync != applied_.display.vsync) vk::setVsync(wanted_.display.vsync);
        applied_.display.vsync = wanted_.display.vsync;
        if (now - changed_ < std::chrono::milliseconds(700)) return;
        settle();
    }
    void settle() {
        const DisplaySettings &d = wanted_.display, &old = applied_.display;
        const WindowPlan plan = planOf(d, ability_);
        if (static_cast<window::Mode>(plan.kind) != window::mode() || plan != planOf(old, ability_))
            window::configure(static_cast<window::Mode>(plan.kind), plan.size.width, plan.size.height, plan.monitor);
        if (d.samples != old.samples) vkgpu::configure({.samples = d.samples});
        applied_ = wanted_;
        if (wanted_ == saved_) return;
        file_.save(wanted_);
        saved_ = wanted_;
    }

private:
    const Ability& ability_;
    MachineFile file_;
    Machine applied_, saved_, wanted_;
    std::chrono::steady_clock::time_point changed_{};
};

std::atomic<bool> gSilent{false};  // read by the sound device's thread

// Tests of the window's own loop: what somebody would press, as events of the system
class Presser {
public:
    explicit Presser(const std::string& what) {
        for (std::istringstream in(what); in;) {
            long step = 0;
            std::string key;
            char colon = 0;
            if (in >> step >> colon && std::getline(in, key, ',') && !key.empty()) keys_.emplace(step, key);
        }
    }
    void step() { steps_++; }
    void press(bool wait) {  // `wait`: no step is on its way
        for (; !up_.empty() && upAt_ < steps_; up_.pop_back()) key(up_.back(), false);
        for (; !wait && !keys_.empty() && keys_.begin()->first <= steps_; keys_.erase(keys_.begin())) {
            const std::string& name = keys_.begin()->second;
            log::print("step %ld: %s", steps_, name.c_str());
            SDL_Event event{};
            if (name == "quit") event.type = SDL_QUIT, SDL_PushEvent(&event);
            else if (name == "away" || name == "back") {
                event.type = SDL_WINDOWEVENT, event.window.event = name == "away" ? SDL_WINDOWEVENT_FOCUS_LOST : SDL_WINDOWEVENT_FOCUS_GAINED;
                SDL_PushEvent(&event);
            } else if (name[0] == '+' || name[0] == '-') key(name.substr(1), name[0] == '+');
            else key(name, true), up_.push_back(name), upAt_ = steps_;
        }
    }

private:
    static void key(const std::string& name, bool down) {
        SDL_Event event{};
        event.type = down ? SDL_KEYDOWN : SDL_KEYUP;
        event.key.keysym.scancode = SDL_GetScancodeFromName(name.c_str());
        SDL_PushEvent(&event);
    }
    std::multimap<long, std::string> keys_;
    std::vector<std::string> up_;
    long steps_ = 0, upAt_ = 0;
};

int runWindow(const RunOptions& options, Game& game) {
    using Clock = play::Pace::Clock;
    FramePacer pacer;
#ifdef RERUN_FRAME_TIMES
    FrameTimes timings(options.saves);
    game.timing = &timings;
#endif
    play::Controls controls(kSeats, game.menus.state().machine.controls);
    play::Catcher catcher;
    play::Motors motors;
    play::Pace pace(Clock::now(), options.steps);
    game.tempered = true;
    Presser presser(options.press);
    AllHands hands;  // what was down since the last step: a short press between two of them counts
    int pictures = 0;
    Applied applied(options, game.menus.state().ability);
    Machine& machine = game.menus.state().machine;
    Touch& touch = game.menus.touch;
    const Bindings touchBindings = usualPad();
    uint16_t pressed = 0;
    const auto touchInput = [&] {
        // Touch stunt buttons are digital. They reach the end of the axis on the first press.
        const auto before = controls.overdrive ? play::StuntsBefore{0} : std::nullopt;
        return play::fromPad(touch.pad(touchBindings, controls.overdrive), touchBindings, machine.controls.deadZone, before);
    };
    bool behind = false;  // another window has the keyboard
    bool aside = false;   // the step of the match begun last is worked out on the other thread
    const auto finish = [&](int result) {
        SDL_StopTextInput();
        applied.follow(machine), applied.settle();
        return result;
    };
    for (;;) {
        pace.picture(Clock::now());
        if (game.typing() != (SDL_IsTextInputActive() == SDL_TRUE)) {
            if (game.typing()) SDL_StartTextInput();
            else SDL_StopTextInput();
        }
        input::beginFrame();
        presser.press(aside && game.plays() && !game.working());
        controls.overdrive = game.overdrive();
        for (SDL_Event event; SDL_PollEvent(&event);) {
            if (event.type == SDL_QUIT) return finish(0);
            if (event.type == SDL_APP_WILLENTERBACKGROUND || event.type == SDL_APP_DIDENTERFOREGROUND) {
                const bool away = event.type == SDL_APP_WILLENTERBACKGROUND;
                vk::suspend(away);
                controls.drop();
                touch.clear();
                pressed = 0;
                pace.restart(Clock::now());
                hands = {};
                if (away && !behind) game.left();
                behind = away;
                if (away) motors.stop();
            }
            if (window::handleEvent(event)) {
                int width = 0, height = 0;
                window::drawableSize(&width, &height);
                vk::resize(width, height);
            }
            if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_FOCUS_LOST && !std::exchange(behind, true)) game.left();
            if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) behind = false;
            if (event.type == SDL_KEYDOWN && event.key.keysym.scancode == SDL_SCANCODE_RETURN && (event.key.keysym.mod & KMOD_ALT) && !event.key.repeat) {
                window::toggleFullscreen();
                machine.display.window = static_cast<WindowKind>(window::mode());
            }
            const bool typed = !behind && game.typeEvent(event);
            if (event.type == SDL_MOUSEMOTION || (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT)) {
                int wide = 1, high = 1;
                SDL_GetWindowSize(SDL_GetWindowFromID(event.type == SDL_MOUSEMOTION ? event.motion.windowID : event.button.windowID), &wide, &high);
                const bool clicked = event.type == SDL_MOUSEBUTTONDOWN;
                const int x = clicked ? event.button.x : event.motion.x, y = clicked ? event.button.y : event.motion.y;
                if (wide > 0 && high > 0) game.click(static_cast<float>(x) / static_cast<float>(wide), static_cast<float>(y) / static_cast<float>(high), clicked, hands[0]);
            }
            if (input::handleEvent(event, typed) && touch.shown) {
                touch.shown = false;
                touch.clear();
                pressed = 0;
            }
            if (event.type == SDL_FINGERDOWN || event.type == SDL_FINGERMOTION || event.type == SDL_FINGERUP) {
                game.finger(event.tfinger, hands[0]);
                if (game.driving()) pressed |= touchInput().buttons;
            }
            if (typed) continue;
            controls.look();
            catcher.look(game.menus.state().asked);
        }
        gSilent = behind && !machine.soundBehind;
        applied.follow(machine);
        const auto add = [&] {
            if (!catcher.look(game.menus.state().asked)) return play::addHands(hands, machine.controls);
            hands = {};
            for (size_t i = 0; i < hands.size(); i++) hands[i].there = i == 0 || play::padOf(i, machine.controls);
        };
        add();
        lookAtDevices(game.menus.state());
        pace.held(Clock::now());
        int width = 0, height = 0;
        vk::targetSize(&width, &height);
        game.size(width, height);
        // As many pictures as steps: each step as it is, as the original shows it
        const bool everyStep = machine.display.rate == kStepsPerSecond;
        bool stepped = false;
        const auto arrive = [&] {
            game.arrive();
            pace.arrived(game.match()->worked(), aside);
            game.shake(motors, behind);
        };
        // Those that are due by now, not while they are worked out: else a machine too slow for them would never get out of here
        const Clock::time_point due = Clock::now();
        while (pace.due(due)) {
            if (game.working()) arrive();
            Game::Inputs inputs;
            const std::vector<match::PlayerInput> taken = controls.take();
            std::copy(taken.begin(), taken.end(), inputs.begin());
            const bool driving = game.driving();
            if (driving && touch.shown) {
                inputs[0] = play::both(inputs[0], touchInput());
                inputs[0].buttons |= pressed;
            }
            pressed = 0;
            game.step(hands, inputs, !(aside = !everyStep && pace.delay() > 0));
            presser.step();
            if (driving != game.driving()) touch.clear();
            if (game.ends()) return finish(0);
            if (!game.working()) game.shake(motors, behind);  // else when the step is there
            hands = {};
            add();
            pace.begun();
            pace.tempo(game.tempo());
            stepped = true;
        }
        motors.look();
        if (everyStep && !stepped) {
            pacer.WaitUntil(pace.next());
            continue;
        }
        // Only the match is shown later, the menus are not
        const Clock::time_point now = Clock::now();
        if (game.working() && (!aside || (pace.needs(now) && game.ready()))) arrive();
        game.show(everyStep ? 1.0f : pace.between(Clock::now(), !game.working(), game.plays() ? pace.delay() : 0));
#ifdef RERUN_FRAME_TIMES
        const auto submit = Clock::now();
#endif
        if (!vk::frame()) return finish(1);
#ifdef RERUN_FRAME_TIMES
        timings.frame(submit, game.plays(), width, height, machine.display.scale);
#endif
        pace.drawn();
        if (!options.screenshot.empty() && ++pictures == options.screenshotAt) return finish(vk::screenshot(options.screenshot) ? 0 : 1);
        if (everyStep || machine.display.rate == DisplaySettings::kNoLimit) continue;
        // The display's rate is what vsync keeps to by itself, while there is something to show
        const bool vsync = machine.display.vsync && vk::showing();
        const int rate = machine.display.rate ? machine.display.rate : vsync ? 0 : window::refreshRate();
        if (rate) pacer.Wait(rate, vsync);
    }
}

}  // namespace

int run(const Disc& disc, const RunOptions& options) {
    // Hidden, no device is ever opened: what is heard goes into a file, if one is asked for
    std::unique_ptr<sound::Output> output;
    if (!options.hidden || !options.sound.empty()) output = std::make_unique<sound::Output>(disc, options.hidden);
    struct Device {
        ~Device() { audio::close(); }
    };
    std::optional<Device> device;
    if (!options.hidden) {
        // Silent, everything goes on unheard
        const auto mix = [](float* out, int frames, void* mixer) {
            static_cast<audio::Mixer*>(mixer)->mix(out, frames);
            if (gSilent) std::fill_n(out, 2 * static_cast<size_t>(frames), 0.0f);
        };
        if (audio::open(mix, &output->mixer())) device.emplace();
        else output.reset();
    }
    std::unique_ptr<Sounds> alone;
    if (options.hidden) alone = std::make_unique<Told>(output.get());
    else if (!output) alone = std::make_unique<Silence>();
    Sounds& sounds = alone ? *alone : *output;
    view::Flat flat(disc);
    flat.originalLetters(options.machine.display.originalLetters);
    const auto& first = options.machine.language.empty() ? options.language : options.machine.language;
    Shell menus(disc, flat, Storage(options.saves), sounds, options.unlockAll, first);
    menus.state().machine = options.machine;
    menus.touch.shown = menus.state().touchScreen = options.touch;
    Ability& ability = menus.state().ability;
    ability.samples = vkgpu::maxSamples();
#ifdef __ANDROID__
    ability.windows = false;
#endif
    ability.language = options.language;
    if (!options.hidden) {
        menus.state().openLink = window::openLink;
        ability.monitors = window::monitors();
        for (int i = 0; i < ability.monitors; i++) {
            auto& sizes = ability.sizes.emplace_back();
            for (const window::Size& size : window::resolutions(i)) sizes.push_back({size.width, size.height});
        }
    }
#ifdef RERUN_SESSION_PAGES
    menus.state().onlineAvailable = options.directory && options.directory->available();
#endif
    Game game(disc, flat, menus, sounds, output.get(), options);
    if (options.page) menus.open(static_cast<PageId>(options.page));
    if (!options.film.empty()) menus.play(options.film);
    const int result = options.hidden ? runHidden(options, game, output.get()) : runWindow(options, game);
    game.keep();
    return result;
}

}  // namespace rerun::shell

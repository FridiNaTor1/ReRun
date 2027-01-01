// The pages that change how it is played and shown: an event's rules (0x37b70), the options for all (0x37f90), what draws the
// picture (0x26c80), its size on the screen (0x1f350), and ours for the window and the picture in it.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <tuple>
#include <utility>

#include "shell/pages.h"
#include "view/event_texts.h"

namespace rerun::shell {
namespace {

std::string percent(float part) { return std::to_string(std::lrint(part * 100)); }

int nameOf(Look look) { return look == Look::Pencil ? 0xbb : look == Look::Plastic ? 0xba : 0xbe; }

// Several of its lines are turned about: the name in every second two seconds (0x19720). The rule set is ours
class EventSettings : public ListPage {
public:
    explicit EventSettings(Context& context) : ListPage(context, "") {
        const Texts& t = c.texts;
        match::Rules& rules = c.state.rules;
        const std::vector<Choice::Option> yesNo{{t["yes"], 1}, {t["no"], 0}};
        // Yes gives the usual rules back; no is what comes of others
        unlocking_ = &add<Choice>(t["unlock_mode"], 282.0f, 120.0f, [this](int yes) {
            if (!yes) return;
            c.state.usualRules(c.state.mode());
            show();
            select(1);
        });
        const auto number = [&](const std::string& text, int& value, int least, int most, int by) {
            Number& made = add<Number>(text, 282.0f, 160.0f, value, least, most, by);
            made.mostWidth = 310, made.place();
        };
        const match::Variant variant = c.state.which().variant;
        if (c.state.teamsPlay() && c.state.mode() == pita::GameMode::Smacks) number(t[0x86], rules.teamSmacksToWin, 300, 1500, 100);  // the same page there
        else if (variant == match::Variant::Coins) {  // always 52
        } else if (rules.overdrive()) {  // PS2 0x11acf0
            switch (c.state.mode()) {
                case pita::GameMode::Smacks: number(t[0x86], rules.smacksToWin, 100, 1000, 100); break;
                case pita::GameMode::Race: number(t["laps_to_win"], rules.lapsToWin, 2, 20, 1); break;
                case pita::GameMode::Flags: number(t["flag_points_to_win"], rules.flagPointsToWin, 10, 55, 5); break;
            }
        } else if (c.state.mode() == pita::GameMode::Flags) {
            goal_ = &add<Choice>(t[0x7e], 282.0f, 160.0f, [this](int seconds) { c.state.rules.secondsPerFlag = static_cast<float>(seconds); });
        } else if (c.state.mode() == pita::GameMode::Smacks) {
            number(t[0x86], rules.smacksToWin, 300, 1000, 100);
        } else {
            number(t[0x85], rules.gatesToWin, 10, 50, 10);
        }
        difficulty_ = &add<Choice>(t[0x4b], 282.0f, 200.0f, [this](int value) { c.state.difficulty = static_cast<match::Difficulty>(value); });
        computers_ = &add<Choice>(t[0x84], 282.0f, 240.0f, [this](int value) { c.state.rules.computerCars = value != 0; });
        computers_->fill(yesNo, rules.computerCars);
        unlocking_->fill(yesNo, 1);
        ruleSet_ = &add<Choice>(t["rule_set"], 282.0f, 280.0f, [this](int value) {
            match::Rules& now = c.state.rules;
            now.set = static_cast<match::RuleSet>(value);
            now.smacksToWin = match::Rules::usual(now.set).smacksToWin;
            go(PageId::EventSettings);  // the line with the goal is another one
        });
        ruleSet_->shown = kChoosesRuleSet && variant == match::Variant::Usual;  // the others have Overdrive's only
        const float under = ruleSet_->shown ? 40.0f : 0.0f;
        for (const auto& [text, y, page] : {std::tuple{0x82, 280.0f, PageId::Weapons}, std::tuple{0x6f, 320.0f, PageId::EventOptions}}) {
            Button& button = add<Button>(t[text], 317.0f, y + under, [this, to = page] { go(to); });
            button.mostWidth = 240, button.place();
        }
        girder.arrows = false, girder.framed = true;
        girder.icon = std::string(kEventIcons[static_cast<size_t>(c.state.event)]) + "a";
        unlocking_->shown = variant == match::Variant::Usual;  // these open nothing
        show();
        select(1);  // the goal, or the difficulty where that is always the same
    }

protected:
    void onStep() override { show(), ListPage::onStep(); }
    std::string title() const override { return std::lrint(age() * 0.5) & 1 ? c.texts[0x70] : view::eventName(c.texts, c.state.which()); }
    std::string help() const override {
        const Texts& t = c.texts;
        if (unlocking_->shown && !opens()) return t[0x72];
        switch (selected() + (c.state.which().variant == match::Variant::Coins && selected() > 0)) {
            case 0: return t["help_unlock"];
            case 1: return c.goalWords(true);
            case 2: return difficultyWords(t, c.state.difficulty);
            case 3: return t["help_computers"];
            case 4: return t[c.state.rules.overdrive() ? "help_overdrive_rules" : "help_xbox_rules"];
            case 5: return t["help_weapons"];
            default: return t["help_options"];
        }
    }

private:
    bool opens() const { return opensThings(c.state.mode(), c.state.rules, c.state.difficulty); }
    // What stands there follows the rules, whoever changed them
    void show() {
        const Texts& t = c.texts;
        const bool yes = opens();
        unlocking_->set(yes), unlocking_->enabled = !yes;
        if (goal_) goal_->fill({{t[0x3a], -1}, {t[0x3b], 200}, {t[0x3c], 100}, {t[0x3d], 60}}, static_cast<int>(c.state.rules.secondsPerFlag));
        difficulty_->fill({{t[0x37], 0}, {t[0x38], 1}, {t[0x39], 2}}, static_cast<int>(c.state.difficulty));
        computers_->set(c.state.rules.computerCars);
        ruleSet_->fill({{t["overdrive_rules"], static_cast<int>(match::RuleSet::Overdrive)}, {t["xbox_rules"], static_cast<int>(match::RuleSet::Xbox)}}, static_cast<int>(c.state.rules.set));
    }

    Choice *unlocking_, *goal_ = nullptr, *difficulty_, *computers_, *ruleSet_;
};

class Options : public ListPage {
public:
    enum class Of : uint8_t { All, Event, Pause };
    Options(Context& context, Of of) : ListPage(context, ""), of_(of) {
        build();
        select(static_cast<int>(std::ranges::find(items, true, [](const auto& item) { return item->shown; }) - items.begin()));
    }

private:
    Of of_;
    std::string title() const override { return c.texts[0x6f]; }

    void build() {
        const Texts& t = c.texts;
        Settings& s = c.state.settings;
        const bool event = of_ == Of::Event, pause = of_ == Of::Pause;
        const auto to = [this](PageId page) { return [this, page] { go(page); }; };
        const auto says = [&t](const char* key) { return [&t, key] { return t[key]; }; };
        const auto volume = [&](int name, const char* key, float& value) {
            add<Slider>(t[name], kLeft, 0.0f, value, 0.0f, 1.0f, 0.05f).help = [&t, key, &value] { return Texts::fill(t[key], {percent(value)}); };
        };
        // In a match the original has only the volumes and the vibration, which the menus hide (0x3949e). The achievements and the lines about the sound behind other
        // windows, the display and the controls are ours
        entry(add<Button>(t[0xbf], kLeft, 0.0f, to(event ? PageId::EventProgress : PageId::Progress)), !pause, says("help_progress"));
        entry(add<Button>(t["achievements"], kLeft, 0.0f, to(PageId::Awards)), !pause, says("help_achievements"));
        entry(add<Button>(t["replays"], kLeft, 0.0f, to(PageId::Replays)), !pause && !c.state.replays.folder.empty(), says("help_replays"));
        for (size_t p = 0; p < kSeats && !pause; p++) {  // the picture of everybody who has signed in; Just Playing keeps the game's own
            const std::string& name = c.state.profiles[p].name;
            if (!c.state.stored[p] || name == t.quickSave()) continue;
            Choice& avatar = add<Choice>("", kLeft, 0.0f, [this, p](int number) {
                for (size_t same = 0; same < kSeats; same++)
                    if (c.state.stored[same] && c.state.profiles[same].name == c.state.profiles[p].name) c.state.profiles[same].avatar = avatars::valid(number);
            });
            std::vector<Choice::Option> pictures;
            for (size_t i = 1; i <= avatars::kAll.size(); i++) pictures.push_back({capitals(name), static_cast<int>(i), avatarPicture(c.lists, static_cast<int64_t>(i))});
            avatar.fill(std::move(pictures), c.state.profiles[p].avatar);
            avatar.help = says("help_avatar");
        }
        volume(0x7f, "help_music", s.music), volume(0x80, "help_effects", s.effects), volume(0x81, "help_voices", s.voices);
        Choice& vibration = add<Choice>(t["vibration"], kLeft, 0.0f, [this](int on) { c.state.settings.vibration = on != 0; });
        vibration.fill({{t["on"], 1}, {t["off"], 0}}, s.vibration);
        entry(vibration, pause, [&t, &s] { return t[s.vibration ? "help_vibration_on" : "help_vibration_off"]; });
        Choice& behind = add<Choice>(t["sound_behind"], kLeft, 0.0f, [this](int on) { c.state.machine.soundBehind = on != 0; });
        behind.fill({{t["on"], 1}, {t["off"], 0}}, c.state.machine.soundBehind);
        entry(behind, true, says("help_sound_behind"));
        entry(add<Button>(t["display"], kLeft, 0.0f, to(PageId::Display)), true, says("help_display"));
        entry(add<Button>(t["controls"], kLeft, 0.0f, to(PageId::Controls)), true, says("help_controls"));
        Choice& language = add<Choice>(t["language"], kLeft, 0.0f, [this](int v) { c.state.machine.language = v < 0 ? std::string() : Texts::languages()[static_cast<size_t>(v)].tag; });
        std::vector<Choice::Option> spoken{{t["language_system"], -1}};
        int now = -1;
        for (const Texts::Language& l : Texts::languages()) {
            if (l.tag == c.state.machine.language) now = static_cast<int>(spoken.size()) - 1;
            spoken.push_back({l.name, static_cast<int>(spoken.size()) - 1});
        }
        language.fill(std::move(spoken), now);
        entry(language, true, says("help_language"));
        entry(add<Button>(t["adjust_screen"], kLeft, 0.0f, to(event ? PageId::EventAdjustScreen : PageId::AdjustScreen)), !pause, says("help_screen"));
        const Record locks = c.state.locks();
        entry(add<Button>(t[0xb8], kLeft, 0.0f, to(event ? PageId::EventLooks : PageId::Looks)), !pause && (!locks.lookLocked(Look::Plastic) || !locks.lookLocked(Look::Pencil)),
              [&t, &s] { return Texts::fill(t["help_looks"], {t[nameOf(s.look)]}); });
        entry(add<Button>(t["reset_settings"], kLeft, 0.0f, [this] { reset(); }), !pause, says("help_reset"));
        stack(kTop);
    }

private:
    static constexpr float kLeft = 290, kTop = 100;
    static void entry(Item& item, bool shown, std::function<std::string()> help) { item.shown = shown, item.help = std::move(help); }
    void reset() {  // 0x1d1d0
        c.state.usualRules();
        c.state.difficulty = match::Difficulty::ToonPro;
        for (Profile& profile : c.state.profiles) profile.difficulty = match::Difficulty::ToonPro;
        c.state.settings = {};
    }
};

// The port's own: the window and how a match is drawn in it
class Display : public ListPage {
public:
    explicit Display(Context& context) : ListPage(context, context.texts["display"]) {
        const Texts& t = c.texts;
        const auto line = [&](const char* name, const char* help, std::function<void(int)> chosen) -> Choice* {
            Choice& choice = add<Choice>(t[name], kLeft, 0.0f, std::move(chosen));
            choice.help = [&t, help] { return t[help]; };
            return &choice;
        };
        window_ = line("window", "help_window", [this](int v) { d().window = static_cast<WindowKind>(v), show(); });
        monitor_ = line("monitor", "help_monitor", [this](int v) { d().monitor = v, d().width = d().height = 0, show(); });
        monitor_->shown = c.state.ability.monitors > 1;
        resolution_ = line("resolution", "help_resolution", [this](int v) {
            const ScreenSize size = v < 0 ? ScreenSize{} : sizes()[static_cast<size_t>(v)];
            d().width = size.width, d().height = size.height;
        });
        window_->shown = resolution_->shown = c.state.ability.windows;
        aspect_ = line("aspect", "help_aspect", [this](int v) { std::tie(d().wide, d().high) = kShapes[v]; });
        scale_ = line("scale", "help_scale", [this](int v) { d().scale = v; });
        samples_ = line("samples", "help_samples", [this](int v) { d().samples = v; });
        vsync_ = line("vsync", "help_vsync", [this](int v) { d().vsync = v != 0; });
        rate_ = line("rate", "help_rate", [this](int v) { d().rate = v; });
        view_ = line("view", "help_view", [this](int v) { d().view = v; });
        scoreSize_ = line("score_size", "help_score_size", [this](int v) { d().scoreSize = v; });
        scoreShape_ = line("score_width", "help_score_width", [this](int v) { std::tie(d().scoreWide, d().scoreHigh) = kShapes[v]; });
        beside_ = line("two_players", "help_two_players", [this](int v) { c.state.settings.beside = v != 0; });
        lighting_ = line("lighting", "help_lighting", [this](int v) { d().hdLighting = v != 0; });
        films_ = line("films", "help_films", [this](int v) { d().television = v != 0; });
        letters_ = line("lettering", "help_lettering", [this](int v) { d().originalLetters = v != 0; });
        Button& usual = add<Button>(t["usual_display"], kLeft, 0.0f, [this] { c.state.machine.display = D{}, c.state.settings.beside = Settings{}.beside, show(); });
        usual.help = [&t] { return t["help_usual_display"]; };
        show();
        stack(100);
        select(static_cast<int>(std::ranges::find_if(items, [](const auto& item) { return item->shown; }) - items.begin()));
    }

private:
    static constexpr float kLeft = 290;
    // What the shapes are called is the same in every language
    static constexpr std::pair<int, int> kShapes[] = {{0, 0}, {4, 3}, {16, 10}, {16, 9}, {21, 9}, {32, 9}};
    DisplaySettings& d() { return c.state.machine.display; }
    std::vector<ScreenSize> sizes() const {
        const auto& all = c.state.ability.sizes;
        const auto monitor = static_cast<size_t>(c.state.machine.display.monitor);
        return monitor < all.size() ? all[monitor] : std::vector<ScreenSize>{};
    }
    static int shapeOf(int wide, int high) {
        const auto found = std::find(std::begin(kShapes), std::end(kShapes), std::pair{wide, high});
        return found == std::end(kShapes) ? 0 : static_cast<int>(found - std::begin(kShapes));
    }
    // Values from the file that no line offers stay in the list
    static std::vector<Choice::Option> steps(int least, int most, int by, int now) {
        std::vector<Choice::Option> out;
        for (int v = least; v <= most; v += by) {
            if (now > v - by && now < v && now > least) out.push_back({std::to_string(now) + "%", now});
            out.push_back({std::to_string(v) + "%", v});
        }
        return out;
    }
    void show() {
        const Texts& t = c.texts;
        const D& now = c.state.machine.display;
        const auto& ability = c.state.ability;
        window_->fill({{t["window_window"], 0}, {t["window_borderless"], 1}, {t["window_full"], 2}}, static_cast<int>(now.window));
        std::vector<Choice::Option> options;
        for (int i = 0; i < ability.monitors; i++) options.push_back({std::to_string(i + 1), i});
        monitor_->fill(options, now.monitor);
        options = {{t["automatic"], -1}};
        int size = -1;
        const std::vector<ScreenSize> all = sizes();
        for (size_t i = 0; i < all.size(); i++) {
            options.push_back({std::to_string(all[i].width) + "x" + std::to_string(all[i].height), static_cast<int>(i)});
            if (all[i].width == now.width && all[i].height == now.height) size = static_cast<int>(i);
        }
        resolution_->fill(options, size);
        resolution_->enabled = now.window == WindowKind::FullScreen;
        for (const auto& [choice, first, value] : {std::tuple{aspect_, "automatic", shapeOf(now.wide, now.high)}, std::tuple{scoreShape_, "score_edges", shapeOf(now.scoreWide, now.scoreHigh)}}) {
            options = {{t[first], 0}};
            for (int i = 1; i < static_cast<int>(std::size(kShapes)); i++) options.push_back({std::to_string(kShapes[i].first) + ":" + std::to_string(kShapes[i].second), i});
            choice->fill(options, value);
        }
        scale_->fill(steps(50, 200, 10, now.scale), now.scale);
        options = {{t["off"], 1}};
        for (int i = 2; i <= ability.samples; i *= 2) options.push_back({std::to_string(i) + "x", i});
        samples_->fill(options, std::min(now.samples, ability.samples));
        vsync_->fill({{t["on"], 1}, {t["off"], 0}}, now.vsync);
        options = {{t["rate_display"], 0}};
        for (const int rate : {30, 60, 90, 120, 144, 165, 240}) options.push_back({std::to_string(rate), rate});
        options.push_back({t["rate_unlimited"], D::kNoLimit});
        if (std::none_of(options.begin(), options.end(), [&](const Choice::Option& o) { return o.value == now.rate; })) options.push_back({std::to_string(now.rate), now.rate});
        rate_->fill(options, now.rate);
        view_->fill(steps(80, 130, 5, now.view), now.view);
        beside_->fill({{t["players_beside"], 1}, {t["players_above"], 0}}, c.state.settings.beside);
        lighting_->fill({{"HD", 1}, {t["lighting_original"], 0}}, now.hdLighting);
        films_->fill({{t["films_television"], 1}, {t["films_plain"], 0}}, now.television);
        letters_->fill({{t["lettering_new"], 0}, {t["lettering_original"], 1}}, now.originalLetters);
        scoreSize_->fill(steps(50, 150, 10, now.scoreSize), now.scoreSize);
    }

    using D = DisplaySettings;
    Choice *window_, *monitor_, *resolution_, *aspect_, *scale_, *samples_, *vsync_, *rate_, *view_, *scoreSize_, *scoreShape_, *beside_, *lighting_, *films_, *letters_;
};

class Looks : public ListPage {
public:
    explicit Looks(Context& context) : ListPage(context, context.texts[0xb8]) {
        float y = 100;
        const Record locks = c.state.locks();
        for (const Look look : {Look::Cartoon, Look::Plastic, Look::Pencil}) {
            add<Button>(Texts::fill(c.texts[0xb9], {c.texts[nameOf(look)]}), 290.0f, y, [this, look] { c.state.settings.look = look; }).enabled = !locks.lookLocked(look);
            y += 40;
        }
        select(0);
    }

protected:
    std::string help() const override { return Texts::fill(c.texts["help_look"], {c.texts[nameOf(c.state.settings.look)]}); }
};

// First the size, then the place (0x1f350, moves 0x18790, presses 0x18930, picture 0x1f410)
class AdjustScreen : public Page {
public:
    explicit AdjustScreen(Context& context) : Page(context), before_(context.state.settings) { middle(); }
    void draw(Canvas& canvas, double now) const override {
        const Settings& s = c.state.settings;
        canvas.background(colour::kWhite);
        canvas.picture("screentest", 0, 0, 640, 480, {.colour = colour::kWhite});
        std::string line;
        if (!moves_) {
            char scale[16];
            std::snprintf(scale, sizeof scale, "%.2f", static_cast<double>(s.screen));
            line = Texts::fill(c.texts[0x4e], {scale});
        } else line = Texts::fill(c.texts[0x4f], {std::to_string(std::lrint(s.screenRight * 640)), std::to_string(std::lrint(s.screenDown * 480))});
        canvas.text(line, colour::kBlack, 247, 140, {.scale = 1, .maxWidth = 410 - 247});
        drawHint(canvas, now, 440, 415, 1, c.texts["accept"], Pad::A, {.colour = colour::kBlack, .edge = false});
        drawHint(canvas, now, 56, 415, 1, c.texts["back"], Pad::B, {.colour = colour::kBlack, .edge = false});
    }

protected:
    void onMove(size_t, int way, bool vertical) override {
        Settings& s = c.state.settings;
        bool more = true;
        if (!moves_) {
            const float to = s.screen * (way > 0 ? 1.01f : 0.990099f);
            s.screen = std::clamp(to, 0.85f, 1.0f);
            more = s.screen == to;
        } else {
            float& place = vertical ? s.screenDown : s.screenRight;
            const float to = place + (way > 0 ? -0.01f : 0.01f), most = (1 - s.screen) * 0.5f;
            place = std::clamp(to, -most, most);
            more = place == to;
        }
        c.sounds.play(more ? "interfacescroll" : "interfaceerr");
    }
    void onPress(size_t, bool accept) override {
        if (accept == moves_) {
            if (!accept) c.state.settings = before_;
            finish(accept ? Result::Accept : Result::Back);
            c.sounds.play("interfacepageturn");
            return;
        }
        moves_ = accept;
        if (!accept) middle();
        c.sounds.play(accept ? "interfaceselect" : "interfacebackup");
    }

private:
    void middle() { c.state.settings.screenRight = c.state.settings.screenDown = 0; }
    Settings before_;
    bool moves_ = false;
};

}  // namespace

std::unique_ptr<Page> makeEventSettings(Context& context) {
    auto page = std::make_unique<EventSettings>(context);
    page->back = PageId::Event;
    return page;
}

std::unique_ptr<Page> makeOptions(Context& context, bool event) {
    auto page = std::make_unique<Options>(context, event ? Options::Of::Event : Options::Of::All);
    page->back = event ? PageId::EventSettings : PageId::MainMenu;
    return page;
}

std::unique_ptr<Page> makePauseOptions(Context& context) {
    auto page = std::make_unique<Options>(context, Options::Of::Pause);
    page->back = PageId::Pause;
    return page;
}

std::unique_ptr<Page> makeDisplay(Context& context, PageId from) {
    auto page = std::make_unique<Display>(context);
    page->back = from;
    return page;
}

std::unique_ptr<Page> makeLooks(Context& context, bool event) {
    auto page = std::make_unique<Looks>(context);
    page->back = event ? PageId::EventOptions : PageId::Options;
    return page;
}

std::unique_ptr<Page> makeAdjustScreen(Context& context, bool event) {
    auto page = std::make_unique<AdjustScreen>(context);
    page->next = page->back = event ? PageId::EventOptions : PageId::Options;
    return page;
}

}  // namespace rerun::shell

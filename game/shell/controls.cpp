// Ours: what the keys and the pads do. The page for all of it, one for the keys and the mouse, one for the pads, and the one that shows what does what on the
// device that is used right now, in place of the original's picture of its pad.
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

#include "prompts/label_routes.h"
#include "prompts/prompts.h"
#include "shell/pages.h"

namespace rerun::shell {

std::string nameOf(const Texts& t, Action action) {
    constexpr std::array<const char*, kActions> kNames{"pad_ahead", "pad_reverse", "steer_left", "steer_right", "nose_up", "nose_down", "pad_weapon",
                                                       "pad_personal", "pad_taunt", "pad_horn", "pad_radar", "pad_layout", "pad_pause", "pad_view", "stunt_up", "stunt_down",
                                                       "stunt_left", "stunt_right", "boost"};
    std::string out = t[kNames[static_cast<size_t>(action)]];
    std::replace(out.begin(), out.end(), '\n', ' ');
    return out;
}

namespace {

constexpr float kLeft = 290;

// Its name where it has no picture, in the player's language as far as there is one
std::string nameOf(const Texts& t, Source source) {
    std::string key = "name_" + input::wordOf(source);
    for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const std::string& name = t[key];
    return name.empty() ? input::nameOf(source) : name;
}

// A key's or button's picture about a place, or its name
void drawSource(Canvas& canvas, const Texts& t, Source source, input::Family family, float x, float y, float half, Argb colour) {
    if (!source) return;
    if (const bool more = source.kind == Source::Kind::More; (more || source.kind == Source::Kind::Less) && source.code < SDL_CONTROLLER_AXIS_TRIGGERLEFT) {
        // A stick, and beside it where it goes; the original's arrow points to the left
        const bool high = source.code == SDL_CONTROLLER_AXIS_LEFTY || source.code == SDL_CONTROLLER_AXIS_RIGHTY;
        constexpr float kTurns[] = {0, 3.1415927f, 1.5707963f, -1.5707963f};
        const float side = high || more ? half : -half;
        canvas.turned("eveset-arrow-on", x + side * 0.8f, y, half * 0.4f, half * 0.5f, {.part = {0.21875f, 0.203125f, 0.765625f, 0.875f}, .turn = kTurns[2 * high + more]});
        canvas.button(source, family, x - side * 0.25f, y, half * 0.8f, colour);
        return;
    }
    if (canvas.button(source, family, x, y, half, colour)) return;
    const std::string name = nameOf(t, source);
    const float scale = 0.6f, wide = canvas.textSize(name, scale, true)[0], most = 2 * half + 8;
    canvas.text(name, colour, x, y - 13, {.scale = scale, .centred = true, .wide = std::min(1.0f, most / std::max(wide, 1.0f)), .small = true});
}

class Controls : public ListPage {
public:
    Controls(Context& context, bool inMatch) : ListPage(context, context.texts["controls"]) {
        const Texts& t = c.texts;
        const auto choice = [&](const char* name, const char* help, std::function<void(int)> chosen) {
            Choice& item = add<Choice>(t[name], kLeft, 0.0f, std::move(chosen));
            item.help = [&t, help] { return t[help]; };
            return &item;
        };
        const auto button = [&](const char* name, const char* help, std::function<void()> does) {
            add<Button>(t[name], kLeft, 0.0f, std::move(does)).help = [&t, help] { return t[help]; };
        };
        button("view_controls", "help_view_controls", [this] { go(PageId::PadLayout); });
        button("keys", "help_keys", [this] { go(PageId::KeyPlaces); });
        button("pad", "help_pad", [this] { go(PageId::PadPlaces); });
        // Each player's own, kept in his profile; before anybody has signed in one for whoever comes
        for (size_t p = 0; p < kSeats; p++) {
            if (!c.state.characters[p] || !c.state.pads[p]) continue;
            Choice* row = choice("buttons", "help_buttons_player", [this, p](int v) {
                c.state.profiles[p].buttons = familyOf(v);
                if (v < 0) settings().buttons.reset();  // else it would still not follow what he holds
            });
            row->text += " " + std::to_string(p + 1) + "P";
            buttons_.push_back({row, p});
        }
        if (buttons_.empty()) buttons_.push_back({choice("buttons", "help_buttons", [this](int v) { settings().buttons = familyOf(v); }), kSeats});
        deadZone_ = choice("dead_zone", "help_dead_zone", [this](int v) { settings().deadZone = v; });
        vibration_ = choice("vibration", "", [this](int v) { c.state.settings.vibration = v != 0; });
        vibration_->help = [this, &t] { return t[c.state.settings.vibration ? "help_vibration_on" : "help_vibration_off"]; };
        keyboard_ = choice("keyboard", "help_keyboard", [this](int v) { settings().keyboardAlone = v != 0; });
        keyboard_->enabled = !inMatch;  // everybody would have another one's pad
        if (c.state.touchScreen) {
            size_ = choice("touch_size", "help_touch_size", [this](int v) { c.state.machine.touch.size = v; });
            opacity_ = choice("touch_opacity", "help_touch_opacity", [this](int v) { c.state.machine.touch.opacity = v; });
            left_ = choice("touch_left", "help_touch_left", [this](int v) { c.state.machine.touch.leftHanded = v != 0; });
            inset_ = choice("touch_inset", "help_touch_inset", [this](int v) { c.state.machine.touch.inset = v; });
            lift_ = choice("touch_lift", "help_touch_lift", [this](int v) { c.state.machine.touch.lift = v; });
        }
        button("usual_controls", "help_usual_controls", [this, inMatch] {
            const bool alone = settings().keyboardAlone;
            settings() = {};
            c.state.machine.touch = {};
            if (inMatch) settings().keyboardAlone = alone;
            for (const auto& [row, p] : buttons_)
                if (p < kSeats) c.state.profiles[p].buttons.reset();
            c.state.settings.vibration = Settings{}.vibration;
            show();
        });
        show();
        stack(100);
        select(0);
    }

private:
    ControlSettings& settings() { return c.state.machine.controls; }
    static std::optional<input::Family> familyOf(int v) { return v < 0 ? std::nullopt : std::optional(static_cast<input::Family>(v)); }
    void show() {
        const Texts& t = c.texts;
        const ControlSettings& now = settings();
        constexpr std::array<const char*, input::kFamilies.size()> kNames{"buttons_keyboard", "buttons_xbox", "buttons_playstation4", "buttons_playstation5", "buttons_nintendo", "buttons_deck", "buttons_steam", "buttons_steam_2026"};
        std::vector<Choice::Option> families{{t["automatic"], -1}};
        for (size_t i = 0; i < kNames.size(); i++) families.push_back({t[kNames[i]], static_cast<int>(i)});
        for (const auto& [row, p] : buttons_) {
            const auto own = p < kSeats && c.state.profiles[p].buttons ? c.state.profiles[p].buttons : now.buttons;
            row->fill(families, own ? static_cast<int>(*own) : -1);
        }
        std::vector<Choice::Option> zones;
        for (int v = 0; v <= 40; v++)
            if (v % 5 == 0 || v == now.deadZone) zones.push_back({std::to_string(v) + "%", v});
        deadZone_->fill(std::move(zones), now.deadZone);
        vibration_->fill({{t["on"], 1}, {t["off"], 0}}, c.state.settings.vibration);
        if (size_) {
            const auto percent = [](Choice* row, int low, int high, int step, int saved) {
                std::vector<Choice::Option> values;
                for (int v = low; v <= high; ++v)
                    if ((v - low) % step == 0 || v == saved) values.push_back({std::to_string(v) + "%", v});
                row->fill(std::move(values), saved);
            };
            const auto& touch = c.state.machine.touch;
            left_->fill({{t["on"], 1}, {t["off"], 0}}, touch.leftHanded);
            percent(opacity_, 20, 90, 5, touch.opacity);
            percent(size_, 70, 110, 5, touch.size);
            percent(inset_, 0, 8, 1, touch.inset);
            percent(lift_, 0, 10, 1, touch.lift);
        }
        keyboard_->fill({{t["keyboard_shared"], 0}, {t["keyboard_alone"], 1}}, now.keyboardAlone);
    }
    std::vector<std::pair<Choice*, size_t>> buttons_;  // and the seat, kSeats for all
    Choice *deadZone_, *vibration_, *keyboard_;
    Choice *size_ = nullptr, *inset_ = nullptr, *lift_ = nullptr, *opacity_ = nullptr, *left_ = nullptr;
};

// One action with its two places
class Place : public Item {
public:
    Place(Context& context, Action action, const Bindings& bindings, std::function<void(size_t)> asks)
        : Item(context, nameOf(context.texts, action), kLeft, 0), action_(action), bindings_(bindings), asks_(std::move(asks)) {}
    void place() override { width = 320, height = 44; }
    void point(float dx) override { at_ = dx >= 255 ? 1 : 0; }
    void move(size_t, int way) override {
        const size_t to = way > 0 ? 0 : 1;
        c.sounds.play(to == at_ ? "interfaceerr" : "interfacesidescroll");
        at_ = to;
    }
    bool press(size_t) override {
        asks_(at_);
        c.sounds.play("interfaceselect");
        return true;
    }
    void draw(Canvas& canvas, double now) const override {
        canvas.picture(selected ? "eveset-longbutton-on" : "eveset-longbutton-off", x, y, x + width, y + 64);
        canvas.text(text, wordColour(), x + 22 + away()[0], y + away()[1], {.scale = 0.75f, .small = true, .maxWidth = 196});
        const input::Family family = c.state.padShown;
        for (size_t i = 0; i < kPlaces; i++) {
            const float middle = x + 232 + 46 * static_cast<float>(i) + away()[0], high = y + 18 + away()[1];
            const bool chosen = selected && i == at_;
            const bool asks = chosen && c.state.asked.of != Asked::Of::Nothing;
            // The chosen place stands on dark ground
            if (chosen) canvas.area(middle - 21, high - 16, middle + 21, high + 16, colour::kDarkGreen);
            if (asks) {
                if (std::lrint(now * 4) & 1) canvas.text("?", colour::kWhite, middle, high - 15, {.scale = 0.75f, .centred = true});
                continue;
            }
            const Source source = bindings_[action_][i];
            if (source) drawSource(canvas, c.texts, source, family, middle, high, 15, selected ? colour::kWhite : 0xffc8e8b8);
            else canvas.area(middle - 6, high - 1, middle + 6, high + 1, wordColour());
        }
    }

private:
    Action action_;
    const Bindings& bindings_;
    std::function<void(size_t)> asks_;
    size_t at_ = 0;
};

class Places : public ListPage {
public:
    Places(Context& context, bool pad) : ListPage(context, context.texts[pad ? "pad" : "keys"]), pad_(pad) {
        for (size_t a = 0; a < kActions; a++) {
            const auto action = static_cast<Action>(a);
            add<Place>(action, bindings(), [this, action](size_t place) {
                asking_ = {action, place}, since_ = c.now(), said_.clear();
                c.state.asked = {pad_ ? Asked::Of::Pad : Asked::Of::Keys, std::nullopt};
            });
        }
        add<Button>(c.texts[pad ? "usual_pad" : "usual_keys"], kLeft, 0.0f, [this] { bindings() = pad_ ? usualPad() : usualKeys(), said_.clear(); }).help = [this] { return c.texts["help_usual_places"]; };
        if (pad) add<Button>(c.texts["xbox_pad"], kLeft, 0.0f, [this] { bindings() = xboxPad(), said_.clear(); }).help = [this] { return c.texts["help_xbox_pad"]; };
        stack(100);
        select(0);
    }
    ~Places() override { c.state.asked = {}; }

protected:
    void onMove(size_t player, int way, bool vertical) override {
        said_.clear();
        ListPage::onMove(player, way, vertical);
    }
    void onStep() override {
        ListPage::onStep();
        Asked& asked = c.state.asked;
        if (asked.of == Asked::Of::Nothing) return;
        if (!asked.got) {
            if (c.now() - since_ >= kWaits) asked = {}, c.sounds.play("interfacebackup");
            return;
        }
        const Source got = *asked.got;
        asked = {};
        const auto [action, place] = asking_;
        // The key that leaves everything ends the question; only the pause may have it
        const bool leaves = got == Source::key(SDL_SCANCODE_ESCAPE) || got == Source::button(SDL_CONTROLLER_BUTTON_START);
        if ((leaves && action != Action::Pause) || got.ofPad() != pad_) return c.sounds.play("interfacebackup");
        if (const std::optional<Action> from = bindings().bind(action, place, got)) {
            const auto& left = bindings()[*from];
            const bool some = std::any_of(left.begin(), left.end(), [](const Source& s) { return static_cast<bool>(s); });
            said_ = Texts::fill(c.texts[some ? "swapped" : "left_without"], {nameOf(c.texts, *from)});
        }
        c.sounds.play("interfaceselect");
    }
    std::string help() const override {
        if (c.state.asked.of != Asked::Of::Nothing)
            return Texts::fill(c.texts[pad_ ? "press_button" : "press_key"], {std::to_string(static_cast<int>(std::ceil(std::max(kWaits - (c.now() - since_), 0.0))))});
        if (!said_.empty()) return said_;
        return selected() < static_cast<int>(kActions) ? c.texts[pad_ ? "help_place_pad" : "help_place"] : ListPage::help();
    }

private:
    static constexpr double kWaits = 5;  // seconds, for those who have come here by mistake
    Bindings& bindings() { return pad_ ? c.state.machine.controls.pad : c.state.machine.controls.keys; }
    bool pad_;
    std::pair<Action, size_t> asking_{};
    double since_ = 0;
    std::string said_;
};

// What the device in use does, or in a match that of the player who asks, with its player's own table; it changes when another one is used. Any button ends it, as the original's (0x1f3b70)
class Layout : public Page {
public:
    Layout(Context& context, PageId from) : Page(context) { next = back = from; }
    void draw(Canvas& canvas, double) const override {
        if (back == PageId::Match) canvas.area(canvas.left(), canvas.top(), canvas.right(), canvas.bottom(), 0x80000000);
        else canvas.wall();
        canvas.text(c.texts["controls"], colour::kWhite, 320, 20, {.scale = 1.375f, .centred = true, .shadow = true, .maxWidth = 576});
        if (canvas.touching) return;  // the shell draws the live control layout
        const input::Family shown = c.state.layoutOf ? c.state.shownTo[*c.state.layoutOf] : c.state.shown;
        if (shown == input::Family::Keyboard) drawKeys(canvas);
        else drawPad(canvas, shown);
    }

protected:
    void onPress(size_t, bool) override { finish(Result::Accept); }

private:
    void drawKeys(Canvas& canvas) const {
        const Bindings& keys = c.state.machine.controls.keys;
        constexpr size_t kMost = 14;  // below each other, then in two columns
        constexpr size_t kColumns = (kActions + kMost - 1) / kMost, kRows = (kActions + kColumns - 1) / kColumns;
        for (size_t a = 0; a < kActions; a++) {
            const auto action = static_cast<Action>(a);
            const float y = 90 + 28 * static_cast<float>(a % kRows), x = kColumns == 1 ? 216.0f : 40 + 300 * static_cast<float>(a / kRows);
            for (size_t i = 0; i < kPlaces; i++) drawSource(canvas, c.texts, keys[action][i], input::Family::Keyboard, x + 36 * static_cast<float>(i), y, 13, colour::kWhite);
            canvas.text(nameOf(c.texts, action), colour::kWhite, x + 74, y - 20, {.scale = 0.875f, .shadow = true, .maxWidth = kColumns == 1 ? 320.f : 220.f});
        }
    }

    // A button, or a stick or the cross with all its ways
    struct Part {
        Source source;
        uint32_t does = 0;  // a bit for each action
    };
    static Source whole(Source s) {
        if (s.kind == Source::Kind::Button && s.code >= SDL_CONTROLLER_BUTTON_DPAD_UP && s.code <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT) return input::kCross;
        if (s.kind != Source::Kind::More && s.kind != Source::Kind::Less) return s;
        if (s.code == SDL_CONTROLLER_AXIS_LEFTY) return Source::more(SDL_CONTROLLER_AXIS_LEFTX);
        if (s.code == SDL_CONTROLLER_AXIS_RIGHTY) return Source::more(SDL_CONTROLLER_AXIS_RIGHTX);
        return Source::more(static_cast<SDL_GameControllerAxis>(s.code));
    }
    std::string wordsOf(uint32_t does) const {
        std::string out;
        const auto say = [&](std::string word) { out += (out.empty() ? "" : "/") + std::move(word); };
        // A stick with all four stunts has one word for them, and none for the nose, which it only moves with the Xbox version's rules
        constexpr auto bit = [](Action action) { return 1u << static_cast<size_t>(action); };
        constexpr uint32_t kStunts = bit(Action::StuntUp) | bit(Action::StuntDown) | bit(Action::StuntLeft) | bit(Action::StuntRight);
        if ((does & kStunts) == kStunts) does &= ~(kStunts | bit(Action::NoseUp) | bit(Action::NoseDown)), say(c.texts["action.stunt"]);
        constexpr std::pair<Action, const char*> kPairs[] = {{Action::Ahead, "drive"}, {Action::Left, "turn"}, {Action::NoseUp, "pitch"}};  // with the one after it
        for (size_t a = 0; a < kActions; a++) {
            if (!(does >> a & 1)) continue;
            const auto pair = std::find_if(std::begin(kPairs), std::end(kPairs), [&](const auto& p) { return static_cast<size_t>(p.first) == a; });
            if (pair != std::end(kPairs) && does >> (a + 1) & 1) say(c.texts[pair->second]), a++;
            else say(nameOf(c.texts, static_cast<Action>(a)));
        }
        return out;
    }

    void drawPad(Canvas& canvas, input::Family family) const {
        const Bindings& table = c.state.machine.controls.pad;
        std::vector<Part> parts;
        std::string others;  // parts of a pad that the picture has not
        for (size_t a = 0; a < kActions; a++)
            for (const Source s : table.of[a]) {
                if (!s) continue;
                if (!input::placeOf(s, family)) {
                    others += (others.empty() ? "" : "    ") + nameOf(c.texts, s) + ": " + nameOf(c.texts, static_cast<Action>(a));
                    continue;
                }
                const Source part = whole(s);
                auto at = std::find_if(parts.begin(), parts.end(), [&](const Part& p) { return p.source == part; });
                if (at == parts.end()) at = parts.insert(at, {part});
                at->does |= 1u << a;
            }

        constexpr float kMiddleY = 252, kWide = 264, kHigh = 200, kEdge = 176, kWords = 172;
        const auto pad = input::padPictureOf(family);
        const float wide = std::min(kWide, kHigh * pad->shape), high = wide / pad->shape, left = 320 - wide / 2, top = kMiddleY - high / 2;
        // Dark with a green edge, as the original's
        for (const auto& [x, y] : {std::pair{-2.0f, 0.0f}, {2.0f, 0.0f}, {0.0f, -2.0f}, {0.0f, 2.0f}, {-1.4f, -1.4f}, {1.4f, -1.4f}, {-1.4f, 1.4f}, {1.4f, 1.4f}})
            canvas.pad(family, left + x, top + y, wide, high, colour::kGreen);
        canvas.pad(family, left, top, wide, high, 0xff34343a);
        if (!others.empty()) canvas.text(others, colour::kWhite, 320, 436, {.centred = true, .shadow = true, .maxWidth = 576});
        if (parts.empty()) return;

        std::vector<input::Point> to, from;
        size_t onLeft = 0;
        for (const Part& p : parts) {
            const auto at = *input::placeOf(p.source, family);
            to.push_back({left + at[0] * wide, top + at[1] * high});
            onLeft += at[0] < 0.5f;
        }
        constexpr size_t kMost = 8;  // beside each other from top to bottom
        onLeft = std::clamp(onLeft, parts.size() > kMost ? parts.size() - kMost : 0, kMost);
        for (const auto& [count, x] : {std::pair{onLeft, kEdge}, std::pair{parts.size() - onLeft, 640 - kEdge}})
            for (size_t i = 0; i < count; i++) from.push_back({x, kMiddleY + 42 * (static_cast<float>(i) - static_cast<float>(count - 1) / 2)});
        const input::LabelRoutes routes = input::routeLabels(from, to, 640);
        for (size_t i = 0; i < parts.size(); i++) {
            // To the button's edge: its letter is a hole in it
            const size_t part = routes.order[i];
            const input::Point a = from[i], b = routes.bend[i], end = to[part], before = b.x == end.x && b.y == end.y ? a : b;
            const float away = std::min(routes.side[part] / 2 / std::max(input::distance(before, end), 1.0f), 1.0f);
            const input::Point edge{end.x + (before.x - end.x) * away, end.y + (before.y - end.y) * away};
            if (before.x == b.x && before.y == b.y) canvas.line(a.x, a.y, b.x, b.y, 1.5f, colour::kWhite);
            canvas.line(before.x, before.y, edge.x, edge.y, 1.5f, colour::kWhite);
        }
        for (size_t i = 0; i < parts.size(); i++) {
            const bool right = i >= onLeft;
            const Part& part = parts[routes.order[i]];
            // The press of a stick stands beside its word: the stick itself is on the pad already
            const bool press = part.source == Source::button(SDL_CONTROLLER_BUTTON_LEFTSTICK) || part.source == Source::button(SDL_CONTROLLER_BUTTON_RIGHTSTICK);
            const float x = from[i].x + (right ? 5.0f : -5.0f), room = press ? 26.0f : 0.0f;
            if (press) canvas.button(part.source, family, x + (right ? 11.0f : -11.0f), from[i].y, 12);
            const std::string words = wordsOf(part.does);
            const float size = canvas.textSize(words, 0.875f)[0], fits = std::min(1.0f, (kWords - 6 - room) / size);
            canvas.text(words, colour::kWhite, right ? x + room : x - room - size * fits, from[i].y - 20, {.scale = 0.875f, .shadow = true, .wide = fits});
        }
        for (size_t i = 0; i < parts.size(); i++) {
            const Source s = parts[i].source;
            if (s == Source::button(SDL_CONTROLLER_BUTTON_LEFTSTICK) || s == Source::button(SDL_CONTROLLER_BUTTON_RIGHTSTICK)) continue;
            canvas.button(s, family, to[i].x, to[i].y, routes.side[i] / 2);
        }
    }
};

}  // namespace

void drawTouchNames(Canvas& canvas, const Texts& texts, const Touch& touch) {
    if (touch.width() <= 0) return;
    const float units = (canvas.right() - canvas.left()) / touch.width();
    constexpr float kScale = 0.7f;
    const auto say = [&](const std::string& words, float x, float middle, float most) {
        const float top = middle - canvas.lineHigh(kScale) / 2;
        for (const auto& [side, up] : {std::pair{-1.5f, 0.0f}, {1.5f, 0.0f}, {0.0f, -1.5f}, {0.0f, 1.5f}}) canvas.text(words, 0xff1c1b20, x + side, top + up, {.scale = kScale, .centred = true, .maxWidth = most});
        canvas.text(words, colour::kWhite, x, top, {.scale = kScale, .centred = true, .maxWidth = most});
    };
    float stunts = 0;  // the middle of the upper one
    touch.controls([&](Action action, float atX, float atY, float halfWidth, float halfHeight) {
        const float x = canvas.left() + atX * units, y = canvas.top() + atY * units, w = halfWidth * units, h = halfHeight * units;
        switch (action) {
            case Action::Pause:
            case Action::View: {
                constexpr float kMost = 130;
                const std::string word = nameOf(texts, action);
                const float half = std::min(canvas.textSize(word, kScale)[0], kMost) / 2 + 8;
                return say(word, atX > touch.width() / 2 ? x - w - half : x + w + half, y, kMost);
            }
            case Action::StuntUp: stunts = y; return;
            case Action::StuntDown: return say(texts["action.stunt"], x, (stunts + y) / 2, 3 * w);  // in the middle of the four
            case Action::StuntLeft:
            case Action::StuntRight: return;
            case Action::Ahead: return say(texts["drive"] + "/" + texts["turn"], x, y + h * 0.48f, 1.7f * w);
            default: return say(nameOf(texts, action), x, y + h * 0.86f, 2 * w + 6);
        }
    });
}

std::unique_ptr<Page> makeControls(Context& context, PageId from) {
    auto page = std::make_unique<Controls>(context, from == PageId::PauseOptions);
    page->back = from;
    return page;
}

std::unique_ptr<Page> makeLayout(Context& context, PageId from) { return std::make_unique<Layout>(context, from); }

std::unique_ptr<Page> makePlaces(Context& context, bool pad) {
    auto page = std::make_unique<Places>(context, pad);
    page->back = PageId::Controls;
    return page;
}

}  // namespace rerun::shell

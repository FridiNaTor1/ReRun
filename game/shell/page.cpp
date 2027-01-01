#include "shell/page.h"

namespace rerun::shell {
namespace {

constexpr double kBetweenMoves = 0.125;  // 0x183a0
constexpr double kStep = 1.0 / kStepsPerSecond;

}  // namespace

Record State::ownLocks() const {
    std::vector<const Record*> all;
    for (const Profile& p : profiles) all.push_back(&p.record);
    return together(all);
}

// 52 Pickup belongs to Boss Bash, so that is open there from the start (ours)
bool State::arenaLocked(size_t of, size_t place) const {
    return !(which().variant == match::Variant::Coins && match::isBossBash(of, place)) && locks().arenaLocked(mode(), of, place);
}

bool State::load(const Storage& storage, std::string_view name, Profile& into) {
    Profile loaded;
    if (!storage.load(name, loaded)) return false;
    const Settings before = settings;
    settings = loaded.settings;
    settings.look = before.look, settings.vibration = before.vibration;
    into = std::move(loaded);
    return true;
}

int Context::events() const {
    return static_cast<int>(kMenuEvents.size()) - (!later() || (state.room && state.room->tournament));
}

std::string Context::goalWords(bool narrow) const { return shell::goalWords(texts, state.rules, state.event, narrow); }

const std::string& difficultyName(const Texts& texts, match::Difficulty difficulty) { return texts[0x37 + static_cast<int>(difficulty)]; }

std::string difficultyWords(const Texts& texts, match::Difficulty difficulty) {
    return difficulty == match::Difficulty::InsaneToon ? Texts::fill(texts["help_insane"], {difficultyName(texts, difficulty)}) : texts["help_difficulty"];
}

std::string goalWords(const Texts& texts, const match::Rules& rules, int event, bool narrow) {
    const auto [mode, variant] = kMenuEvents[static_cast<size_t>(event)];
    const std::string goal = std::to_string(rules.goal(mode, variant));
    if (variant == match::Variant::Coins) return texts[narrow ? "help_pickup" : "pickup_event"];
    if (variant == match::Variant::Teams) {
        const char* const what = mode == pita::GameMode::Smacks ? "team_smacks" : rules.overdrive() ? "team_race" : "team_gates";
        return Texts::fill(texts[std::string(narrow ? "help_" : "") + what + (narrow ? "" : "_event")], {goal});
    }
    if (rules.overdrive() && mode == pita::GameMode::Race) return Texts::fill(texts[narrow ? "help_laps" : "laps_event"], {goal});
    if (rules.overdrive() && mode == pita::GameMode::Flags) return Texts::fill(texts[narrow ? "help_flag_points" : "flag_points_event"], {goal});
    return Texts::fill(texts[(narrow ? 0x34 : 0x31) + event], {goal});
}

void State::usualRules() {
    for (const pita::GameMode mode : kEvents) usualRules(mode);
}

void State::usualRules(pita::GameMode mode) {
    const match::Rules usual = match::Rules::usual(rules.set);
    rules.computerCars = usual.computerCars, rules.weaponsOff = usual.weaponsOff;
    switch (mode) {
        case pita::GameMode::Flags: rules.secondsPerFlag = usual.secondsPerFlag, rules.flagPointsToWin = usual.flagPointsToWin; break;
        case pita::GameMode::Race: rules.gatesToWin = usual.gatesToWin, rules.lapsToWin = usual.lapsToWin; break;
        case pita::GameMode::Smacks: rules.smacksToWin = usual.smacksToWin, rules.teamSmacksToWin = usual.teamSmacksToWin; break;
    }
    if (difficulty == match::Difficulty::ToonTraining) difficulty = match::Difficulty::ToonPro;
}

void Page::move(size_t from, int way, bool vertical) {
    if (who == 0) from = 0;
    lastInput_ = c.now();
    if (who >= 2 && from != static_cast<size_t>(who - 2)) return;
    double& last = lastMove_[from];
    if (last >= 0 && c.now() <= last + kBetweenMoves) return;
    last = c.now();
    onMove(from, way, vertical);
}

void Page::press(size_t from, bool accept) {
    lastInput_ = c.now();
    onPress(from, accept);
}

void Page::onPress(size_t from, bool accept) {
    if (who >= 2 && from != static_cast<size_t>(who - 2)) return;
    finish(accept ? Result::Accept : Result::Back);
    c.sounds.play("interfacepageturn");
}

void Page::step() {
    onStep();
    if (idle > 0 && c.now() > lastInput_ + idle && result_ == Result::None) result_ = Result::Timeout;
}

PageId Page::following() const {
    if (result_ == Result::Back) return back;
    if (result_ == Result::Timeout && timeout != PageId::None) return timeout;
    return next;
}

void drawPlate(Canvas& canvas, std::string_view words, Argb colour, float left, float top) {
    canvas.picture("evesel-settings", left, top, left + 256, top + 64);
    canvas.text(capitals(words), colour, left + 128, top + 12, {.scale = 1, .centred = true, .maxWidth = 232});
}

std::string avatarPicture(const Lists& lists, int64_t number) {
    const avatars::Avatar& avatar = avatars::of(number);
    if (avatar.driver < 0) return std::string(avatar.picture);
    const auto driver = static_cast<size_t>(avatar.driver);
    return driver < lists.characters.size() ? lists.characters[driver].head : std::string(avatars::of(avatars::kUsual).picture);
}

void drawAvatar(Canvas& canvas, const Lists& lists, int64_t number, float left, float top, float size, Argb colour) {
    canvas.picture(avatarPicture(lists, number), left, top, left + size, top + size, {.colour = colour});
}

std::string pictureOf(const Context& c, const Storage::Entry& entry) { return entry.name == c.texts.quickSave() ? "piLaunch\\SaveGameLogo.tga" : avatarPicture(c.lists, entry.avatar); }

void drawHint(Canvas& canvas, double now, float x, float y, float light, std::string_view word, Pad pad, const Hint& hint) {
    if (canvas.touching && (word.empty() || (pad == Pad::B && !hint.panel))) return;
    if (light < 0) light = pulse(now);
    canvas.button(pad == Pad::A ? Menu::Accept : Menu::Back, x + 19, y + 22, 19 * light);
    const float left = x + (canvas.touching ? 8 : 38), top = y + 4;
    const float room = hint.maxWidth > 0 ? hint.maxWidth : 620 - left;
    if (hint.edge)
        for (const float side : {-2.0f, 2.0f})
            for (const float up : {-2.0f, 2.0f}) canvas.text(word, colour::kDarkGreen, left + side, top + up, {.maxWidth = room});
    canvas.text(word, hint.colour, left, top, {.shadow = hint.shadow && !hint.edge, .maxWidth = room});
}

void drawTouchBack(Canvas& canvas, const Texts& texts) { drawTouchPlate(canvas, texts["back"], canvas.left() + 10, canvas.top() + 10, 84); }

void drawTouchPlate(Canvas& canvas, std::string_view words, float x, float y, float width) {
    canvas.picture("eveset-longbutton-on", x, y - 8, x + width, y + 46);
    const float wide = std::min(1.0f, (width - 14) / std::max(1.0f, canvas.textSize(words, .75f, true)[0]));
    canvas.text(words, colour::kWhite, x + width / 2, y + 4, {.scale = .75f, .centred = true, .wide = wide, .small = true});
}

namespace {

constexpr double kGirderSpeed = 1.5;
constexpr float kTitleScale = 1.375f;

}  // namespace

void Girder::step(Sounds& sounds, double age) const {
    if (passes(age * kGirderSpeed, kStep * kGirderSpeed, 2 / 3.0)) sounds.play("breaksteel");
}

void Girder::draw(Canvas& canvas, double age, std::string_view title, float maxWidth) const {
    const Fall f = fall(age * kGirderSpeed);
    const float foot = f.place() * 226 - 128;
    canvas.picture("hudgirderholder", 290, foot - 136, 349, foot - 40, {.colour = colour::kWhite});
    // 4.5 pictures over 640; it goes on to both edges
    const float turn = 4.5f / 640;
    canvas.picture("hudgirder", canvas.left(), foot - 74, canvas.right(), foot, {.colour = colour::kWhite, .part = {canvas.left() * turn, 0, canvas.right() * turn, 1}, .repeat = true});
    auto size = canvas.textSize(title, kTitleScale);
    // The four 40-wide arrows end at 182 on each side. Icons share the remaining space. Ours: a long title moves them outwards as far as the screen goes
    constexpr float kBeside = 14;
    const float spare = std::min(18 - canvas.left(), 80.0f), out = std::clamp(size[0] / 2 + kBeside - (320 - 182), 0.0f, spare);
    const float icons = beside == Side::Both ? 2.f : beside == Side::Left ? 1.f : 0.f;
    const float room = (arrows ? 640 - 2 * (182 - spare + kBeside) : framed ? 320 : maxWidth) - icons * size[1];
    size[0] = std::min(size[0], room);
    float middle = 320;
    const float top = foot - 70;
    if (beside == Side::Left) {
        middle += size[1] / 2;
        const float left = middle - size[0] / 2 - size[1];
        canvas.picture(icon, left, top, left + size[1], top + size[1], {.colour = colour::kWhite});
    }
    canvas.text(title, 0xff22da25, middle, top, {.scale = kTitleScale, .centred = true, .maxWidth = room});
    if (beside == Side::Both) {
        const float left = middle - size[0] / 2 - size[1], right = middle + size[0] / 2;
        canvas.picture(icon, left, top, left + size[1], top + size[1], {.colour = colour::kWhite});
        canvas.picture(icon, right, top, right + size[1], top + size[1], {.colour = colour::kWhite});
    }
    if (arrows) {
        const int turned = -static_cast<int>(std::lround(age * 4));
        for (int i = 0; i < 4; i++) {
            const float left = 22 - out + 40 * static_cast<float>(i), high = foot - 60;
            const Argb light = static_cast<Argb>((((turned + i) & 3) + 1) * 0xff / 4) << 24 | 0xffffff;
            canvas.picture("hudwinarrow", left, high, left + 40, high + 40, {.colour = light});
            canvas.picture("hudwinarrow", 640 - left, high, 600 - left, high + 40, {.colour = light});
        }
    }
    if (framed) {
        const float y = (1 - f.fallen) * 32 + foot - 28;
        canvas.turned("hudframe", 95, y, 47.25f, 49.6875f, {.colour = colour::kWhite, .turn = -0.25f});
        if (!icon.empty()) {
            const Argb light = std::lround(age * 4) & 1 ? 0xffffffff : 0x80808080;
            if (face) canvas.turned(icon, 95, y, 36, 36, {.colour = colour::kWhite, .turn = -0.25f});
            else canvas.turned(icon, 95, y, 50.75f, 63.75f, {.colour = light});
        }
    }
}

}  // namespace rerun::shell

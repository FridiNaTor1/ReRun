// Ours: the page of the achievements and the message about one
#include "shell/awards.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <span>
#include <string_view>
#include <utility>

#include "formats/image.h"
#include "shell/pages.h"
#include "view/display.h"

namespace rerun::shell {
namespace {

// kPictures: the files of game/shell/achievements by their names, which are the ids
#include "achievements.inc"

// Kept from the first time on; empty: there is none
std::string pictureOf(Canvas& canvas, const std::string& id, bool grey) {
    const std::string name = (grey ? "grey achievement " : "achievement ") + id;
    if (canvas.owns(name)) return name;
    const auto found = std::find_if(std::begin(kPictures), std::end(kPictures), [&](const auto& p) { return p.first == id; });
    if (found == std::end(kPictures)) return {};
    Image image = readPng(found->second);
    if (grey)
        for (size_t i = 0; i < image.levels[0].rgba.size(); i += 4) {
            uint8_t* const p = &image.levels[0].rgba[i];
            const int light = (54 * p[0] + 183 * p[1] + 19 * p[2]) >> 8;
            p[0] = p[1] = p[2] = static_cast<uint8_t>(light * 5 / 8);
        }
    addLevels(image, 4);
    canvas.own(name, image);
    return name;
}

// In the player's own time
std::string dayOf(int64_t seconds) {
    const auto at = static_cast<std::time_t>(seconds);
    std::tm parts{};
#ifdef _WIN32
    localtime_s(&parts, &at);
#else
    localtime_r(&at, &parts);
#endif
    char out[24];
    std::strftime(out, sizeof out, "%Y-%m-%d", &parts);
    return out;
}

std::string titleOf(const Texts& t, const Achievement& a) { return t[a.words + ".name"]; }

// On one line in any case
void drawLine(Canvas& canvas, std::string_view line, Argb colour, float x, float y, float most, float scale, bool shadow = false) {
    canvas.text(line, colour, x, y, {.scale = scale, .shadow = shadow, .maxWidth = most});
}

}  // namespace

AwardText awardText(const Canvas& canvas, std::string_view words, float height) {
    AwardText out;
    for (int size = 15; size >= 8; size--) {
        out.scale = static_cast<float>(size) / 20;
        out.lines = canvas.wrapped(words, AwardText::width, out.scale);
        if (canvas.textSize(out.lines, out.scale)[1] <= height) break;
    }
    return out;
}

namespace {

void paragraph(Canvas& canvas, std::string_view words, Argb colour, float top, float bottom) {
    const auto block = awardText(canvas, words, bottom - top);
    canvas.text(block.lines, colour, 56, top, {.scale = block.scale, .maxWidth = AwardText::width});
}

// Whose book on top, below it all the pictures, on the left what the chosen one says
class Awards : public Page {
public:
    explicit Awards(Context& context) : Page(context), list_(achievements()), games_(context, "", 306, 88) {
        std::vector<Choice::Option> names;
        std::string mine;
        for (size_t p = kSeats; p-- > 0;)
            if (c.state.stored[p]) mine = c.state.profiles[p].name;
        entries_ = c.storage.list();
        for (const Storage::Entry& entry : entries_) {
            if (entry.name == mine) at_ = static_cast<int>(names.size());
            names.push_back({c.texts.profileName(entry.name), static_cast<int>(names.size()), pictureOf(c, entry)});
        }
        games_.nothing = c.texts["no_games"], games_.place();
        games_.fill(std::move(names), at_);
        at_ = 0;
    }

    void draw(Canvas& canvas, double now) const override {
        const Texts& t = c.texts;
        canvas.wall();
        games_.draw(canvas, now);
        const Book& book = this->book();
        for (int place = 0; place < kColumns * kRows && first_ + place < count(); place++) {
            const Achievement& a = list_[static_cast<size_t>(first_ + place)];
            const float x = kLeft + kEach * (static_cast<float>(place % kColumns) + 0.5f), y = kTop + kEach * (static_cast<float>(place / kColumns) + 0.5f);
            const bool chosen = !games_.selected && first_ + place == at_;
            if (chosen) canvas.area(x - kEach / 2 + 1, y - kEach / 2 + 1, x + kEach / 2 - 1, y + kEach / 2 - 1, colour::kGreen);
            drawAward(canvas, a, !book.has(a), x, y, kEach / 2 - 4);
            if (a.hidden && !book.has(a)) canvas.text("?", colour::kWhite, x, y - 26, {.scale = 1.375f, .centred = true, .shadow = true});
        }
        const float light = pulse(now) * 14;
        const PictureLook look{.part = {0.21875f, 0.203125f, 0.765625f, 0.875f}, .turn = 1.5707964f};
        if (first_ > 0) canvas.turned("eveset-arrow-on", 610, kTop + kEach / 2, light, light, look);
        if (first_ + kColumns * kRows < count()) canvas.turned("eveset-arrow-on", 610, kTop + kEach * (kRows - 0.5f), -light, light, look);

        canvas.area(32, 120, 280, 400, colour::kPanel);
        canvas.area(48, 136, 280, 400, colour::kDarkGreen);
        if (games_.selected) canvas.text(t["help_achievements"], colour::kGreen, 56, 142, {.scale = 1, .maxWidth = AwardText::width});
        else about(canvas, list_[static_cast<size_t>(at_)], book);

        const auto got = std::count_if(list_.begin(), list_.end(), [&](const Achievement& a) { return book.has(a); });
        girder_.draw(canvas, since(now), t["achievements"] + " " + std::to_string(got) + "/" + std::to_string(count()));
        drawHint(canvas, now, 60, 410, 1, t["back"], Pad::B, {.maxWidth = 192});
        drawHint(canvas, now, 300, 410, 1, t[c.state.machine.awardMessages ? "award_messages_on" : "award_messages_off"], Pad::A);
    }

protected:
    void onMove(size_t player, int way, bool vertical) override {
        if (games_.selected) {
            if (!vertical) return games_.move(player, way);
            if (way > 0) return c.sounds.play("interfaceerr");
            games_.selected = false, at_ = first_;
            return c.sounds.play("interfacescroll");
        }
        const int column = at_ % kColumns, to = at_ - way * (vertical ? kColumns : 1);
        if (vertical && to < 0) {
            games_.selected = true;
            return c.sounds.play("interfacescroll");
        }
        if ((!vertical && (column - way < 0 || column - way >= kColumns)) || to >= count()) {
            // A last row that is a short one is reached from everywhere above it
            if (!vertical || at_ / kColumns == (count() - 1) / kColumns) return c.sounds.play("interfaceerr");
            at_ = count() - 1;
        } else at_ = to;
        const int row = at_ / kColumns;
        first_ = std::clamp(first_ / kColumns, row - kRows + 1, row) * kColumns;
        c.sounds.play("interfacescroll");
    }
    void onPress(size_t player, bool accept) override {
        if (!accept) return Page::onPress(player, false);
        c.state.machine.awardMessages = !c.state.machine.awardMessages;
        c.sounds.play("interfaceselect");
    }
    void onStep() override { girder_.step(c.sounds, age()); }

private:
    static constexpr int kColumns = 4, kRows = 4;
    static constexpr float kLeft = 306, kTop = 140, kEach = 66;

    int count() const { return static_cast<int>(list_.size()); }
    const Book& book() const {
        static const Book kNone;
        return games_.now() ? c.books.of(entries_.at(static_cast<size_t>(games_.now()->value)).name) : kNone;
    }
    void about(Canvas& canvas, const Achievement& a, const Book& book) const {
        const Texts& t = c.texts;
        const bool has = book.has(a), secret = a.hidden && !has;
        const float left = 56, most = 216;
        drawLine(canvas, secret ? t["award_hidden"] : titleOf(t, a), has ? colour::kWhite : colour::kGreen, left, 140, most, 1);
        // An arena that this copy of the game has not
        const auto missing = [&](const std::string& level) {
            return std::none_of(c.lists.arenas.begin(), c.lists.arenas.end(), [&](const ListedArena& arena) { return arena.level == level; });
        };
        const bool absent = !has && std::any_of(a.levels.begin(), a.levels.end(), missing);
        const bool rules = !has && a.overdrive && !c.state.rules.overdrive();
        const float end = absent ? 312 : rules ? 286 : 344;
        paragraph(canvas, secret ? t["award_hidden_text"] : t[a.words + ".detail"], colour::kGreen, 178, end - 4);
        if (has) return drawLine(canvas, Texts::fill(t["award_done"], {dayOf(*book[a.id].achieved)}), colour::kWhite, left, 360, most, 0.75f);
        if (absent) return paragraph(canvas, t["award_not_here"], colour::kWarning, 312, 396);
        if (rules) paragraph(canvas, t["award_other_rules"], colour::kWarning, 286, 340);
        if (a.goal <= 1 || secret) return drawLine(canvas, t["award_open"], colour::kGreen, left, 360, most, 0.75f);
        const int now = book.progress(a);
        canvas.area(left, 344, left + most, 356, colour::kBlack);
        canvas.area(left + 2, 346, left + 2 + (most - 4) * static_cast<float>(now) / static_cast<float>(a.goal), 354, colour::kGreen);
        drawLine(canvas, std::to_string(now) + "/" + std::to_string(a.goal), colour::kGreen, left, 360, most, 0.75f);
    }

    const std::vector<Achievement>& list_;
    std::vector<Storage::Entry> entries_;
    Choice games_;
    Girder girder_;
    int at_ = 0, first_ = 0;
};

}  // namespace

void drawAward(Canvas& canvas, const Achievement& a, bool grey, float x, float y, float half) {
    if (const std::string name = pictureOf(canvas, a.id, grey); !name.empty()) canvas.turned(name, x, y, half, half, {.colour = colour::kWhite});
}

namespace {

constexpr double kComes = 0.35, kStays = 4.5, kGoes = 0.25;  // seconds
constexpr float kWide = 236, kHigh = 56, kIcon = 64, kInset = 20;

}  // namespace

void AwardMessages::step(Sounds& sounds, double now) {
    if (since_ && now - *since_ >= kComes + kStays + kGoes) since_.reset(), waiting_.pop_front();
    if (since_ || waiting_.empty()) return;
    since_ = now;
    sounds.play("interfacecheatfanfare");  // 0x24240: what the original plays when a name opens something
}

AwardPlace awardPlace(float width, float height, const view::HudBounds& hud) {
    const float fits = std::min(width / 640, height / 480);
    const float scale = std::min(1.0f, fits * 1.4f);
    const float top = std::max(120 * scale, hud.scoreBottom * height);
    const float below = std::min(scale, (hud.metersTop * height - top) / kIcon);
    if (below >= std::min(1.f, fits)) return {0, top, below};

    // A large score with a leader portrait can fill the left of a split view.
    const float left = hud.scoreRight * width;
    const float beside = std::min(scale, (width - left) / (kWide + 2 * kInset));
    if (beside > 0 && beside > below) return {left, 120 * scale, beside};
    if (below > 0) return {0, top, below};
    return {0, 120 * scale, scale};  // the score itself fills a narrow window
}

void AwardMessages::draw(Canvas& target, const Texts& t, double now, bool besideScore) const {
    if (!since_) return;
    const Achievement& a = *waiting_.front();
    const double age = now - *since_;
    const auto out = static_cast<float>(std::max(0.0, (age - kComes - kStays) / kGoes));
    if (out >= 1) return;
    // Beside the score, grow in place so the entrance never crosses it.
    const float shown = std::min(fall(age / kComes).place(), 1.05f) - out * out;
    if (shown <= 0) return;
    Canvas canvas = besideScore ? target.within(0, 0, std::min(1.f, shown)) : target;
    constexpr float kTop = (kIcon - kHigh) / 2;
    const float x = besideScore ? kInset : kInset - (kWide + 32) * (1 - shown);
    canvas.area(x - 3, kTop - 3, x + kWide + 3, kTop + kHigh + 3, colour::kBlack);
    canvas.area(x, kTop, x + kWide, kTop + kHigh, 0xff8d8a98);
    canvas.area(x + 4, kTop + 4, x + kWide - 4, kTop + kHigh - 4, colour::kDarkGreen);
    drawAward(canvas, a, false, x + 30, kTop + kHigh / 2, kIcon / 2);
    drawLine(canvas, t["award_message"], colour::kGreen, x + 66, kTop + 4, kWide - 76, 0.6f);
    drawLine(canvas, titleOf(t, a), colour::kWhite, x + 66, kTop + 22, kWide - 76, 0.875f);
}

std::unique_ptr<Page> makeAwards(Context& context, PageId from) {
    auto page = std::make_unique<Awards>(context);
    page->back = from;
    return page;
}

}  // namespace rerun::shell

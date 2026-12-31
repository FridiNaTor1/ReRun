// The names of who made the original, moving up past drawings (0x35300, picture 0x1db50, keys 0x1e060).
#include <algorithm>
#include <array>
#include <cmath>

#include "data/credits.h"
#include "platform/log.h"
#include "shell/pages.h"

namespace rerun::shell {
namespace {

using Kind = CreditsEntry::Kind;

constexpr float kLeft = 64, kFirst = 420, kFoot = 405;  // where the names begin; below kFoot they are covered
constexpr float kPicture = 96;                          // of a picture among the names, both ways
constexpr double kAll = 108;                            // seconds for everything and one screen; then the menus' music
constexpr double kEach = 2.5, kFade = 0.5;              // of a drawing
constexpr float kFaceX = 438, kFaceY = 240, kFaceWide = 160, kFaceHigh = 120;  // the drawings' middle and half of their size

struct Look {
    float scale;
    Argb colour;
    float right = 0, down = 0;
};
constexpr std::array<Look, 5> kLooks{{{1.5f, 0xffe9bf3e}, {1.25f, 0xff6f5d1f}, {1, 0xff6f5d1f}, {1, colour::kBlack, 20, -12}, {1, colour::kWhite, 20, 0}}};  // 0x184c0, by Kind

const Look& lookOf(const CreditsEntry& entry) { return kLooks[static_cast<size_t>(entry.kind)]; }

// 0x2b6a0
constexpr const char* kDrawings[] = {
    "creditsvioleta", "creditsvioletd", "creditsvioletb", "creditsvioletc", "creditsbrainc", "creditsbraina", "creditsbrainb", "creditsbte", "creditsbtd", "creditsbta",
    "creditsbtb", "creditsbtc", "creditsdome", "creditsdoma", "creditsdomd", "creditsdomb", "creditsdomc", "creditsearla", "creditsearlb", "creditsearlc",
    "creditsflemmingd", "creditsflemminge", "creditsflemminga", "creditsflemmingb", "creditsflemmingc", "creditsfowlmoutha", "creditsfowlmouthd", "creditsfowlmouthb",
    "creditsfowlmouthc", "creditssinderc", "creditssindera", "creditssinderb", "creditstwrecksd", "creditstwreckse", "creditstwrecksa", "creditstwrecksb",
    "creditstwrecksc", "creditswacka", "creditswackg", "creditswacke", "creditswackb", "creditswackd", "creditswackc"};

class Credits : public Page {
public:
    Credits(Context& context, std::vector<CreditsEntry> entries) : Page(context), entries_(std::move(entries)) {
        float all = 0;
        for (const CreditsEntry& entry : entries_) all += height(entry);
        speed_ = (all + 480) / static_cast<float>(kAll);
    }

    void draw(Canvas& canvas, double now) const override {
        canvas.background(colour::kWhite);
        drawing(canvas, since(now));
        float y = y_ - speed_ * static_cast<float>(now - c.now());
        for (size_t i = first_; i < entries_.size() && y <= kFoot; i++) {
            const CreditsEntry& entry = entries_[i];
            const Look& look = lookOf(entry);
            const float left = kLeft + look.right, top = y + look.down;
            if (entry.kind == Kind::Picture) canvas.picture(entry.picture, left, top, left + kPicture, top + kPicture, {.colour = look.colour});
            else canvas.text(entry.words, look.colour, left, top, {.scale = look.scale, .maxWidth = 620 - left});
            y += height(entry);
        }
        // What has left the original's screen is not to be seen on a higher one either
        canvas.area(canvas.left(), canvas.top(), canvas.right(), 0, colour::kWhite);
        canvas.area(canvas.left(), kFoot, canvas.right(), canvas.bottom(), colour::kWhite);
        if (!c.disc.hasLaterWeapons())
            canvas.text(c.lists.missingContent(c.texts), colour::kBlack, 320, 448, {.scale = 0.7f, .centred = true, .maxWidth = 600});
        drawHint(canvas, now, 56, 415, 1, c.texts["back"], Pad::B, {.colour = colour::kBlack, .edge = false});
    }

protected:
    void onMove(size_t, int way, bool) override {
        if (way > 0) {
            if (first_ > 0) first_--;
            return;
        }
        const float high = height(entries_[first_]);
        if (y_ > high) y_ -= high;
        else if (first_ + 1 < entries_.size()) first_++;
    }
    void onStep() override {
        if (age() > kAll && !loop_) loop_ = true, c.sounds.music("interfaceloop");
        y_ -= speed_ / kStepsPerSecond;
        const float high = height(entries_[first_]);
        if (y_ + high >= 0) return;
        y_ += high;
        if (++first_ < entries_.size()) return;
        first_ = 0, y_ = kFirst + high;
        idle = 0.5f;  // the page ends, unless a key was pressed just now
    }

private:
    float height(const CreditsEntry& entry) const {  // 0x18570
        if (entry.kind == Kind::Picture) return kPicture;
        const Look& look = lookOf(entry);
        return static_cast<float>(1 + std::count(entry.words.begin(), entry.words.end(), '\n')) * c.lineHeight * look.scale + look.down;
    }
    void drawing(Canvas& canvas, double age) const {
        const auto number = static_cast<size_t>(std::max(age, 0.0) / kEach);
        const float light = static_cast<float>(std::clamp((age - static_cast<double>(number) * kEach) / kFade, 0.0, 1.0));
        const auto show = [&](size_t which, float strength) {
            const Argb colour = static_cast<Argb>(std::lround(strength * 255)) << 24 | 0xffffff;
            canvas.turned(kDrawings[which % std::size(kDrawings)], kFaceX, kFaceY, kFaceWide, kFaceHigh, {.colour = colour});
        };
        show(number, light);
        if (light < 1 && number > 0) show(number - 1, 1 - light);
    }

    std::vector<CreditsEntry> entries_;
    float speed_ = 0;                // points a second
    size_t first_ = 0;               // the first name that is shown
    float y_ = kFirst;               // and where, at this step
    bool loop_ = false;
};

}  // namespace

std::unique_ptr<Page> makeCredits(Context& context) {
    std::vector<CreditsEntry> entries = readCredits(context.disc);
    if (entries.empty()) return nullptr;
    auto page = std::make_unique<Credits>(context, std::move(entries));
    page->next = page->back = page->timeout = PageId::MainMenu;
    return page;
}

}  // namespace rerun::shell

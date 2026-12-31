// What is saved between the menus and a match, and after a match, and that it could not be (0x27c20, 0x19de0, 0x22800)
#include "shell/pages.h"

#include <algorithm>

namespace rerun::shell {
namespace {

// So long each stage says what it does: at least a second in the original (0x19de0), and 0.875 s before it writes to the hard disk
constexpr double kSettings = 1, kPlayer = 0.875;
constexpr float kTop = 120, kScale = 1.5f, kWidth = 576;

class Saving : public Page {
public:
    Saving(Context& context, const SavingWanted& wanted) : Page(context), wanted_(wanted), stage_(wanted.settings ? Stage::Settings : Stage::Player), since_(context.now()) {
        next = wanted.next;
        if (!wanted.settings && !wanted.player) finish(Result::Accept);
    }

    void tap(float x, float y) override {
        if (stage_ != Stage::Failed || x < 320 - kWidth / 2 || x >= 320 + kWidth / 2 || y < kTop) return;
        // Match the translated prompt rows even when touch hides the button pictures.
        const float line = (c.lineHeight - 1) * kScale;
        const std::string_view words = c.texts["save_failed"];
        const auto hit = [&](std::string_view button) {
            const auto at = words.find(button);
            if (at == words.npos) return false;
            const auto before = words.substr(0, at);
            const float top = kTop + line * static_cast<float>(std::count(before.begin(), before.end(), '\n'));
            return y >= top && y < top + line;
        };
        if (hit("{back}")) press(0, false);
        else if (hit("{accept}")) press(0, true);
    }

    void draw(Canvas& canvas, double) const override {
        canvas.background(colour::kPanel);
        const Texts& t = c.texts;
        const auto say = [&](const std::string& words) { canvas.text(words, colour::kWhite, 320, kTop, {.scale = kScale, .centred = true, .shadow = true, .maxWidth = kWidth}); };
        switch (stage_) {
            case Stage::Settings: return say(t["saving_settings"]);
            case Stage::Player: return say(Texts::fill(t["saving_player"], {std::to_string(*wanted_.player + 1)}));
            case Stage::Failed: break;
        }
        // The words are ours: the original's are about memory units. A second try, which it offers when a unit was taken out, there is always
        say(Texts::fill(t["save_failed"], {t.profileName(failed_)}));
    }

protected:
    void onStep() override {
        if (stage_ == Stage::Failed || c.now() < since_ + (stage_ == Stage::Settings ? kSettings : kPlayer)) return;
        failed_ = wanted_.save();
        since_ = c.now();
        if (!failed_.empty()) before_ = stage_, stage_ = Stage::Failed;
        else if (stage_ == Stage::Settings && wanted_.player) stage_ = Stage::Player;
        else finish(Result::Accept);
    }
    void onPress(size_t, bool accept) override {  // 0x16820
        if (stage_ != Stage::Failed) return;
        if (accept) finish(Result::Accept);
        else stage_ = before_, since_ = c.now();
    }

private:
    enum class Stage : uint8_t { Settings, Player, Failed };
    SavingWanted wanted_;
    Stage stage_, before_ = Stage::Settings;
    double since_;
    std::string failed_;  // whose file
};

}  // namespace

std::unique_ptr<Page> makeSaving(Context& context, const SavingWanted& wanted) { return std::make_unique<Saving>(context, wanted); }

}  // namespace rerun::shell

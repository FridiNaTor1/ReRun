// The pages over a match that stands still (cmd_DoStartMenu 0x39200): the pause with its two questions, the pads' layout, a pad
// that is gone.
#include <sstream>

#include "shell/pages.h"

namespace rerun::shell {
namespace {

// A frame that falls down with a few lines to choose from (0x2ca10, picture 0x25d70, moves 0x1b800, what follows 0x1f530)
class Board : public Page {
public:
    struct Row {
        std::string text;
        PageId to;
    };
    Board(Context& context, std::string_view title, std::vector<Row> rows, int player) : Page(context), title_(title), rows_(std::move(rows)) {
        if (player < 0) return;
        who = player + 2;
        title_ = Texts::fill(c.texts["of_player"], {title_, std::to_string(player + 1)});
    }
    void tap(float x, float y) override {
        const float top = offset(age()) + kTitle + kButtonY + kRow / 2;
        if (x < 112 || x > 528 || y < top) return;
        const auto row = static_cast<size_t>((y - top) / kRow);
        if (row >= rows_.size()) return;
        at_ = row;
        press(who >= 2 ? static_cast<size_t>(who - 2) : 0, true);
    }
    std::function<void(Canvas&)> under;  // what it hangs before, if that is not a match
    void draw(Canvas& canvas, double now) const override {
        if (under) under(canvas);
        const float down = offset(since(now));
        float y = down + kTitle;
        canvas.area(112, down + 96, 528, down + 384, colour::kDarkGreen);
        const PictureLook three{.part = {0, 0, 3, 1}, .repeat = true};
        canvas.turned("pausemenuupperedge", 320, down + 96, 192, 16, three);
        canvas.turned("pausemenuupperedge", 320, down + 384, 192, -16, three);
        for (const float side : {-1.0f, 1.0f}) {
            canvas.turned("pausemenuupperleft", 320 + side * 208, down + 208, side * -16, 128);
            canvas.turned("pausemenulowerleft", 320 + side * 208, down + 368, side * -16, 32);
        }
        canvas.text(title_, kSteel, 320, y, {.scale = 1.5f, .centred = true, .shadow = true, .maxWidth = 368});
        for (size_t i = 0; i < rows_.size(); i++) {
            y += kRow;
            canvas.text(rows_[i].text, i == at_ ? colour::kWhite : colour::kGreen, 320, y, {.scale = 1.5f, .centred = true, .maxWidth = 264});
            const float light = pulse(now) * 32;
            if (i == at_) canvas.button(Menu::Accept, 480, y + kButtonY, light * 0.6f);
        }
    }

protected:
    void onMove(size_t, int way, bool vertical) override {
        if (!vertical) return;
        c.sounds.play("interfacescroll");
        at_ = (at_ + rows_.size() - static_cast<size_t>(way)) % rows_.size();  // -1 goes round as well
    }
    void onPress(size_t from, bool accept) override {
        next = rows_[at_].to;
        Page::onPress(from, accept);
    }
    void onStep() override {
        if (passes(age() * kSpeed, kSpeed / kStepsPerSecond, 2 / 3.0)) c.sounds.play("breaksteel");
    }

private:
    static constexpr Argb kSteel = 0xff7d7986;
    // Give accented letters and descenders the same clearance as the title.
    static constexpr float kTitle = 112, kRow = 2 * 24, kButtonY = 32;
    static constexpr double kSpeed = 1.5;
    static float offset(double age) { return (fall(age * kSpeed).place() - 1) * 400; }
    std::string title_;
    std::vector<Row> rows_;
    size_t at_ = 0;
};

}  // namespace

std::unique_ptr<Page> makePause(Context& context, PageId page, int player) {
    const Texts& t = context.texts;
    std::unique_ptr<Page> out;
    switch (page) {
        case PageId::RestartAsk:
            out = std::make_unique<Board>(context, t[0x6e], std::vector<Board::Row>{{t[0x79], PageId::Pause}, {t[0x78], PageId::Restart}}, player);
            out->back = PageId::Pause;
            return out;
        case PageId::QuitAsk:
            out = std::make_unique<Board>(context, t[0x76], std::vector<Board::Row>{{t[0x79], PageId::Pause}, {t[0x78], PageId::Quit}}, player);
            out->back = PageId::Pause;
            return out;
        case PageId::EndAsk: {  // ours, from the main menu
            auto board = std::make_unique<Board>(context, context.state.touchScreen ? t[0x76] : t["end_game"], std::vector<Board::Row>{{t[0x79], PageId::MainMenu}, {t[0x78], PageId::End}}, player);
            board->under = [&t](Canvas& canvas) { drawTitle(canvas, t); };
            board->back = PageId::MainMenu;
            return board;
        }
        case PageId::PadGone:  // 0x2d250
            out = std::make_unique<Board>(context, t["pad_gone"], std::vector<Board::Row>{{t["pad_again"], PageId::Match}}, player);
            out->back = PageId::Match;
            return out;
        default:
            out = std::make_unique<Board>(context, t[0x77], std::vector<Board::Row>{{t[0x6c], PageId::Match}, {t[0x6d], PageId::RestartAsk}, {t[0x6f], PageId::PauseOptions}, {t[0x75], PageId::QuitAsk}}, player);
            out->back = PageId::Match;
            return out;
    }
}

}  // namespace rerun::shell

#include "formats/image.h"
#include "shell/pages.h"

namespace rerun::shell {
namespace {

constexpr uint8_t kLogo[] = {
#include "logo.png.inc"
};

// Original times (0x24800, 0x1dae0). Allow the player to advance without a page sound.
class Logo : public Page {
public:
    Logo(Context& context, const char* picture, Argb ground, float seconds) : Page(context), picture_(picture), ground_(ground) { idle = seconds; }
    void draw(Canvas& canvas, double) const override {
        canvas.background(ground_);  // beside 4:3 (ours): as the picture's own edge
        canvas.picture(picture_, 0, 0, 640, 480, {.colour = colour::kWhite});
    }

protected:
    void onPress(size_t, bool accept) override { if (accept) finish(Result::Accept); }

private:
    const char* picture_;
    Argb ground_;
};

class Title : public ListPage {
public:
    void tap(float, float) override { press(0, true); }
    explicit Title(Context& context) : ListPage(context, "") {
        idle = 60;
        add<Button>(c.texts["press_start"], 352, 265).centred = true;
        select(0);
    }
    void draw(Canvas& canvas, double now) const override {
        drawTitle(canvas, c.texts);
        if (canvas.touching) {
            Button play(c, c.texts["play"], 352, 265);
            play.centred = play.selected = true;
            play.place();
            play.draw(canvas, now);
        } else drawItems(canvas, now);
        canvas.text(c.texts["copyright"], colour::kWhite, 320, 414, {.centred = true, .shadow = true, .maxWidth = 576});
    }

protected:
    void onMove(size_t, int, bool) override {}
    void onPress(size_t player, bool accept) override { Page::onPress(player, accept); }
};

class MainMenu : public ListPage {
public:
    explicit MainMenu(Context& context) : ListPage(context, "") {
        float y = c.state.onlineAvailable ? 215 : 225;
        const auto button = [&](const std::string& words, PageId page) {
            add<Button>(words, 352, y, [this, page] { go(page); }).centred = true;
            y += c.state.onlineAvailable ? 40 : 44;
        };
        button(c.texts["play"], PageId::SignIn);
        if (c.state.onlineAvailable) {
            add<Button>(c.texts["online_rooms"], 352, y, [this] { c.state.onlineRequested = true; }).centred = true;
            y += 40;
        }
        button(c.texts[0x6f], PageId::Options);
        button(c.texts[0x44], PageId::Films);
        button(c.texts["credits"], PageId::Credits);
        button(c.state.touchScreen ? c.texts[0x75] : c.texts["end_game"], PageId::EndAsk);  // ours
        select(0);
    }
    void draw(Canvas& canvas, double now) const override {
        drawTitle(canvas, c.texts);
        drawItems(canvas, now);
    }
};

template <class T, class... A>
std::unique_ptr<Page> made(PageId next, PageId back, PageId timeout, A&&... a) {
    auto page = std::make_unique<T>(std::forward<A>(a)...);
    page->next = next, page->back = back, page->timeout = timeout;
    return page;
}

}  // namespace

const std::string& largeLogo(Canvas& canvas) {
    static const std::string name = "large logo";
    if (!canvas.owns(name)) {
        Image image = withCleanRim(readPng(kLogo));
        addLevels(image, 5);
        canvas.own(name, image);
    }
    return name;
}

void drawTitle(Canvas& canvas, const Texts& texts) {
    canvas.wall();
    struct Part {
        const char* name;
        float x, y, wide, high;
    };
    constexpr Part kParts[] = {{"celdamagelchar1", 0, 0, 256, 256}, {"celdamagelchar2", 50, 256, 128, 128},
                               {"celdamagerchar1", 370, 32, 256, 256}, {"celdamagerchar2", 498, 288, 128, 64}, {"celdamageteeth1", 0, 300, 256, 128},
                               {"celdamageteeth2", 256, 300, 256, 128}, {"celdamageteeth3", 512, 300, 128, 128}};
    // Ours: the logo of the HD version in its large size, for every edition. HD has it at 209, 51, 177 wide; here it fills the place of the first
    // version's letters, from 40 above the buttons of the main menu. Behind the drivers, as the original's
    canvas.picture(largeLogo(canvas), 197.5f, 24, 397.5f, 209);
    for (size_t i = 0; i < 4; i++) canvas.picture(kParts[i].name, kParts[i].x, kParts[i].y, kParts[i].x + kParts[i].wide, kParts[i].y + kParts[i].high);
    // Beside 4:3 (ours) the row of teeth goes on, every other time mirrored so that its ends meet: on the left in the middle of the
    // first rivet, on the right two points before the end, whose dark rim is only for the edge of the original's screen
    const bool wider = canvas.left() < 0;
    const float rim = wider ? 4.39f : 0, end = wider ? 2 : 0, row = 640 - rim - end;
    const auto teeth = [&](float from, bool mirrored) {
        for (size_t i = 4; i < std::size(kParts); i++) {
            const Part& p = kParts[i];
            const float cutLeft = i == 4 ? rim : 0, cutRight = i == 6 ? end : 0, wide = p.wide - cutLeft - cutRight;
            const float x = mirrored ? from + row - (p.x + cutLeft - rim) - wide : from + p.x + cutLeft - rim;
            std::array<float, 4> part{cutLeft / p.wide, 0, 1 - cutRight / p.wide, 1};
            if (mirrored) std::swap(part[0], part[2]);
            canvas.picture(p.name, x, p.y, x + wide, p.y + p.high, {.part = part});
        }
    };
    teeth(rim, false);
    bool mirrored = true;
    for (float away = row; wider && (rim + away < canvas.right() || rim - away + row > canvas.left()); away += row, mirrored = !mirrored) teeth(rim + away, mirrored), teeth(rim - away, mirrored);
    canvas.text(texts["trademark"], colour::kTrademark, 392.5f, 98, {.scale = 0.36f, .maxWidth = 40});  // after the last letter
}

std::unique_ptr<Page> makePublisherLogo(Context& c) { return made<Logo>(PageId::Studio, PageId::Studio, PageId::None, c, "eagameslogo", colour::kWhite, 3.0f); }
std::unique_ptr<Page> makeStudioLogo(Context& c) {
    // PS2 0x111660, page 4 loads the loose picture named at 0x34c570.
    const char* picture = c.disc.layout() == pita::Layout::Overdrive ? "piLaunch\\pilogo.psm" : c.disc.gameCube() ? "piLaunch\\piLogo.dds" : "pilogo";
    return made<Logo>(PageId::Title, PageId::Publisher, PageId::None, c, picture, colour::kBlack, 0.03125f);
}
std::unique_ptr<Page> makeTitle(Context& c) { return made<Title>(PageId::MainMenu, PageId::Title, PageId::Demo, c); }
std::unique_ptr<Page> makeMainMenu(Context& c) { return made<MainMenu>(PageId::MainMenu, PageId::Title, PageId::Demo, c); }

}  // namespace rerun::shell

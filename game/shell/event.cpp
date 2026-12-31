// Which event is played (0x1e0d0, moves 0x185e0, presses 0x186e0, picture 0x1e5b0): a sign falls down with the three events on
// screens; doors in front of its side screens open when it hangs. Ours are the events after the third, which stand in the same row.
#include <algorithm>
#include <cmath>

#include "shell/pages.h"
#include "view/event_texts.h"

namespace rerun::shell {
namespace {

constexpr Argb kQuiet = 0x807ccb34;  // the part of the page that is not chosen
constexpr double kStep = 1.0 / kStepsPerSecond;
constexpr double kSignSpeed = 1.5, kSwap = 0.25;
constexpr int kDoorsOpen = 3;

class Event : public Page {
public:
    Event(Context& context, bool hangs) : Page(context), changed_(context.now()), before_(context.state.event), first_(before_) {
        if (!hangs) return;
        startedBefore(2), changed_ -= 0.75, doors_ = kDoorsOpen;
    }
    void draw(Canvas& canvas, double now) const override;
    void tap(float x, float y) override {
        if (y < 160 && (x < 208 || x > 432)) {
            settings_ = false;
            return move(0, x < 320 ? 1 : -1, false);
        }
        settings_ = !c.state.room && y >= 394 && x >= 192 && x <= 448;
        press(0, true);
    }

protected:
    void onMove(size_t, int way, bool vertical) override {
        if (vertical) {
            if (!c.state.room && ((!settings_ && way < 0) || (settings_ && way > 0))) {
                settings_ = !settings_;
                c.sounds.play("interfacescroll");
            } else c.sounds.play("interfaceerr");
            return;
        }
        if (settings_) return;
        before_ = c.state.event;
        c.state.event = (before_ - way + c.events()) % c.events();
        c.sounds.play("interfacesidescroll");
        changed_ = c.now();
    }
    void onPress(size_t player, bool accept) override {
        if (!accept && c.state.room) c.state.event = first_;
        next = c.state.room ? PageId::EventSettings : settings_ ? PageId::EventSettings : c.state.teamsPlay() ? PageId::Teams : PageId::Arena;
        if (accept && c.state.event != first_ && c.state.which().variant == match::Variant::Coins && c.lists.arena(3, 3)) c.state.world = 3, c.state.arena = 3;
        Page::onPress(player, accept);
    }
    // The doors go by one picture in each step (page +0x88)
    void onStep() override {
        const double changed = c.now() - changed_;
        const bool lands = passes(age() * kSignSpeed, kStep * kSignSpeed, 2 / 3.0);
        if (lands) c.sounds.play("breaksteel");
        if (age() < 0.25) return;
        if (lands || changed <= kSwap) {
            if (doors_ > 0 && (lands || changed > kSwap / 2)) {
                doors_--;
                if (!lands && changed - kStep <= kSwap / 2) c.sounds.play("breaksteel");
            }
        } else if (doors_ < kDoorsOpen) doors_++;
    }

private:
    double changed_;
    int before_, first_;  // what was chosen before this one, and when the page came
    int doors_ = 0;
    bool settings_ = false;  // the button below is chosen, not the event
};

void Event::draw(Canvas& canvas, double now) const {
    const auto pair = [&](const std::string& name, float left, float top, float wide, float high) {  // and the same mirrored on the other side
        canvas.picture(name, left, top, left + wide, top + high);
        canvas.picture(name, 640 - left, top, 640 - left - wide, top + high);
    };
    const float leftEdge = canvas.left(), rightEdge = canvas.right();
    canvas.wall();
    canvas.area(leftEdge, 155, rightEdge, 355, colour::kDarkGreen);
    // The stripes begin at the left of the 4:3 part and go on to both sides
    for (const auto& [top, turns] : {std::pair{116.0f, 640 / 43.0f}, std::pair{350.0f, 640 / 39.0f}}) {
        const float each = turns / 640;
        canvas.picture("evesel-gateedge", leftEdge, top, rightEdge, top + 39, {.colour = colour::kWhite, .part = {leftEdge * each, 0, rightEdge * each, 1}, .repeat = true});
    }

    const double shown = since(now), changed = now - changed_;
    const float sign = fall(shown * kSignSpeed).place() * 282 - 128 - 154;
    pair("evesel-lgpipe", 182, sign - 43, 64, 128);
    pair("evesel-boxdoor-000" + std::to_string(doors_), 150, sign + 17, 128, 128);
    pair("evesel-smpipe", 227, sign + 55, 64, 64);
    canvas.picture("hudframe", 258, sign + 11, 382, sign + 158);

    const float light = pulse(now);
    std::array<float, 2> large{settings_ ? 1 : light, settings_ ? 1 : light};
    std::array<bool, 2> lit{};
    if (changed >= 0 && changed < kSwap) {
        const size_t side = (before_ + 1) % c.events() == c.state.event ? 1 : 0;
        large[side] = (fall(changed / kSwap).place() + 1) / 2;
        lit[side] = true;
    }
    for (const size_t side : {0u, 1u}) {
        const float size = large[side] * 128, top = (1 - large[side]) * 64 + sign + 19;
        const float left = side ? size / 2 + 506 : 320 - size / 2 - 186;
        canvas.picture(lit[side] ? "miscarrow-on" : "miscarrow-off", left, top, side ? left - size : left + size, top + size);
    }

    for (const float x : {60.0f, 580.0f}) {
        canvas.picture("evesel-gateslot", x - 14.5f, 0, x + 14.5f, 55.9f, {.colour = colour::kWhite, .part = {x < 320 ? 0.0f : 1.0f, 0.325f, x < 320 ? 1.0f : 0.0f, 1}});
        canvas.picture("shelllvlsel-nut", x - 40, 27.95f - 40, x + 40, 27.95f + 40);
    }
    if (!c.state.room) drawPlate(canvas, c.texts[0x70], settings_ ? colour::kWhite : kQuiet, 192, 394);
    canvas.text(view::eventName(c.texts, c.state.which()), settings_ ? kQuiet : colour::kGreen, 320, 170, {.scale = 1.5f, .centred = true, .maxWidth = 464});
    // The event picture to the left ends at 150. Leave short instructions centred.
    const auto words = c.goalWords(false);
    const float centre = std::max(320.f, 156.f + std::min(436.f, canvas.textSize(words, 1)[0]) / 2);
    canvas.text(words, settings_ ? kQuiet : colour::kGreen, centre, 230, {.scale = 1, .centred = true, .maxWidth = 436});

    // The arrow to the other of the two; the picture points left
    if (!c.state.room) canvas.turned("miscarrow-off", 320, 394, light * 24, light * 24, {.turn = settings_ ? 1.5707963f : -1.5707963f});

    if (shown > kSwap) {
        float size;
        int event = c.state.event;
        if (changed >= kSwap) {
            const Fall f = fall((changed - kSwap) * 1.5);
            size = f.fallen - std::abs(f.high - 1);
        } else {
            size = 1 - fall(changed * 1.5).place();
            event = before_;
        }
        struct Screen {
            float x, y, size;
        };
        constexpr Screen kScreens[] = {{204, 76, 96}, {320, 83, 128}, {436, 76, 96}};
        for (int i = 0; i < 3; i++) {
            const Screen& screen = kScreens[i];
            const float half = screen.size * size / 2;
            canvas.turned(std::string(kEventIcons[static_cast<size_t>((event + i + c.events() - 1) % c.events())]) + "a", screen.x, screen.y, half, half);
        }
        canvas.picture(std::string(kEventIcons[static_cast<size_t>(c.state.event)]) + "b", 22, 200, 150, 328);
    }

    if (settings_) drawHint(canvas, now, 450, 405, light, "", Pad::A);
    else drawHint(canvas, now, 560, 160, light, "", Pad::A);
    drawHint(canvas, now, 56, 410, 1, c.texts["back"], Pad::B);
}

}  // namespace

std::unique_ptr<Page> makeEvent(Context& context, bool hangs) {
    context.state.event = std::min(context.state.event, context.events() - 1);  // the rules may be others now
    auto page = std::make_unique<Event>(context, hangs);
    page->next = PageId::Arena, page->back = context.state.room ? PageId::EventSettings : PageId::SignIn;
    return page;
}

}  // namespace rerun::shell

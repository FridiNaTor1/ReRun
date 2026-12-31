// Which weapons may appear in a match (0x34170, moves 0x20b60, presses 0x20f40, picture 0x20500): four columns that scroll,
// after the weapons five words that switch several at once.
#include <algorithm>
#include <cmath>

#include "shell/pages.h"

namespace rerun::shell {
namespace {

constexpr int kColumns = 4, kRows = 3, kGroupNames = 0x29;

// PS2 0x10ce30, including the five later slots
struct Group {
    uint32_t weapons;
    const char* words;
    float wide;
};
constexpr uint32_t kAll = 0xffffffff;
constexpr std::array<Group, 5> kGroups{{{kAll, "weapons_all", 1},
                                        {0x4800d92e, "weapons_melee", 1},
                                        {0x942d24d1, "weapons_range", 1},
                                        {0x22120000, "weapons_movement", 1},
                                        {0x01400200, "weapons_hazard", 0.925f}}};

class Weapons : public Page {
public:
    explicit Weapons(Context& context) : Page(context), locks_(context.state.locks()) {}
    void draw(Canvas& canvas, double now) const override;
    void tap(float x, float y) override {
        if (x < 99 || y < 105) return;
        const int col = static_cast<int>((x - 99) / 114), row = static_cast<int>((y - 105) / 102);
        if (col >= kColumns || row >= kRows || !there(first_ + row * kColumns + col)) return;
        at_ = row * kColumns + col;
        press(0, true);
    }

protected:
    void onMove(size_t, int way, bool vertical) override {
        const int column = at_ % kColumns, row = at_ / kColumns;
        if (!vertical) {
            const int to = column - way;
            if (to < 0 || to >= kColumns) return c.sounds.play("interfaceerr");
            if (!there(first_ + row * kColumns + to)) return c.sounds.play("interfaceerr");
            at_ = row * kColumns + to;
        } else if (const int to = row - way; to >= 0 && to < kRows) {
            if (!there(first_ + to * kColumns + column)) return c.sounds.play("interfaceerr");
            at_ = to * kColumns + column;
        } else {
            const int first = first_ + (to < 0 ? -kColumns : kColumns);
            if (first < 0 || first >= rows() * kColumns - kColumns * (kRows - 1)) return c.sounds.play("interfaceerr");
            first_ = first;
            while (!there(chosen())) at_--;  // the last row may be a short one
        }
        c.sounds.play("interfacescroll");
    }
    void onPress(size_t player, bool accept) override {
        if (!accept) return Page::onPress(player, false);
        if (locked(chosen()) || fixed()) return c.sounds.play("interfaceerr");
        const bool off = enabled(chosen());
        for (const size_t number : numbers(chosen())) c.state.rules.weaponsOff.set(number, off);
        c.sounds.play("interfaceselect");
    }
    void onStep() override { girder_.step(c.sounds, age()); }

private:
    // A place on the page, counted from the first: the weapons, then the groups
    int weapons() const { return static_cast<int>(c.lists.weapons.size()); }
    int places() const { return weapons() + static_cast<int>(kGroups.size()); }
    int rows() const { return (places() + kColumns - 1) / kColumns; }
    bool there(int place) const { return place < places(); }
    int chosen() const { return first_ + at_; }
    const ListedWeapon* weapon(int place) const { return place < weapons() ? &c.lists.weapons[static_cast<size_t>(place)] : nullptr; }
    const Group& group(int place) const { return kGroups.at(static_cast<size_t>(place - weapons())); }

    // The weapons that a place stands for. The first group is all there are; which of the others one beyond the original's 32 belongs to is not known
    const char* unavailable(const ListedWeapon& w) const {
        if (!w.later) return nullptr;
        if (!c.later()) return "needs_later";
        return c.state.rules.overdrive() ? nullptr : "needs_overdrive";
    }
    std::vector<size_t> numbers(int place) const {
        if (const ListedWeapon* w = weapon(place)) return {static_cast<size_t>(w->number)};
        std::vector<size_t> out;
        const uint32_t bits = group(place).weapons;
        for (const ListedWeapon& w : c.lists.weapons)
            if (!unavailable(w) && (bits == kAll || (w.number < 32 && (bits >> w.number & 1)))) out.push_back(static_cast<size_t>(w.number));
        return out;
    }
    bool locked(int place) const { return weapon(place) && (unavailable(*weapon(place)) || locks_.weaponLocked(weapon(place)->number)); }
    bool enabled(int place) const {
        const std::vector<size_t> all = numbers(place);
        return std::none_of(all.begin(), all.end(), [&](size_t n) { return c.state.rules.weaponsOff.has(n); });
    }

    bool fixed() const { return c.state.room && c.state.room->fixed; }

    Record locks_;
    int first_ = 0, at_ = 0;  // slot of the first picture; the chosen picture, counted from there
    Girder girder_;
};

void Weapons::draw(Canvas& canvas, double now) const {
    canvas.wall();
    const float light = pulse(now);
    for (int place = 0; place < kColumns * kRows; place++) {
        const float left = static_cast<float>(place % kColumns) * 114 + 92, top = static_cast<float>(place / kColumns) * 102 + 92;
        const int id = first_ + place;
        if (!there(id)) break;
        const bool on = !locked(id) && enabled(id);
        canvas.picture("weaponframe", left, top, left + 128, top + 128);
        canvas.picture(on ? "weaponbuttonenabled" : "weaponbuttondisabled", left, top, left + 128, top + 128);
        const float away = on ? 0 : -8, size = place == at_ ? light : 1;
        const float x = left + 64 + away, y = top + 64 + away;
        if (const ListedWeapon* w = weapon(id)) {
            const float half = size * 32;
            const std::string& icon = locked(id) ? w->locked : w->open;
            if (canvas.has(icon)) canvas.picture(icon, x - half, y - half, x + half, y + half);
            else canvas.text(w->name, colour::kBlack, x, y - canvas.lineHigh(size) / 2, {.scale = size, .centred = true, .maxWidth = 82});
        } else {
            const Group& several = group(id);
            const std::string& words = c.texts[several.words];
            const float high = canvas.textSize(words, size)[1];
            canvas.text(words, colour::kBlack, x, y - high / 2, {.scale = size, .centred = true, .wide = several.wide, .maxWidth = 82});
        }
    }

    const int id = chosen();
    std::string title;
    if (weapon(id) && unavailable(*weapon(id))) title = Texts::fill(c.texts[unavailable(*weapon(id))], {weapon(id)->name});
    else if (std::lrint((now - lastInput()) * 0.5) & 1) title = c.texts[0x82];
    else if (!weapon(id)) title = c.texts[kGroupNames + id - weapons()];
    else title = weapon(id)->name + " (" + c.texts[locked(id) ? 0x6b : enabled(id) ? 0x61 : 0x62] + ")";
    girder_.draw(canvas, since(now), title);

    if (fixed()) {
    } else if (!weapon(id)) drawHint(canvas, now, 480, 410, 1, c.texts["toggle"], Pad::A);
    else if (!locked(id)) drawHint(canvas, now, 480, 410, 1, c.texts[enabled(id) ? "disable" : "enable"], Pad::A);
    drawHint(canvas, now, 60, 410, 1, c.texts["back"], Pad::B);

    const bool above = first_ > 0, below = first_ + kColumns * kRows < places();
    for (const bool down : {false, true}) {
        const bool more = down ? below : above;
        const float size = more ? light : 1;
        canvas.turned(more ? "eveset-arrow-on" : "eveset-arrow-off", 576, down ? 400 : 115, size * 17.5f, size * 21.5f,
                      {.part = {0.21875f, 0.203125f, 0.765625f, 0.875f}, .turn = down ? -1.5707963f : 1.5707963f});
    }
}

}  // namespace

std::unique_ptr<Page> makeWeapons(Context& context) {
    auto page = std::make_unique<Weapons>(context);
    page->back = PageId::EventSettings;
    return page;
}

}  // namespace rerun::shell

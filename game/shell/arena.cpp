// Which arena (0x33ad0, moves 0x262e0, presses 0x20310, picture 0x1f6c0): four plates fall down over the page of the events, one
// for each world with its three arenas; on the way back they go up again. If there are more worlds or arenas than that, the plates
// show a part of them that moves along with the choice.
#include <algorithm>
#include <cmath>
#include <tuple>

#include "shell/pages.h"

namespace rerun::shell {
namespace {

constexpr double kStep = 1.0 / kStepsPerSecond;
constexpr double kLeaving = 1.25;
constexpr Argb kSteel = 0xff7d7986;
constexpr size_t kPlates = 4, kHoles = 3;  // of a plate, one above the other
constexpr size_t kPieces = 5;
constexpr int kAreaNames = 147;
constexpr float kHalfTurn = 3.1415927f;

struct Piece {
    float x, y, wide, high;  // y when the plate is down
};
constexpr std::array<Piece, kPieces> kPlate{{{0, -7, 128, 384}, {128, -7, 64, 256}, {128, 249, 64, 128}, {128, 377, 64, 64}, {0, 377, 128, 64}}};
constexpr float kIcon = 90, kFoot = 441, kEach = 160;  // from one plate to the next
// Boss Bash hangs in the middle, once all others are won (PS2 0x128fa8)
constexpr float kBossX = 330, kBossY = 300, kBossHalf = 40;
// The middles of the icons. They belong to the art of each world's plate; a world after the fourth has its art made like one of these
constexpr std::array<std::array<std::array<float, 2>, kHoles>, kPlates> kIconPlaces{{
    {{{88, 157}, {84, 249}, {88, 343}}}, {{{247, 157}, {243, 245}, {246, 334}}}, {{{412, 142}, {404, 237}, {408, 329}}}, {{{561, 155}, {561, 234}, {560, 335}}}}};

class Arena : public Page {
public:
    Arena(Context& context, std::unique_ptr<Page> under) : Page(context), under_(std::move(under)), before_{context.state.world, context.state.arena}, moved_(context.now()) {
        const Record locks = c.state.locks();
        const bool usual = c.state.which().variant == match::Variant::Usual;
        // The first version has no Boss Bash, so neither do its rules.
        bossOpen_ = c.state.rules.overdrive() && c.lists.arena(3, 3) && (!c.state.room || (c.later() && !series())) && !c.state.arenaLocked(3, 3);
        bossWon_ = usual && locks.bossBashWon(c.state.mode());
        if (!bossOpen_ && onBoss()) c.state.world = 0, c.state.arena = 0;
        if (c.state.arenaLocked(c.state.world, c.state.arena)) {
            for (const auto& a : c.lists.arenas)
                if (!c.state.arenaLocked(a.world, a.place)) {
                    c.state.world = a.world, c.state.arena = a.place;
                    break;
                }
        }
        const auto players = std::count_if(c.state.characters.begin(), c.state.characters.end(), [](const auto& id) { return id.has_value(); });
        for (size_t world = 0; world < c.lists.worlds(); world++) {
            const bool open = usual && !c.state.room && players == 1 && locks.worldWon(c.state.mode(), world);
            const ListedArena* first = c.lists.arena(world, 0);
            plates_.push_back(std::string("shelllvlsel-") + (open ? "g" : "") + (first ? first->plate : ""));
        }
        girder.icon = std::string(kEventIcons[static_cast<size_t>(c.state.event)]) + "a";
        girder.framed = true;
    }
    void draw(Canvas& canvas, double now) const override;
    void tap(float x, float y) override {
        if (leaving_) return;
        if (bossOpen_ && std::abs(x - kBossX) < kBossHalf && std::abs(y - kBossY) < kBossHalf) {
            c.state.world = 3, c.state.arena = 3;
            return press(0, true);
        }
        for (size_t plate = 0; plate < kPlates; ++plate) {
            const size_t world = firstWorld() + plate;
            if (world >= plates_.size()) break;
            for (size_t hole = 0; hole < kHoles; ++hole) {
                const size_t arena = firstArena(world) + hole;
                if (!c.lists.arena(world, arena) || match::isBossBash(world, arena)) continue;
                const auto [home, top] = kIconPlaces[world % kPlates][hole];
                const float centre = home - 160 * static_cast<float>(world % kPlates) + 160 * static_cast<float>(plate);
                if (std::abs(x - centre) > kIcon / 2 || std::abs(y - top - (down(plate, c.now()) - 1) * kFoot) > kIcon / 2) continue;
                c.state.world = world;
                c.state.arena = arena;
                return press(0, true);
            }
        }
    }

protected:
    void onMove(size_t, int way, bool vertical) override {
        if (leaving_) return;
        moved_ = c.now();
        State& s = c.state;
        if (series() && vertical) return c.sounds.play("interfaceerr");
        size_t& at = vertical ? s.arena : s.world;
        const size_t to = at - static_cast<size_t>(way);
        if (onBoss()) {  // PS2 0x129940: from here it goes on beside it, to the lowest icons of the jungle and of Transylvania
            if (vertical && way < 0) return c.sounds.play("interfaceerr");
            s.world = !vertical && way < 0 ? 2 : 1, s.arena = vertical ? 1 : 2;
            return c.sounds.play("interfacescroll");
        }
        if (bossOpen_ && !vertical && s.arena == 2 && ((s.world == 1 && to == 2) || (s.world == 2 && to == 1))) {
            s.world = 3, s.arena = 3;
            return c.sounds.play("interfacescroll");
        }
        if (to >= (vertical ? places(s.world) : c.lists.worlds())) return c.sounds.play("interfaceerr");
        at = to;
        s.arena = std::min(s.arena, places(s.world) - 1);
        c.sounds.play("interfacescroll");
    }
    void onPress(size_t player, bool accept) override {
        if (leaving_) return;
        if (!accept) {
            if (c.state.room) std::tie(c.state.world, c.state.arena) = before_;
            leaving_ = c.now();
            return;
        }
        if (locked(c.state.world, c.state.arena)) {
            c.sounds.play("interfaceerr");
            return;
        }
        if (c.state.room) {  // back to the page under it
            leaving_ = c.now();
            c.sounds.play("interfaceselect");
            return;
        }
        Page::onPress(player, true);
    }
    void onStep() override {
        for (size_t plate = 0; plate < kPlates; plate++) {
            const float before = down(plate, c.now() - kStep), now = down(plate, c.now());
            if ((before < 0.93f && now >= 0.93f) || (leaving_ && before > 0.07f && now <= 0.07f)) c.sounds.play("breaksteelb");
        }
        if (!leaving_) girder.step(c.sounds, age() - 1);
        else if (c.now() - *leaving_ > kLeaving) Page::onPress(0, false);
    }

private:
    bool series() const { return c.state.room && c.state.room->tournament; }  // a whole plate is chosen
    bool onBoss() const { return match::isBossBash(c.state.world, c.state.arena); }
    size_t places(size_t world) const { return c.lists.places(world) - (c.lists.arena(world, 3) && match::isBossBash(world, 3)); }  // on its plate
    bool locked(size_t world, size_t arena) const { return c.state.arenaLocked(world, arena); }
    // 0 to 1: how far the page is there
    double there(double now) const { return leaving_ ? 1 - std::clamp((now - *leaving_) / kLeaving, 0.0, 1.0) : since(now); }
    float down(size_t plate, double now) const {
        const double t = there(now) - static_cast<double>(plate) * 0.25;
        if (t < 0) return 0;
        const Fall f = fall(t * 2.5, 1 / 12.0f);
        return f.fallen - std::abs(f.high - 1);
    }

    std::unique_ptr<Page> under_;  // what the plates fall over
    std::pair<size_t, size_t> before_;
    // The first that is shown, so that the chosen one is
    size_t firstWorld() const { return c.state.world < kPlates ? 0 : c.state.world - (kPlates - 1); }
    size_t firstArena(size_t world) const { return world != c.state.world || c.state.arena < kHoles || onBoss() ? 0 : c.state.arena - (kHoles - 1); }

    std::vector<std::string> plates_;  // by world
    bool bossOpen_ = false, bossWon_ = false;
    Girder girder;
    double moved_;
    std::optional<double> leaving_;
};

void Arena::draw(Canvas& canvas, double now) const {
    const double shown = there(now);
    if (shown < 1 || down(kPlates - 1, now) < 1) under_->draw(canvas, now);  // also while the last plate still bounces
    // Ours: beside the 4:3 part closed plates come down with the outer ones
    const int beside = static_cast<int>(std::ceil(std::max(0.0f, -canvas.left()) / kEach));
    const auto closed = [&](int place, float foot) {
        const float left = kEach * static_cast<float>(place), up = foot - kFoot;
        if (foot <= 0) return;
        if (up > canvas.top() - kPlate[0].y) canvas.area(left, canvas.top(), left + kEach, up, kSteel);
        canvas.picture("arena-shut", left, up + kPlate[0].y, left + 192, up + kFoot);
    };
    for (int i = beside; i > 0; i--) closed(-i, down(0, now) * kFoot);

    const float light = pulse(now - moved_, 0.1875f, 0.5f);
    for (size_t plate = 0; plate < kPlates; plate++) {
        const size_t world = firstWorld() + plate;
        const float foot = down(plate, now) * kFoot, up = foot - kFoot, left = kEach * static_cast<float>(plate);
        if (foot <= 0 || world >= plates_.size()) continue;
        const Canvas::Look dark{.colour = series() && world != c.state.world ? 0xfe707070 : colour::kPicture};  // only the chosen one is lit
        for (size_t i = 0; i < kPieces; i++) {
            const Piece& p = kPlate[i];
            canvas.picture(plates_[world] + std::to_string(i + 1), left + p.x, up + p.y, left + p.x + p.wide, up + p.y + p.high, dark);
        }
        for (size_t hole = 0; hole < kHoles; hole++) {
            const size_t arena = firstArena(world) + hole;
            const ListedArena* listed = c.lists.arena(world, arena);
            if (!listed || match::isBossBash(world, arena)) continue;
            const auto [atHome, y] = kIconPlaces[world % kPlates][hole];
            const float x = atHome - 160 * static_cast<float>(world % kPlates) + left;
            const bool chosen = world == c.state.world && (series() || arena == c.state.arena);
            const float half = kIcon / 2 * (chosen ? light : 1);
            canvas.turned(locked(world, arena) ? "shelllvlsel-locked" : listed->icon, x, y + up, half, half, dark);
        }
    }
    for (int i = 0; i < beside; i++) closed(static_cast<int>(kPlates) + i, down(kPlates - 1, now) * kFoot);
    if (bossOpen_ && down(kPlates - 1, now) >= 1) {
        const float half = 40 * (onBoss() ? light : 1);
        // On PS2 the present stands in a hatch; HD shows it alone
        if ((c.disc.later() ? *c.disc.later() : c.disc).layout() == pita::Layout::Overdrive)
            canvas.picture(std::string("shelllvlsel-icon-sp4") + (bossWon_ ? "gld" : "gry"), kBossX - kBossHalf, kBossY - kBossHalf, kBossX + kBossHalf, kBossY + kBossHalf);
        canvas.turned(c.disc.bossPicture("bonuslvl"), kBossX, kBossY, half, half);
    }
    for (int i = -beside; i < static_cast<int>(kPlates) + beside; i++) {
        const float left = kEach * static_cast<float>(i);
        canvas.picture("shelllvlsel-tooth", left + 128, 377, left, 441);
        canvas.picture("shelllvlsel-tooth", left + 32, 377, left + 160, 441);
    }
    canvas.area(canvas.left(), 441, canvas.right(), canvas.bottom(), kSteel);

    // Ours, only when there is more than the plates can show: which way it goes on
    const bool wide = c.lists.worlds() > kPlates, high = places(c.state.world) > kHoles;
    const auto arrow = [&](float x, float turn, bool more) {
        canvas.turned(more ? "eveset-arrow-on" : "eveset-arrow-off", x, 459, 14, 17, {.part = {0.21875f, 0.203125f, 0.765625f, 0.875f}, .turn = turn});
    };
    if (wide) arrow(270, 0, c.state.world > 0), arrow(370, kHalfTurn, c.state.world + 1 < c.lists.worlds());
    if (high) arrow(304, kHalfTurn / 2, c.state.arena > 0), arrow(336, -kHalfTurn / 2, c.state.arena + 1 < places(c.state.world));

    const bool noBoss = !c.lists.arena(3, 3) || (c.state.room && !c.later());
    if (!wide && !high && !series() && (noBoss || !c.state.rules.overdrive()) && shown > 1)
        canvas.text(Texts::fill(c.texts[noBoss ? "needs_later" : "needs_overdrive"], {c.texts["boss_bash"]}), colour::kWhite, 320, 442,
                    {.scale = 0.75f, .centred = true, .shadow = true, .maxWidth = 494});

    if (shown > 1) {
        const bool name = shown >= 2 && now - lastInput() <= 4;
        const ListedArena* chosen = c.lists.arena(c.state.world, c.state.arena);
        girder.draw(canvas, shown - 1, name && series() ? c.texts[kAreaNames + static_cast<int>(c.state.world)] : name && chosen ? chosen->name : c.texts[series() ? "tournament" : "select_arena"]);
    }

    for (size_t p = 0; p < kSeats; p++) {
        const float left = 136 + 96 * static_cast<float>(p);
        const auto id = c.state.characters[p];
        if (c.state.room && !id) continue;  // there are more than these
        canvas.picture("shelllvlsel-nut", left, 356, left + 80, 436);
        canvas.picture(id ? c.lists.characters[*id].head : "miscnoplayer", left, 356, left + 80, 436);
    }
    for (int i = 0; i <= beside; i += 2) {
        const float away = kEach * static_cast<float>(i);
        canvas.picture("shelllvlsel-screw", 12 - away, 436, 44 - away, 468);
        canvas.picture("shelllvlsel-screw", 596 + away, 436, 628 + away, 468);
    }
    if (down(kPlates - 1, now) >= 1) {
        if (!locked(c.state.world, c.state.arena)) drawHint(canvas, now, 500, 410, 1, c.texts[c.state.room ? "accept" : "play_arena"], Pad::A);
        drawHint(canvas, now, 56, 410, 1, c.texts["back"], Pad::B);
    }
}

}  // namespace

void drawArena(Canvas& canvas, const Context& c, const ListedArena& arena, float x, float y, float half) {
    if (match::isBossBash(arena.world, arena.place)) return canvas.turned(c.disc.bossPicture("bonuslvl"), x, y, half, half);
    constexpr float kAround = 52;  // of its plate
    const size_t plate = arena.world % kPlates;
    const auto [atHome, middle] = kIconPlaces[plate][std::min(arena.place, kHoles - 1)];
    const float home = atHome - kEach * static_cast<float>(plate), size = half / kAround;
    const float left = std::clamp(home - kAround, 0.0f, kEach - 2 * kAround), top = middle - kAround;
    canvas.area(x - half - 3, y - half - 3, x + half + 3, y + half + 3, 0xff393840);
    canvas.area(x - half - 2, y - half - 2, x + half + 2, y + half + 2, kSteel);
    for (size_t i = 0; i < kPieces; i++) {
        const Piece& p = kPlate[i];
        const float x0 = std::max(left, p.x), x1 = std::min(left + 2 * kAround, p.x + p.wide), y0 = std::max(top, p.y), y1 = std::min(top + 2 * kAround, p.y + p.high);
        if (x0 >= x1 || y0 >= y1) continue;
        canvas.picture("shelllvlsel-" + arena.plate + std::to_string(i + 1), x - half + (x0 - left) * size, y - half + (y0 - top) * size, x - half + (x1 - left) * size, y - half + (y1 - top) * size,
                       {.part = {(x0 - p.x) / p.wide, (y0 - p.y) / p.high, (x1 - p.x) / p.wide, (y1 - p.y) / p.high}});
    }
    canvas.turned(arena.icon, x - half + (home - left) * size, y, kIcon / 2 * size, kIcon / 2 * size);
}

void drawArenas(Canvas& canvas, const Context& c, size_t world, std::optional<size_t> place, float top, float size) {
    const size_t many = place ? 1 : kHoles;
    for (size_t i = 0; i < many; i++) {
        const ListedArena* arena = c.lists.arena(world, place.value_or(i));
        if (!arena) continue;
        const float x = (kBoardLeft + kBoardRight) / 2 + (static_cast<float>(i) - static_cast<float>(many - 1) / 2) * (size + 11);
        drawArena(canvas, c, *arena, x, top + size / 2, size / 2);
    }
}

std::unique_ptr<Page> makeArena(Context& context, std::unique_ptr<Page> under) {
    const bool teams = context.state.teamsPlay();
    if (!under) under = teams ? makeTeams(context, true) : makeEvent(context, true);
    auto page = std::make_unique<Arena>(context, std::move(under));
    page->next = PageId::Match, page->back = context.state.room ? PageId::EventSettings : teams ? PageId::Teams : PageId::Event;
    return page;
}

}  // namespace rerun::shell

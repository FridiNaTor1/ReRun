#include "shell/winner.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <utility>

#include "pita/parts.h"
#include "shell/devices.h"
#include "shell/pages.h"
#include "view/event_texts.h"

namespace rerun::shell {
namespace {

constexpr Argb kGreenWords = 0x22da25, kOrange = 0xffffc500;
constexpr Argb kOwn = 0xffffffff, kGained = 0xff22da25;  // ours: who plays here; what a level of a tournament has brought
constexpr float kQuarter = 0.25f;  // the frames lean so far, radians
constexpr size_t kTeamsInColumn = 4;  // at the winner page; more take two columns
constexpr float kCrossing = 0.45f;  // of a drop: it hits the ground, and is heard

// 0x121c40 with the whole screen: places that keep away from its edges
constexpr float mx(float x) { return 32 + x * 0.9f; }
constexpr float my(float y) { return 24 + y * 0.9f; }

// The rank of a weapon among those that have a picture (0x27b9e8)
constexpr std::array<uint8_t, 32> kWeaponPicture{0,  0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 0,  12, 13,
                                                 14, 15, 0,  16, 0,  17, 18, 0,  19, 20, 21, 22, 23, 24, 0,  25};

constexpr uint64_t kKey = uint64_t{3} << 62;
enum Section : uint8_t { kGate = 1, kGirder, kArrows, kFrames, kTableRow, kOpened };
constexpr uint64_t keyOf(Section section, size_t number) { return kKey | uint64_t{section} << 32 | number << 4; }

std::string playerSign(int player) { return player < 0 ? std::string() : " (" + std::to_string(player + 1) + "P)"; }

}  // namespace

Drop dropped(float t, float strength) {
    Drop out;
    if (t < 0.5f) {
        out.way = t + t;
        return out;
    }
    if (t > 1) return out;
    const float over = strength + 1, under = 1 - strength, at = 2 * (t - 0.5f);
    const auto piece = [](float part, float a, float b, float c) {
        const float rest = 1 - part;
        return rest * rest * a + 2 * rest * part * b + part * part * c;
    };
    if (at <= 1.0f / 3) out.high = piece(at * 3, 1, under, (under + over) / 2);
    else if (at <= 2.0f / 3) out.high = piece((at - 1.0f / 3) * 3, (under + over) / 2, over, (over + 1) / 2);
    else out.high = piece((at - 2.0f / 3) * 3, (over + 1) / 2, 1, 1);
    out.wide = 1 / std::sqrt(out.high);
    return out;
}

struct WinnersScene::Sign {
    float seconds, page;  // since the match stands still, since the page began
    Drop girder;
    float girderY;        // its lower edge
    long half;            // half beats of the music
};

WinnersScene::WinnersScene(const Context& context, const Canvas& canvas, const LevelData& arena, match::Event event, bool demo, std::vector<Opened> opened)
    : c_(context), canvas_(canvas), event_(event), demo_(demo), opened_(std::move(opened)) {
    for (const auto& [name, pack] : arena.packs()) {
        if (values_) break;
        values_ = pita::function(*pack, "rh_winController");
        if (values_) pack_ = pack;
    }
    for (const Opened& o : opened_) shown_.push_back(shownFor(o));
}

const std::string* WinnersScene::sprite(std::string_view field) const {
    const pita::Object* texture = pack_ ? pita::referred(*pack_, *values_, field) : nullptr;
    return texture ? &pita::pictureOf(*texture) : nullptr;
}

// The controller's pack has a mesh that is never drawn: its two parts only hold these
const std::string* WinnersScene::unlockPicture(size_t part, size_t index) const {
    if (!pack_ || !pack_->mesh || part >= pack_->mesh->parts.size()) return nullptr;
    const pita::References& all = pack_->mesh->parts[part].textures;
    return index < all.size() && all[index] < pack_->objects.size() ? &pita::pictureOf(pack_->objects[all[index]]) : nullptr;
}

// 0x744a0
WinnersScene::Shown WinnersScene::shownFor(const Opened& o) const {
    constexpr int kArenas = static_cast<int>(match::kArenasInWorld);
    const Texts& t = c_.texts;
    const auto modeIcon = [&](pita::GameMode mode) {
        return sprite(mode == pita::GameMode::Smacks ? "spriteSmackOn" : mode == pita::GameMode::Race ? "spriteRaceIcon" : "spriteFlagIcon");
    };
    const auto modeName = [&](pita::GameMode mode) { return t[mode == pita::GameMode::Smacks ? 0x2e : mode == pita::GameMode::Race ? 0x2f : 0x30]; };
    switch (o.kind) {
        case Opened::Kind::Arena: {
            if (o.number == kBossBash) return {Texts::fill(t[0x3e], {t["boss_bash"], modeName(o.mode)}), modeIcon(o.mode)};
            const int world = o.number / kArenas, arena = o.number % kArenas;
            if (arena == 0) {
                const auto* first = c_.lists.arena(static_cast<size_t>(world), 0);
                return {Texts::fill(t[0x3e], {t[0x87 + o.number], modeName(o.mode)}), modeIcon(o.mode), first ? &first->icon : nullptr};
            }
            return {Texts::fill(t[0x3e], {t[0x87 + o.number], modeName(o.mode)}), modeIcon(o.mode), unlockPicture(1, static_cast<size_t>(world * 2 + arena - 1))};
        }
        case Opened::Kind::Character: return {Texts::fill(t[0x40], {t[0x97 + o.number]}), unlockPicture(1, static_cast<size_t>(o.number + 2))};
        case Opened::Kind::Weapon: {
            const std::string& name = t[9 + o.number];
            for (const auto& w : c_.lists.weapons) {
                if (w.number != o.number || !w.later) continue;
                if (!c_.disc.hasLaterWeapons()) return {Texts::fill(t["needs_later"], {name})};
                return {Texts::fill(t[0x3f], {name}), &w.open};
            }
            return {Texts::fill(t[0x3f], {name}), unlockPicture(0, kWeaponPicture.at(static_cast<size_t>(o.number)))};
        }
        case Opened::Kind::Film: return {Texts::fill(t["won_film"], {t[0xac + o.number]}), unlockPicture(1, 12)};
        case Opened::Kind::Look: return {Texts::fill(t[0xb9], {t[0xba + o.number]})};
    }
    return {};
}

std::string WinnersScene::nameOf(const world::SeenEnd::Row& row) const {
    if (together_ && row.standing && *row.standing < together_->names.size() && !together_->names[*row.standing].empty()) return together_->names[*row.standing];
    return (row.car ? c_.texts.driverName(pita::driverOf(*row.car)) : std::string()) + playerSign(row.player);
}

// Four a second; ours when there are more than the original ever has: all are there after as long as seven would take
float WinnersScene::tableRate() const { return dropping() > 7 ? 4 * static_cast<float>(dropping()) / 7 : 4; }

size_t WinnersScene::dropping() const {
    if (!seen_) return 0;
    if (page_ == kWeapons) return seen_->weapons.size();
    return event_.variant == match::Variant::Teams ? blocks().size() : lines().size();
}

WinnersScene::Line WinnersScene::lineOf(const world::SeenEnd::Row& row) const {
    Line out;
    out.car = row.car, out.score = row.score, out.team = row.team;
    if (!together_) {
        out.sign = playerSign(row.player);
        return out;
    }
    if (!row.standing) return out;
    if (*row.standing < together_->names.size()) out.name = together_->names[*row.standing];
    out.mine = *row.standing < together_->mine.size() && together_->mine[*row.standing];
    return out;
}

WinnersScene::Line WinnersScene::entrant(size_t index, size_t place) const {
    const match::Tournament::Entrant& e = together_->table.entrants.at(index);
    Line out;
    const auto at = static_cast<size_t>(std::ranges::find(together_->entrants, index) - together_->entrants.begin());
    if (at < seen_->cars.size()) out.car = seen_->cars[at];
    out.name = e.name, out.score = e.total(), out.gained = e.last(), out.place = place + 1, out.team = e.team;
    out.mine = at < together_->mine.size() && together_->mine[at] && !e.name.empty();
    return out;
}

std::vector<WinnersScene::Line> WinnersScene::lines() const {
    std::vector<Line> out;
    if (!together_ || !together_->tournament) {
        for (const auto& row : seen_->table) out.push_back(lineOf(row));
        return out;
    }
    // Seven, and below them who plays here and is not among them
    for (const auto& placed : together_->table.ranking()) {
        Line line = entrant(placed.index, placed.place);
        if (out.size() < kPlaces || line.mine) out.push_back(std::move(line));
        if (out.size() == kPlaces + 4) break;
    }
    return out;
}

std::vector<WinnersScene::Block> WinnersScene::blocks() const {
    std::vector<Block> out;
    if (together_ && together_->tournament) {
        for (const auto& placed : together_->table.ranking()) {
            const auto& team = together_->table.teams[placed.index];
            Block& block = out.emplace_back(Block{static_cast<int>(placed.index + 1), team.total(), team.last(), placed.place + 1, {}});
            for (const auto& member : together_->table.members(static_cast<uint8_t>(placed.index + 1))) block.members.push_back(entrant(member.index, member.place));
        }
        return out;
    }
    for (const auto& row : seen_->table) {
        auto block = std::ranges::find(out, static_cast<int>(row.team), &Block::team);
        if (block == out.end()) block = out.insert(out.end(), Block{row.team, 0, 0, 0, {}});
        block->sum += row.score;
        block->members.push_back(lineOf(row));
    }
    return out;
}

std::string WinnersScene::levelName() const {
    const size_t levels = together_->table.levels();
    if (levels > match::kTournamentLevels) return c_.texts["tournament"];
    return c_.texts["tournament"] + "  " + std::to_string(levels) + "/" + std::to_string(match::kTournamentLevels);
}

void WinnersScene::sound(std::string_view field) {
    const pita::Object* object = pack_ ? pita::referred(*pack_, *values_, field) : nullptr;
    if (!object) return;
    world::Heard& heard = heard_.emplace_back();
    heard.sound = object, heard.volume = pita::soundLook(*object).volume, heard.pitch = pita::soundLook(*object).pitch;
}

void WinnersScene::step(const world::Picture& picture) {
    if (!picture.end || end_ != End::None) return;
    heard_.clear(), spoken_.clear();
    if (std::exchange(clicked_, false)) sound("soundClick");
    const world::SeenEnd& end = *picture.end;
    seen_ = end, stood_ = end.steps, beat_ = picture.beat;

    constexpr float kStep = 1.0f / kStepsPerSecond;
    const auto crosses = [&](float at, float rate) { return at >= kCrossing && at - rate * kStep < kCrossing; };
    const float t = onPage();
    if (crosses(seconds() * 1.5f, 1.5f)) bump();
    float wait = 43200;  // `winPauseDelay` 0x2bf028, by the settings in the disc's smallFiles.dat
    if (demo_) wait = atTable() ? 8 : 16;
    if (together_ && together_->goesOn && !atTable()) wait = 5;
    if (atTable()) {
        const float rate = tableRate();
        const size_t count = dropping();
        const float first = t * rate - static_cast<float>(count);
        if (page_ == kTable && count && end.voice >= 0 && crosses(first - 1, rate))
            spoken_.push_back({static_cast<uint8_t>(end.voice), 9, 1, end.camera.place.position, true});
        bool any = false;
        for (size_t i = 0; i < count; i++) any |= first + static_cast<float>(i) > 0 && crosses(first + static_cast<float>(i), rate);
        if (any) bump();
    } else if (page_ > 0) {
        wait = 6;
        for (const float later : {0.0f, 0.25f, 0.5f})
            if (t > later && crosses((t - later) * 2, 2)) bump();
    }
    if (wait <= t) next(false);
}

void WinnersScene::press(bool again) {
    if (!listens() || end_ != End::None) return;
    if (together_ && (again || (page_ == kTable && together_->goesOn))) return;
    clicked_ = true;
    next(again);
}

void WinnersScene::next(bool again) {
    pageFrom_ = static_cast<int>(stood_);
    if (last()) {
        end_ = again ? End::Again : End::Leave;
        return;
    }
    page_ = page_ == kTable ? kWeapons : page_ < static_cast<int>(shown_.size()) ? page_ + 1 : kTable;
}

void WinnersScene::draw(int width, int height, bool touching) const {
    canvas_.touching = touching;
    if (!seen_ || !pack_) return;
    canvas_.size(width, height), canvas_.buttons = buttonsOf(c_.state, c_.now(), 0, true);
    Sign s{seconds(), onPage(), {}, 0, 0};
    s.girder = dropped(s.seconds * 1.5f, 0.125f);
    s.girderY = (s.girder.way - (s.girder.high - 1)) * 226 - 128;
    s.half = std::lrint((beat_ - 1.0f / 24) * 2 - 0.5f);
    if (atTable()) drawGate(s);
    drawGirder(s);
    // HD 0x382fd8: at the left, clear of the rows. What is open now has its lock there
    if (!last()) button(s, seen_->later && (atTable() || !page_) ? 10 : 490, 432, c_.texts["go_on"], 0);
    if (page_ == kTable) drawTable(s);
    else if (page_ == kWeapons) drawWeapons(s);
    else if (page_ > 0) drawOpened(s);
}

// Two plates with a jagged edge, from both sides. On a wider screen they come from its edges
void WinnersScene::drawGate(const Sign& s) const {
    const std::string* gate = sprite("spriteGate");
    if (!gate) return;
    constexpr float kJags = 68, kHigh = 480 / 5.5f, kPlain = 0.008f;  // the picture's width, how high one is, and a part of it without a jag
    const Drop drop = dropped(s.page * 1.5f, 1.0f / 12);
    const float shut = drop.way - std::abs(drop.high - 1);
    const auto plate = [&](float from, float way, float lift, size_t key) {  // `way`: how far it reaches, below 0 to the left
        const float top = canvas_.top(), bottom = canvas_.bottom(), edge = (way < 0 ? -kJags : kJags) * (1 - kPlain);  // its first column would mix with the last
        const PictureLook look{.colour = colour::kWhite, .part = {kPlain, top / kHigh + lift, 1, bottom / kHigh + lift}, .repeat = true, .key = keyOf(kGate, key)};
        PictureLook plain = look;
        plain.part[2] = kPlain, plain.key = keyOf(kGate, key + 1);
        canvas_.picture(*gate, from - edge, top, from + way - edge + (way < 0 ? -1.0f : 1.0f), bottom, plain);  // a little below the other: no gap
        canvas_.picture(*gate, from + way - edge, top, from + way, bottom, look);
    };
    plate(canvas_.left(), shut * (555 - canvas_.left()), 0, 0);
    plate(canvas_.right(), -shut * (canvas_.right() - 520), -0.5f, 2);
}

void WinnersScene::drawGirder(const Sign& s) const {
    const float y = s.girderY;
    const auto show = [&](const std::string* name, float left, float top, float right, float bottom, const PictureLook& look) {
        if (name) canvas_.picture(*name, left, top, right, bottom, look);
    };
    const auto turned = [&](const std::string* name, float x, float high, float halfWidth, float halfHeight, const PictureLook& look) {
        if (name) canvas_.turned(*name, mx(x), my(high), halfWidth, halfHeight, look);
    };
    show(sprite("spriteGirderHolder"), 290, y - 136, 349, y - 40, {.colour = colour::kWhite, .key = keyOf(kGirder, 0)});
    constexpr float kPiece = 640 / 4.5f;
    show(sprite("spriteGirder"), canvas_.left(), y - 74, canvas_.right(), y,
         {.colour = colour::kWhite, .part = {canvas_.left() / kPiece, 0, canvas_.right() / kPiece, 1}, .repeat = true, .key = keyOf(kGirder, 1)});

    const Texts& t = c_.texts;
    const bool tournament = together_ && together_->tournament;
    std::string words = tournament ? levelName() : t[page_ == kWeapons ? "weapon_smacks" : "wrap_up"];
    Argb cover = 0xff;
    const bool teams = event_.variant == match::Variant::Teams && !seen_->table.empty();
    const bool odd = s.half & 1;
    if (!atTable()) {
        words = teams ? Texts::fill(t["team_wins"], {view::teamName(t, seen_->winner.team)}) : Texts::fill(t["wins"], {nameOf(seen_->winner), ""});
        const bool champion = tournament && together_->champion;
        if (champion) words = Texts::fill(t["tournament_won"], {teams ? view::teamName(t, seen_->winner.team) : nameOf(seen_->winner)});
        if ((event_.mode == pita::GameMode::Smacks || champion) && (s.half & 15) > 7) {
            if (!odd) cover = 0x80;
            int score = 0;
            for (const auto& row : seen_->table)
                if (&row == &seen_->table.front() || (teams && row.team == seen_->table.front().team)) score += row.score;
            if (champion) words = levelName();
            else if (!seen_->table.empty()) words = Texts::fill(t["smacks"], {std::to_string(score)});
        }
    }
    canvas_.text(words, cover << 24 | kGreenWords, 320, y - 70, {.scale = 1.375f, .centred = true, .key = keyOf(kGirder, 2), .maxWidth = 276});

    // Lights that run to the middle with the music
    const std::string* arrow = sprite("spriteWinArrow");
    for (int i = 0; i < 4; i++) {
        const Argb light = page_ == kTable ? 1 : static_cast<Argb>(((i - s.half) & 3) + 1);
        const Argb shade = (light * 0xff >> 2) << 24 | 0xffffff;
        const float x = 22 + 40 * static_cast<float>(i);
        show(arrow, x, y - 60, x + 40, y - 20, {.colour = shade, .key = keyOf(kArrows, static_cast<size_t>(i))});
        show(arrow, 640 - x, y - 60, 600 - x, y - 20, {.colour = shade, .key = keyOf(kArrows, static_cast<size_t>(i) + 4)});
    }

    const float hangs = (1 - s.girder.way) * 32 + y + 22;
    const std::string* frame = sprite("spriteFrame");
    if (!atTable()) {
        turned(frame, 80, hangs, 63, 66.25f, {.colour = colour::kWhite, .turn = -kQuarter, .key = keyOf(kFrames, 0)});
        // Ours: as HD does, its logo a little larger than the frame, for every edition
        canvas_.turned(largeLogo(canvas_), mx(80) - 3, my(hangs) + 3, 67, 62, {.colour = odd ? 0xffffffff : 0x80808080, .turn = -kQuarter, .key = keyOf(kFrames, 1)});
    }
    if (page_ == kTable && event_.variant == match::Variant::Teams && blocks().size() > kTeamsInColumn) return;  // ours: their table needs its place
    turned(frame, 560, hangs, -63, 66.25f, {.colour = colour::kWhite, .turn = kQuarter, .key = keyOf(kFrames, 2)});
    if (event_.mode != pita::GameMode::Smacks) {
        const std::string cent = "ours-coin1";
        turned(event_.variant == match::Variant::Coins ? &cent : sprite(event_.mode == pita::GameMode::Flags ? "spriteFlagIcon" : "spriteRaceIcon"), 567, hangs - 6, 56, 56, {.colour = colour::kWhite, .turn = kQuarter, .key = keyOf(kFrames, 3)});
        return;
    }
    struct Star {
        float x, y, size;
    };
    constexpr std::array<Star, 3> kStars{{{-5, -47, 16}, {-28, -11, 0.4f * 64}, {18, 10, 48}}};
    const long eighth = s.half & 7;
    for (size_t i = 0; i < kStars.size(); i++) {  // one, two, then all three blink
        const bool on = eighth < 3 ? static_cast<long>(i) < eighth : odd;
        turned(sprite(on ? "spriteSmackOn" : "spriteSmackOff"), 560 + kStars[i].x, hangs + kStars[i].y, kStars[i].size, kStars[i].size, {.colour = colour::kWhite, .key = keyOf(kFrames, 4 + i)});
    }
}

bool WinnersScene::replayAt(float x, float y) const {
    return last() && !together_ && x >= mx(10) && x < mx(184) && y >= my(382) && y < my(426);
}

// 0x73000
void WinnersScene::button(const Sign&, float x, float y, const std::string& words, int which) const {
    const float column = static_cast<float>(which & 1), row = static_cast<float>(which >> 1);
    const std::string* burst = sprite("spriteButtonsBurst");
    if (held_[which ? 1 : 0] && burst)
        canvas_.picture(*burst, mx(x - 12), my(y - 12), mx(x + 42), my(y + 48), {.colour = colour::kWhite, .part = {column * 0.5f, row * 0.5f, (column + 1) * 0.5f, (row + 1) * 0.5f}});
    canvas_.button(which ? Menu::Again : Menu::Accept, (mx(x) + mx(x + 30)) / 2, (my(y) + my(y + 36)) / 2, (mx(x + 30) - mx(x)) / 2);
    canvas_.text(words, kOrange, mx(x + 30) + 4, my(y) - 10, {.scale = 1, .shadow = true, .small = true, .maxWidth = 620 - mx(x + 30) - 4});
}

void WinnersScene::drawTable(const Sign& s) const {
    if (event_.variant == match::Variant::Teams) return drawTeams(s);
    if (together_ && together_->tournament) return drawTournament(s);
    const std::vector<Line> table = lines();
    // Ours for more than the original's seven: the others in rows, as large as they fit between the first and the buttons
    const size_t others = table.empty() ? 0 : table.size() - 1;
    constexpr float kLeft = 130, kTop = 232, kWide = 480, kHigh = 228, kFace = 52.5f;
    size_t columns = 0;
    float cell = 0;
    for (float rows = 1; others > 6 && columns * static_cast<size_t>(rows - 1) < others; rows++) cell = kHigh / rows, columns = static_cast<size_t>(kWide / (cell * 2));
    const float first = s.page * tableRate() - static_cast<float>(table.size());
    for (size_t i = 0; i < table.size(); i++) {
        const Line& row = table[i];
        const float t = first + static_cast<float>(i);
        const pita::Object* head = t > 0 && row.car ? pita::headOf(*row.car) : nullptr;
        if (!head) continue;
        const Drop drop = dropped(t, 0.5f);
        const auto key = [&](size_t what) { return keyOf(kTableRow, i << 3 | what); };
        float size = 2, letters = 2.5f, right = 144, bottom = 204;
        if (i && !columns) {
            size = 1.25f, letters = 1;
            right = 132.5f + 66 * static_cast<float>(i - 1), bottom = 267.25f + 37 * static_cast<float>(i - 1);
        } else if (i) {
            letters = std::min(1.0f, cell * 0.85f / kFace), size = 1.25f * letters;
            right = kLeft + cell * 2 * static_cast<float>((i - 1) % columns) + 42 * size, bottom = kTop + cell * static_cast<float>((i - 1) / columns + 1);
        }
        bottom *= drop.way;
        const float left = right - 42 * size, top = bottom - 42 * size * drop.high;
        std::string score = std::to_string(row.score);
        const Argb ink = row.mine ? kOwn : kOrange;
        if (i) {
            // Names over the network, where there is room for them
            if (!row.sign.empty()) score += row.sign;
            else if (!row.name.empty() && (!columns || cell > 40)) score += "  " + row.name;
        } else {
            if (const std::string* plate = sprite("spritePlayerPlate")) canvas_.picture(*plate, left - 12, top - 16, right + 20, bottom + 16, {.colour = colour::kWhite, .key = key(0)});
            const bool wins = seen_->later && event_.mode == pita::GameMode::Race;  // HD 0x382fd8: with laps it is always the same number
            if (wins) score.clear();
            const float nameX = right + canvas_.textSize(score, letters, true)[0] + 54;
            const auto& best = seen_->table.front();
            canvas_.text(wins ? Texts::fill(c_.texts["wins"], {nameOf(best), ""}) : nameOf(best), ink, nameX, top + 8, {.scale = 1.5f, .shadow = true, .small = true, .key = key(1), .maxWidth = 478 - nameX});
        }
        canvas_.picture(pita::pictureOf(*head), left, top, right, bottom, {.colour = colour::kWhite, .key = key(2)});
        const float x = right + (i ? 8 : 16) * size;
        const float room = !i || !together_ ? 0 : columns ? cell * 2 - 42 * size - 10 : 626 - x;
        canvas_.text(score, ink, x, top - (i ? 8 * letters : 20), {.scale = letters, .shadow = true, .small = true, .key = key(3), .maxWidth = room});
    }
    drawNext(s);
}

void WinnersScene::drawNext(const Sign& s) const {
    if (!last()) return;
    const Texts& t = c_.texts;
    if (!together_ || !together_->goesOn) {
        button(s, 10, 432, t["exit"], 0);
        if (!together_) button(s, 10, 392, t["replay"], 2);
        return;
    }
    const bool decides = together_->table.shared();
    // Left of every table, from the bottom up: the seconds, the arena in as many lines as it needs, and what they are about
    constexpr float kMiddle = 76, kWide = 120, kScale = 0.85f, kPitch = 20, kHigh = 110, kSeconds = 416;
    const auto line = [&](const std::string& words, float y, float scale, Argb colour) {
        canvas_.text(words, colour, kMiddle, y, {.scale = scale, .centred = true, .shadow = true, .small = true, .maxWidth = kWide});
    };
    const std::string words = decides ? Texts::fill(t["tournament_decides"], {together_->next}) : together_->next, open = decides ? t["tournament_open"] : "";
    std::vector<std::string> lines;
    const auto add = [&](const std::string& what) {
        float widest = kWide;  // no word is broken: rather the lines are pressed together a little
        for (size_t at = 0; at < what.size();) {
            const size_t end = std::min(what.find(' ', at), what.size());
            widest = std::max(widest, canvas_.textSize(what.substr(at, end - at), kScale, true)[0]);
            at = end + 1;
        }
        if (widest > kWide * 1.5f) widest = kWide;  // but where words are written without a space
        std::istringstream in(canvas_.wrapped(what, widest, kScale, true));
        for (std::string one; std::getline(in, one);) lines.push_back(std::move(one));
    };
    add(words);
    const size_t named = lines.size();
    add(open);
    // So many lines that they would reach the places of the table become smaller
    const float fit = std::min(1.0f, kHigh / (kPitch * static_cast<float>(lines.size()))), pitch = kPitch * fit;
    float y = kSeconds - pitch * static_cast<float>(lines.size());
    if (decides) line(t["tournament_tie"], y - 40, 1.5f, (s.half & 1) ? kOwn : kOrange);
    else line(t["tournament_next"], y - kPitch, kScale, kOrange);
    for (size_t i = 0; i < lines.size(); i++) line(lines[i], y, kScale * fit, decides && i < named ? kOrange : colour::kWhite), y += pitch;
    line(std::to_string(static_cast<int>(std::ceil(together_->seconds))), kSeconds, 1.5f, colour::kWhite);
}

// The first as large as after a single match, the others below it on a steeper stair that leaves room for their names. Whoever plays here and is not among
// the seven stands below them
void WinnersScene::drawTournament(const Sign& s) const {
    const std::vector<Line> table = lines();
    const size_t own = table.size() > kPlaces ? table.size() - kPlaces : 0, stair = std::min(table.size(), kPlaces);
    const float pitch = own ? 30.5f - 2.5f * static_cast<float>(own - 1) : 36, letters = 0.95f;
    const float first = s.page * tableRate() - static_cast<float>(table.size());
    for (size_t i = 0; i < table.size(); i++) {
        const Line& row = table[i];
        const float t = first + static_cast<float>(i);
        const pita::Object* head = t > 0 && row.car ? pita::headOf(*row.car) : nullptr;
        if (!head) continue;
        const Drop drop = dropped(t, i ? 0.25f : 0.5f);
        const auto key = [&](size_t what) { return keyOf(kTableRow, i << 3 | what); };
        const Argb ink = row.mine ? kOwn : kOrange;
        const std::string name = !row.name.empty() ? row.name : c_.texts.driverName(pita::driverOf(*row.car));
        const std::string gained = "+" + std::to_string(row.gained), place = std::to_string(row.place) + ".";
        if (!i) {
            const float bottom = 204 * drop.way, right = 144, left = right - 84, top = bottom - 84 * drop.high;
            if (const std::string* plate = sprite("spritePlayerPlate")) canvas_.picture(*plate, left - 12, top - 16, right + 20, bottom + 16, {.colour = colour::kWhite, .key = key(0)});
            canvas_.picture(pita::pictureOf(*head), left, top, right, bottom, {.colour = colour::kWhite, .key = key(2)});
            const std::string score = std::to_string(row.score);
            canvas_.text(score, ink, right + 32, top - 20, {.scale = 2.5f, .shadow = true, .small = true, .key = key(3)});
            const float after = right + 40 + canvas_.textSize(score, 2.5f, true)[0];
            canvas_.text(name, ink, after, top + 2, {.scale = 1.5f, .shadow = true, .small = true, .key = key(1), .maxWidth = 486 - after});
            if (event_.mode == pita::GameMode::Race)  // what is counted, as it is not the laps of the page of a single race
                canvas_.text(c_.texts["tournament_gates"], ink, right + 34, top + 50, {.scale = 0.85f, .shadow = true, .small = true, .key = key(6), .maxWidth = after - right - 40});
            canvas_.text(gained, kGained, after, top + 40, {.scale = 1, .shadow = true, .small = true, .key = key(4)});
            if (crowned(row.place)) crown(left - 18, top - 14, 20, key(5));
            continue;
        }
        const bool below = i >= stair;
        const float size = pitch * 1.18f, right = below ? 246 : 126 + 24 * static_cast<float>(i - 1) + size;
        const float bottom = (below ? 458 - pitch * static_cast<float>(table.size() - 1 - i) : 212 + size + pitch * static_cast<float>(i - 1)) * drop.way;
        const float left = right - size, top = bottom - size * drop.high, middle = bottom - size / 2 - canvas_.lineHigh(letters, true) / 2;
        const float numberWide = 30;
        if (below) canvas_.area(left - numberWide - 6, bottom - size + 2, 626, bottom, 0x90000000);
        canvas_.picture(pita::pictureOf(*head), left, top, right, bottom, {.colour = colour::kWhite, .key = key(2)});
        canvas_.text(place, ink, left - numberWide - 2, middle, {.scale = letters * 0.85f, .shadow = true, .small = true, .key = key(0), .maxWidth = numberWide});
        const float scoreX = right + 10, gainedX = scoreX + 58, nameX = gainedX + 54;
        canvas_.text(std::to_string(row.score), ink, scoreX, middle, {.scale = letters, .shadow = true, .small = true, .key = key(3), .maxWidth = 54});
        canvas_.text(gained, kGained, gainedX, middle, {.scale = letters * 0.85f, .shadow = true, .small = true, .key = key(4), .maxWidth = 50});
        canvas_.text(name, ink, nameX, middle, {.scale = letters, .shadow = true, .small = true, .key = key(1), .maxWidth = 622 - nameX});
        if (crowned(row.place)) crown(left - numberWide - 14, bottom - size / 2, 11, key(5));
    }
    drawNext(s);
}

// Those who share the first place after the three levels, and after the level that decides whoever has won it
bool WinnersScene::crowned(size_t place) const {
    if (place != 1 || !together_ || !together_->tournament) return false;
    return together_->table.shared() || together_->table.levels() > match::kTournamentLevels;
}

void WinnersScene::crown(float x, float y, float half, uint64_t key) const {
    canvas_.turned(view::kCrown, x, y, half, half, {.colour = view::kCrownColour, .turn = kQuarter, .key = key});
}

// HD 0x382fd8, page 0x103: as the table, with the weapons in place of the drivers
void WinnersScene::drawWeapons(const Sign& s) const {
    const std::vector<world::SeenEnd::Weapon>& all = seen_->weapons;
    const float first = s.page * tableRate() - static_cast<float>(all.size());
    for (size_t i = 0; i < all.size(); i++) {
        const float t = first + static_cast<float>(i);
        if (t <= 0) continue;
        const Drop drop = dropped(t, 0.5f);
        const auto key = [&](size_t what) { return keyOf(kTableRow, i << 3 | what); };
        const float size = i ? 1.25f : 2, letters = i ? 1 : 2.5f, line = static_cast<float>(i) - 1;
        const float right = i ? 132.5f + 66 * line : 144, bottom = (i ? 267.25f + 37 * line : 204) * drop.way;
        const float left = right - 42 * size, top = bottom - 42 * size * drop.high;
        const std::string points = std::to_string(all[i].points);
        if (!i) {
            if (const std::string* plate = sprite("spritePlayerPlate")) canvas_.picture(*plate, left - 12, top - 16, right + 20, bottom + 16, {.colour = colour::kWhite, .key = key(0)});
            const float wordX = right + canvas_.textSize(points, letters, true)[0] + 54;
            canvas_.text(c_.texts["smacks_of_weapon"], kOrange, wordX, top + 8, {.scale = 1.5f, .shadow = true, .small = true, .key = key(1), .maxWidth = 478 - wordX});
        }
        canvas_.picture(all[i].picture, left, top, right, bottom, {.colour = colour::kWhite, .key = key(2)});
        canvas_.text(points, kOrange, right + (i ? 8 : 16) * size, top - (i ? 8 : 20), {.scale = letters, .shadow = true, .small = true, .key = key(3)});
    }
    drawNext(s);
}

// PS2 0x213970 has two teams, each with its best driver and "team: sum" above it. Ours: every team with all of its drivers and what each brought in,
// one below the other, from five teams on in two columns
void WinnersScene::drawTeams(const Sign& s) const {
    const std::vector<Block> all = blocks();
    const size_t teams = all.size(), columns = teams > kTeamsInColumn ? 2 : 1, rows = (teams + columns - 1) / columns;
    if (!teams) return;
    const bool race = event_.mode == pita::GameMode::Race, tournament = together_ && together_->tournament;
    const bool gates = race && tournament;
    const float kTop = gates ? 114 : 96;
    constexpr float kBottom = 452, kFrame = 180;
    constexpr float kLeft = 150;  // clear of the buttons and of what comes next
    const float high = std::min(150.0f, (kBottom - kTop) / static_cast<float>(rows));
    const float first = s.page * tableRate() - static_cast<float>(teams);
    for (size_t team = 0; team < teams; team++) {
        const Block& block = all[team];
        const size_t members = block.members.size();
        const float t = first + static_cast<float>(team);
        if (t <= 0) continue;
        const Drop drop = dropped(t, 0.25f);
        const auto key = [&](size_t what) { return keyOf(kTableRow, team << 6 | what); };
        const int number = block.team;
        const uint32_t colour = view::teamColour(number);
        const float rowTop = kTop + high * static_cast<float>(team / columns);
        const float right = columns > 1 ? 632 : rowTop < kFrame ? 486 : 626;  // beside the frame with the event's picture, and below it
        const float wide = (right - kLeft) / static_cast<float>(columns);
        const float x = kLeft + wide * static_cast<float>(team % columns);
        const float bottom = (rowTop + high) * drop.way;
        const float top = bottom - high * drop.high;
        const bool below = columns == 1;  // the heads under the name, else beside a sign and the sum
        const float line = below ? high * 0.34f : high * 0.8f, letters = line / canvas_.lineHigh(1, true);
        const float size = std::min(line, 40.0f);
        const std::string sign = teams > 2 || number > 2 ? view::teamSign(number) : number == 1 ? "hudteama" : "hudteamb";
        const Argb tint = teams > 2 || number > 2 ? colour : colour::kWhite;
        if (canvas_.has(sign)) canvas_.picture(sign, x, top + (line - size) / 2, x + size, top + (line + size) / 2, {.colour = tint, .key = key(0)});
        const std::string words = below ? view::teamName(c_.texts, number) + ": " + std::to_string(block.sum) : std::to_string(block.sum);
        const float scale = below ? letters : std::min(letters, tournament ? 0.8f : 0.9f), gainedWide = below && tournament ? 90 : 0;
        const float space = below ? wide - size - 12 - gainedWide : 62;
        const float wordsY = below || !tournament ? top + (line - canvas_.lineHigh(scale, true)) / 2 : top;
        const Lettering big{.scale = scale, .shadow = true, .small = true, .key = key(1), .maxWidth = space};
        canvas_.text(words, colour, x + size + 6, wordsY, big);
        if (tournament) {
            const float smaller = below ? scale * 0.7f : 0.6f;
            const float gainedX = below ? x + size + 16 + canvas_.textSize(words, scale, true)[0] * canvas_.fit(words, big) : x + size + 6;
            canvas_.text("+" + std::to_string(block.gained), kGained, gainedX, below ? top + (line - canvas_.lineHigh(smaller, true)) / 2 : top + canvas_.lineHigh(scale, true) * 0.9f,
                         {.scale = smaller, .shadow = true, .small = true, .key = key(62), .maxWidth = below ? gainedWide - 10 : space});
        }
        if (crowned(block.place)) crown(x + size * 0.9f, top + (line - size) / 2, size * 0.28f, key(63));
        if (gates && team < columns) {  // over the sums
            const float sumX = x + size + 6 + (below ? canvas_.textSize(view::teamName(c_.texts, number) + ": ", scale, true)[0] * canvas_.fit(words, big) : 0);
            canvas_.text(c_.texts["tournament_gates"], colour, sumX, top - 18, {.scale = 0.85f, .shadow = true, .small = true, .key = key(61), .maxWidth = 110});
        }
        const float headsFrom = below ? x + 10 : x + size + 6 + space;
        const float each = std::min((x + wide - (below ? 0 : 14) - headsFrom) / static_cast<float>(std::max<size_t>(members, below ? 4 : 1)), 120.0f);
        const float face = std::min({below ? high - line - 10 : high * 0.72f, each * (below ? 0.5f : 0.8f), 60.0f});
        const float headsTop = below ? top + line : top + std::max(high * 0.05f, line / 2 - face * 0.6f);
        for (size_t i = 0; i < members; i++) {
            const Line& member = block.members[i];
            const pita::Object* head = member.car ? pita::headOf(*member.car) : nullptr;
            if (!head) continue;
            const float left = headsFrom + each * static_cast<float>(i);
            const float faceTop = headsTop + (below && !i ? -4.0f : 0.0f), grown = below && !i ? face + 8 : face;
            canvas_.picture(pita::pictureOf(*head), left, faceTop, left + grown, faceTop + grown, {.colour = colour::kWhite, .key = key(2 + i * 3)});
            const Argb ink = member.mine ? kOwn : kOrange;
            const std::string score = race && (tournament ? !member.score : i > 0) ? "" : std::to_string(member.score);  // only one races
            if (!below) {
                const float small = std::min(face / 40, 0.62f);
                canvas_.text(score, ink, left + face / 2, faceTop + face * 0.72f, {.scale = small, .centred = true, .shadow = true, .small = true, .key = key(3 + i * 3), .maxWidth = each});
                continue;
            }
            // The score beside the head and who it was below that, each with the whole width
            const std::string who = member.sign.empty() ? member.name : member.sign;
            const float small = std::min(face / 44, 1.0f), smaller = small * 0.75f, room = each - grown - 6;
            const float block2 = canvas_.lineHigh(small, true) + (who.empty() ? 0 : canvas_.lineHigh(smaller, true) * 0.9f);
            const float y = faceTop + grown - block2;
            canvas_.text(score, ink, left + grown + 3, y, {.scale = small, .shadow = true, .small = true, .key = key(3 + i * 3), .maxWidth = room});
            canvas_.text(who, ink, left + grown + 3, y + canvas_.lineHigh(small, true) * 0.9f, {.scale = smaller, .shadow = true, .small = true, .key = key(4 + i * 3), .maxWidth = room});
        }
    }
    drawNext(s);
}

void WinnersScene::drawOpened(const Sign& s) const {
    const Shown& shown = shown_[static_cast<size_t>(page_ - 1)];
    const auto standing = [&](const std::string& name, const Drop& drop, float x, float halfWidth, float high, float floor, size_t key) {
        const float bottom = drop.way * floor;
        canvas_.picture(name, mx(x - drop.wide * halfWidth), my(bottom - drop.high * high), mx(x + drop.wide * halfWidth), my(bottom),
                        {.colour = colour::kWhite, .key = keyOf(kOpened, key)});
    };
    if (const std::string* lock = sprite("spriteLock")) standing(*lock, dropped(s.page * 2, 0.5f), 64, 36, 115, 455, 0);
    float beside = 0;
    if (s.page > 0.25f) {
        const Drop drop = dropped((s.page - 0.25f) * 2, 0.5f);
        const std::string* second = shown.second;
        if (opened_[static_cast<size_t>(page_ - 1)].kind == Opened::Kind::Film && seen_->winner.car)
            if (const pita::Object* head = pita::headOf(*seen_->winner.car)) second = &pita::pictureOf(*head);
        const float x = second ? 154 : 170, whole = 96 * drop.wide;
        if (shown.picture) standing(*shown.picture, drop, x, 48, 96, 461, 1);
        if (second) standing(*second, drop, x + whole, 48, 96, 461, 2), beside = whole * 0.9f - 16;
    }
    if (s.page > 0.5f) {
        const Drop drop = dropped((s.page - 0.5f) * 2, 0.5f);
        const float extra = static_cast<float>(std::count(shown.text.begin(), shown.text.end(), '\n')) * canvas_.lineHigh(drop.high, true);
        const float left = beside + mx(286 - drop.wide * 64);
        canvas_.text(shown.text, kOrange, left, my(422 * drop.way - drop.high * 32) - extra / 2,
                     {.scale = drop.high, .shadow = true, .wide = drop.wide / drop.high, .small = true, .key = keyOf(kOpened, 3), .maxWidth = mx(484) - left});
    }
}

}  // namespace rerun::shell

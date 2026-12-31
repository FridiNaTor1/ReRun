#include "view/display.h"

#include "view/air.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>

#include "data/texts.h"
#include "sim_rate.h"
#include "pita/parts.h"
#include "physics/soft_body.h"
#include "view/event_texts.h"

namespace rerun::view {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;
constexpr uint32_t kGold = 0xffd9ac36, kLate = 0xffff5040, kBetter = 0xff55ad45, kWorse = 0xffaa5050, kBlack = 0x80000000, kWhite = 0xffffffff;

// Keys of what moves between two steps. Things of the world have their identity in the upper half; this bit is not in it
constexpr uint64_t kDisplayKey = uint64_t{1} << 63;
enum Part : uint8_t { kScore, kRank, kHead, kSign, kMark, kLoose, kStar, kPosition, kOpening, kTeam, kLife };
uint64_t keyOf(size_t player, Part part, uint32_t item) { return kDisplayKey | uint64_t{player & 0xff} << 48 | uint64_t{part} << 40 | item; }

Colour colourOf(uint32_t argb) {
    const auto part = [&](int shift) { return static_cast<float>(argb >> shift & 0xff) / 255.0f; };
    return {part(16), part(8), part(0), part(24)};
}

const pita::Object* texture(const pita::Pack& pack, const pita::Object& values, std::string_view field) { return referred(pack, values, field); }

float number(const pita::Object& values, std::string_view field) {
    const pita::Value* value = values.find(field);
    const float* out = value ? std::get_if<float>(&value->data) : nullptr;
    if (!out) throw FormatError("the display has no " + std::string(field));
    return *out;
}

const world::SeenCar* carOf(const world::Picture& picture, uint32_t identity) {
    for (const world::SeenCar& car : picture.cars)
        if (car.identity == identity) return &car;
    return nullptr;
}

constexpr uint32_t kArrows = 0xffffff00;  // identities, far beyond those of the world's packs

// PS2 0x186220, HD 0x24f000. The line drops for a quarter second and bounces for another.
}  // namespace

Drop drop(float age) {
    const float t = age * 2, down = std::clamp(t * 2, 0.0f, 1.0f);
    float high = 1;
    if (t >= 0.5f && t < 1) {
        const auto piece = [](float part, float a, float b, float c) {
            const float rest = 1 - part;
            return rest * rest * a + 2 * rest * part * b + part * part * c;
        };
        const float part = (t - 0.5f) * 6;
        high = part <= 1 ? piece(part, 1, 0.5f, 1) : part <= 2 ? piece(part - 1, 1, 1.5f, 1.25f) : piece(part - 2, 1.25f, 1, 1);
    }
    return {down, high};
}

namespace {

std::string introduction(const world::SeenOpening& opening, const Texts& texts, bool overdrive, size_t player) {
    using Preview = world::SeenOpening::Preview;
    switch (opening.preview) {
        case Preview::Flags: return texts["preview_flags"];
        case Preview::Race: return texts["preview_race"];
        case Preview::Take: return texts["preview_take"];
        case Preview::Return: return texts["preview_return"];
        case Preview::TeamRace: return texts["team_race"];
        case Preview::TeamSmacks: return texts["team_smacks"];
        case Preview::Coins: return texts["pickup"];
        case Preview::None: break;
    }
    if (player < opening.teams.size() && opening.teams[player]) return Texts::fill(texts["driver"], {teamName(texts, opening.teams[player])});
    const pita::Pack* driver = opening.each && player < opening.drivers.size() ? opening.drivers[player] : opening.driver;
    if (driver) return Texts::fill(texts["driver"], {texts.driverName(pita::driverOf(*driver))});
    return overdrive ? texts["meet_cast"] : texts[7];
}

}  // namespace

// HD 0x24ecf0, 0x24f250. The tilde on the countdown doubles the size and lowers the line by 96.
OpeningLine openingLine(const world::SeenOpening& opening, float time, const Texts& texts, size_t player) {
    const unsigned item = opening.countdown;
    if ((!item && !opening.speaks) || item > 4 || time < opening.since || time >= opening.since + 2) return {};
    const auto [down, high] = drop(time - opening.since);
    // HD 0x24a9bc and 0x24aa98 prefix the mode with the same tilde. Flag directions are plain.
    using Preview = world::SeenOpening::Preview;
    const bool large = item || opening.preview == Preview::Flags || opening.preview == Preview::Race || opening.preview >= Preview::TeamRace;
    const float size = large ? 3.f : 1.5f;
    const float end = 35 + 80 + (large ? 96.f : 0.f);
    const float top = -16 + (end + 16) * down - 32 * size * high;
    std::string line;
    if (item) line = item == 4 ? texts["countdown_go"] : std::to_string(4 - item);
    else line = introduction(opening, texts, true, player);
    return {std::move(line), top, size / std::sqrt(high), size * high};
}

struct Display::Of {
    const world::Picture& picture;
    const match::MatchSetup& setup;
    size_t player;
    const world::SeenCar& own;
    const Camera& camera;
    const Look& look;
    Screen screen;
    float time;
    Box message{};
    ScoreCorner score{};
    float leaderBottom = 0;
    float metersTop = 0;  // keep the radar above the meters when present
    std::array<float, 2> clock{};  // its middle: below the frame of the weapon, where neither the arrow nor who has wrecked whom comes
    float healthRight = 0, boostsLeft = 0;  // Overdrive: between the two it goes down to the edge

    // HD 0x35c660, 0x1dbe08: a mark's middle stays 16 inside the view, without margins
    std::optional<Box> marks() const {
        if (!setup.rules.overdrive() || look.touchArea.width > 0) return {};
        const float in = 16 * screen.size;
        return Box{screen.edge + in, in, screen.across - 2 * (screen.edge + in), screen.down - 2 * in};
    }
    // Ours: health and boosts stay readable
    void clearMeters(float x, float& y, float radius) const {
        if (metersTop && (x < healthRight + radius || (boostsLeft && x > boostsLeft - radius))) y = std::min(y, metersTop - radius);
    }
};

Display::Display(const Disc& disc, Flat& flat) : flat_(flat), text_(disc, flat, "CelDamageS_16"), big_(disc, flat, "CelDamage_16"), texts_(disc) {}

void Display::use(const LevelData& data) {
    data_ = &data;
    heights_.clear();
    numbers_.clear(), hits_.clear(), aims_.clear(), told_.clear();
}

float Display::Pulse::take(int now, float time, float from, float to, float low, float high) {
    if (now != value) {
        const auto change = static_cast<float>(now - value);
        strength = change > from ? (change < to ? low + (high - low) * ((change - from) / (to - from)) : high) : low;
        value = now, since = time;
    }
    if (strength == 0) return 1;
    const float t = (time - since) * 2;
    if (t > 1) {
        strength = 0;
        return 1;
    }
    // Three pieces of a curve through these heights
    const float back = 0.75f / strength + 0.25f;
    const auto piece = [](float part, float a, float b, float c) {
        const float rest = 1 - part;
        return rest * rest * a + 2 * rest * part * b + part * part * c;
    };
    if (t <= 1.0f / 3) return piece(t * 3, 1, strength, (back + strength) / 2);
    if (t <= 2.0f / 3) return piece((t - 1.0f / 3) * 3, (back + strength) / 2, back, (back + 1) / 2);
    return piece((t - 2.0f / 3) * 3, (back + 1) / 2, 1, 1);
}

static size_t playerOf(const world::Picture& picture, uint32_t car) {
    return static_cast<size_t>(std::ranges::find(picture.playerCars, car) - picture.playerCars.begin());
}

Standing standingOf(const world::Picture& picture, uint32_t car) {
    for (size_t i = 0; i < picture.ranking.size(); i++)
        if (picture.ranking[i].car == car) return {picture.ranking[i].score, static_cast<int>(i), picture.ranking[i].gates};
    return {};
}

// PS2 0x20a890: in a team it is the team's that counts, the smacks of all or what its racer has
using Teams = std::array<Standing, match::kMostTeams + 1>;
static Teams teamsOf(const world::Picture& picture) {
    Teams all{};
    for (const world::SeenScore& s : picture.ranking) all[s.team].score += s.score, all[s.team].gates += s.gates;
    for (Standing& own : all)
        for (const Standing& other : all) own.place += other.score > own.score || (other.score == own.score && &other != all.data() && &other < &own);
    return all;
}
static uint8_t teamOf(const world::Picture& picture, uint32_t car) {
    for (const world::SeenScore& s : picture.ranking)
        if (s.car == car) return s.team;
    return 0;
}
static Standing ownStanding(const world::Picture& picture, uint32_t car) {
    const uint8_t team = teamOf(picture, car);
    return team ? teamsOf(picture)[team] : standingOf(picture, car);
}

std::vector<world::Heard> DisplaySounds::step(const world::Picture& picture, const match::MatchSetup& setup, const std::vector<size_t>& players) {
    std::vector<world::Heard> out;
    if (picture.decided || picture.opening.runs || picture.ranking.empty() || (setup.mode == pita::GameMode::Flags && !setup.rules.overdrive())) return out;
    const bool race = setup.mode == pita::GameMode::Race;
    // Points for flags are few (PS2 0x20a890)
    const int little = setup.mode == pita::GameMode::Flags ? 5 : 10, much = setup.mode == pita::GameMode::Flags ? 10 : 25;
    for (const world::SeenPack& seen : picture.packs) {
        const pita::Object* values = seen.onScreen ? function(*seen.pack, "rh_raceHud") : nullptr;
        if (!values) continue;
        const auto play = [&](std::string_view field) {
            const pita::Object* sound = referred(*seen.pack, *values, field);
            if (!sound) return;
            world::Heard& heard = out.emplace_back();
            heard.sound = sound, heard.everywhere = true, heard.volume = pita::soundLook(*sound).volume, heard.pitch = pita::soundLook(*sound).pitch;
        };
        for (const size_t player : players) {
            if (player >= picture.playerCars.size() || !carOf(picture, picture.playerCars[player])) continue;
            const Standing now = ownStanding(picture, picture.playerCars[player]);
            const Standing before = std::exchange(last_[player], now);
            // Fewer points sound as few points do
            const int more = race && setup.rules.overdrive() ? now.gates - before.gates : now.score - before.score;
            if (more) play(race ? "raceGateSound" : more < little ? "smackPoints0Sound" : more < much ? "smackPoints1Sound" : "smackPoints2Sound");
            // `raceRankSound` (+b4) is loaded, but a new place in a race is silent
            if (now.score && now.place != before.place && !race) play("smackRankSound");
        }
    }
    return out;
}

// 0x120620
void Display::sprite(const Screen& screen, const pita::Object* texture, const Sprite& s) {
    if (texture) sprite(screen, flat_.texture(*data_, pita::pictureOf(*texture)), s);
}

void Display::sprite(const Screen& screen, const Picture* picture, const Sprite& s) {
    if (!picture) return;
    Flat::Style style;
    style.colour = colourOf(s.colour), style.part = s.part, style.turn = -s.turn, style.key = s.key, style.repeat = s.repeat;
    const float unit = screen.unit;
    flat_.draw(*picture, {(s.x - s.halfWidth) * unit, (s.y - s.halfHeight) * unit, 2 * s.halfWidth * unit, 2 * s.halfHeight * unit}, style, screen.width,
               screen.height);
}

// 0x121f70
void Display::box(const Screen& screen, const pita::Object* texture, float left, float top, float right, float bottom, uint32_t colour,
                  const Box& part) {
    Sprite s;
    s.x = (left + right) / 2, s.y = (top + bottom) / 2, s.halfWidth = (right - left) / 2, s.halfHeight = (bottom - top) / 2;
    s.colour = colour, s.part = part;
    sprite(screen, texture, s);
}

void Display::number(const Screen& screen, const std::string& line, float x, float y, float size, uint32_t colour, uint64_t key, float room) {
    Text::Style style;
    style.scale = size * screen.unit, style.colour = colourOf(colour), style.key = key;
    if (room > 0) style.wide = std::min(1.f, room / std::max(1.f, size * text_.size(line)[0]));
    text_.draw(line, x * screen.unit, y * screen.unit, style, screen.width, screen.height);
}

Display::Screen Display::screenOf(const Look& look, int width, int height) {
    Screen screen;
    screen.width = width, screen.height = height;
    // A view in places of the whole screen: 0x10ed00, 0x10ee00
    const bool above = look.views == 2 && !look.beside;
    const float wide = look.views > 2 || look.beside ? 0.4984375f : 1, high = look.views > 2 ? 0.4984375f : above ? 0.5f - 1 / 480.0f : 1;
    screen.down = 480 * high;
    screen.unit = static_cast<float>(height) / screen.down;
    screen.across = static_cast<float>(width) / screen.unit;
    screen.size = above ? 0.6f : high;
    screen.scoreSize = look.views > 2 ? 0.5f : above ? 0.875f : 1;
    // Away from the screen's edges only, not from those between two views
    screen.shift[0] = look.left ? 0 : 32, screen.shift[1] = look.top ? 0 : 24;
    screen.size *= look.bigger, screen.scoreSize *= look.bigger;
    if (look.touchArea.width > 0) {
        // A quarter of the display above the thumbs. Keep the score and ammunition inside it.
        screen.size = std::min(screen.size, 1.0f);
        screen.scoreSize = std::min(screen.scoreSize, .9f);
    }
    const float used = look.aspect > 0 ? std::min(screen.across, look.aspect * 480 * wide) : screen.across;
    screen.shift[0] += (screen.across - used) / 2;
    screen.edge = (screen.across - used) / 2;
    screen.scale[0] = (used - 2 * 32 * wide) / 640, screen.scale[1] = (screen.down - 2 * 24 * high) / 480;
    return screen;
}

void Display::drawOpening(const world::Picture& picture, const match::MatchSetup& setup, size_t player, int width, int height) {
    const auto& opening = picture.opening;
    const bool overdrive = setup.rules.overdrive();
    const Screen screen = screenOf({}, width, height);
    OpeningLine line;
    float middle = screen.across / 2;
    if (overdrive) {
        const float now = static_cast<float>(picture.step) * (1.f / kStepsPerSecond);
        line = openingLine(opening, now, texts_, player);
        // HD 0x1a8dc0 sets a 28-unit font. The anchor above uses the unscaled multiplier.
        const float font = 28 / big_.line();
        line.wide *= font, line.high *= font;
    } else if (opening.speaks) {  // Xbox 0x195d40: 340, 8 in the safe area
        line.text = introduction(opening, texts_, false, player);
        line.top = screen.y(8), line.high = line.wide = 1.5f;
        middle += 20 * 0.9f;
    }
    if (line.text.empty()) return;
    const float span = big_.size(line.text)[0];
    const float room = 2 * (screen.across - middle - 32);
    const float wide = std::min(line.wide, room / std::max(span, 1.f));
    const float left = middle - span * wide / 2;
    const uint32_t message = static_cast<uint32_t>(opening.preview) << 8 | opening.countdown;
    const uint64_t motion = overdrive ? keyOf(player, kOpening, message) : 0;
    const uint8_t team = !opening.countdown && opening.preview == world::SeenOpening::Preview::None && player < opening.teams.size() ? opening.teams[player] : 0;
    big_.draw(line.text, left * screen.unit, line.top * screen.unit,
              {.scale = line.high * screen.unit, .wide = wide / line.high, .colour = colourOf(team ? teamColour(team) : 0xffffffff), .shadow = true, .key = motion}, width, height);
    if (!team) return;
    // Ours: who is in it, below
    std::vector<std::string> names;
    for (const world::SeenScore& s : picture.ranking) {
        if (s.team != team) continue;
        const auto at = std::ranges::find(picture.playerCars, s.car);
        if (const auto number = static_cast<size_t>(at - picture.playerCars.begin()); at != picture.playerCars.end() && number < setup.players.size() && !setup.players[number].name.empty()) names.push_back(setup.players[number].name);
        else if (const world::SeenCar* car = carOf(picture, s.car)) names.push_back(texts_.driverName(pita::driverOf(*car->pack)));
    }
    std::string all;
    for (const std::string& name : names) all += (all.empty() ? "" : "   ") + name;
    if (names.size() > match::kTeamAtMost) return;
    const float small = 30 / big_.line(), length = big_.size(all)[0] * small, narrow = std::min(1.0f, (screen.across - 64) / std::max(length, 1.f));
    big_.draw(all, (screen.across - length * narrow) / 2 * screen.unit, (screen.down - 76) * screen.unit, {.scale = small * screen.unit, .wide = narrow, .shadow = true}, width, height);
}

std::vector<Posed> Display::arrows(const world::Picture& picture, const match::MatchSetup& setup, size_t player, const Camera& camera, const Look& look, int width, int height) {
    std::vector<Posed> out;
    if (picture.opening.runs) return out;
    const world::SeenCar* own = player < picture.playerCars.size() ? carOf(picture, picture.carFor(player)) : nullptr;
    const size_t whose = own ? playerOf(picture, own->identity) : player;
    const pita::Object* values = nullptr;
    for (const world::SeenPack& seen : picture.packs)
        if (const pita::Object* found = seen.onScreen ? function(*seen.pack, "rh_hudPointer") : nullptr) values = found;
    if (!own || !values || !look.scores || look.halts) return out;
    const Screen screen = screenOf(look, width, height);
    const float time = static_cast<float>(picture.step) / kStepsPerSecond;
    for (const world::SeenPointer& seen : picture.pointers) {
        if (seen.player != whose) continue;
        float size = 1;
        if (setup.mode == pita::GameMode::Race) {
            Aim& aim = aims_[player];
            if (aim.what != seen.what) {
                if (aim.what) aim.until = time + 0.375f;
                aim.what = seen.what;
            }
            size = arrowSize(aim.until - time);
        }
        // PS2 0x205ad0 and HD 0x36b3b0 use 430 even when the pack still says 40.
        const float y = setup.rules.overdrive() ? 430.f : view::number(*values, "l1_posY");
        if (setup.rules.overdrive()) size *= 0.75f;  // 0x2056a0, 0x36bb14
        const float full = 480 / screen.down;  // a smaller view has fewer lines, but the same angle from its top to its bottom
        Transform place = arrowPlace(camera, own->place, seen.goal, (screen.x(view::number(*values, "l1_posX")) - screen.across / 2) * full,
                                     (screen.down / 2 - screen.y(y)) * full);
        for (Vec3& axis : place.axis) axis = axis * size;
        Posed arrow = pose(*seen.arrow, place);
        // dwHUDArrow01 uses a mesh, so its face does not pass through sprite().
        if (seen.arrow->mesh && seen.arrow->mesh->parts.size() == 1) {
            const auto& textures = seen.arrow->mesh->parts.front().textures;
            if (!textures.empty()) {
                const auto& name = pita::pictureOf(seen.arrow->objects.at(textures.front()));
                if (const Picture* face = flat_.drawing(name)) arrow.hudTexture = face->texture;
            }
        }
        arrow.identity = kArrows + static_cast<uint32_t>(player), arrow.jumps = camera.jumps;
        out.push_back(std::move(arrow));
    }
    return out;
}

HudBounds Display::draw(const world::Picture& picture, const match::MatchSetup& setup, size_t player, const Camera& camera, const Look& look, int width, int height) {
    if (picture.opening.runs) {
        drawOpening(picture, setup, player, width, height);
        return {};
    }
    if (player >= picture.playerCars.size()) return {};
    const world::SeenCar* own = carOf(picture, picture.carFor(player));
    if (!own) return {};
    Of of{picture, setup, player, *own, camera, look, screenOf(look, width, height), static_cast<float>(picture.step) / kStepsPerSecond};
    if (setup.rules.overdrive() && look.scores && !look.halts && !picture.decided) drawMeters(of);
    if (player < picture.cameras.size()) drawWreck(of, picture.cameras[player].watched);
    for (const world::SeenPack& seen : picture.packs) {
        if (!seen.onScreen) continue;
        if (const pita::Object* values = function(*seen.pack, "rh_raceHud"); values && look.scores) drawScore(of, *seen.pack, *values);
        if (const pita::Object* values = function(*seen.pack, "rh_weaponHud"); values && look.scores && !look.halts) drawWeapon(of, *seen.pack, *values);
        if (const pita::Object* values = function(*seen.pack, "rh_flagHud"); values && !look.halts) {
            drawRadar(of, *seen.pack, *values);
        }
    }
    if (picture.left && !look.halts && !picture.decided) drawTime(of);
    return {of.score.right / of.screen.across, std::max(of.score.bottom, of.leaderBottom) / of.screen.down,
            of.metersTop ? of.metersTop / of.screen.down : 1};
}

void Display::drawBetween(const world::Picture& picture, const match::MatchSetup& setup, size_t views, std::optional<size_t> emptyQuarter, int width, int height) {
    if (views < 2 || picture.decided) return;
    const Screen screen = screenOf({}, width, height);
    const float middleX = screen.across / 2, middleY = screen.down / 2;
    for (const world::SeenPack& seen : picture.packs) {
        const pita::Object* values = seen.onScreen ? function(*seen.pack, "rh_raceHud") : nullptr;
        if (!values) continue;
        if (emptyQuarter) {
            const float left = *emptyQuarter % 2 ? middleX : 0, top = *emptyQuarter / 2 ? middleY : 0;
            const pita::Object* own = texture(*seen.pack, *values, "emptyViewSprite");
            const float side = std::max(0.0f, (middleX - 320) / 2);  // a wider quarter: the picture stays 4:3 and its rims go on
            box(screen, own, left + side, top, left + middleX - side, top + middleY);
            if (side > 0) {
                box(screen, own, left, top, left + side, top + middleY, kWhite, {0.004f, 0, 0.004f, 1});
                box(screen, own, left + middleX - side, top, left + middleX, top + middleY, kWhite, {0.992f, 0, 0.004f, 1});
            }
        }
        // Rivets at the same distances at any width: 20 of the picture for the original's height, 26 2/3 for its width
        Sprite line;
        line.x = middleX, line.y = middleY, line.halfWidth = 4, line.repeat = true;
        const auto girder = [&](float length, float turn) {
            line.halfHeight = length / 2, line.turn = turn, line.part = {0, 0, 1, length / 24};
            sprite(screen, texture(*seen.pack, *values, "lineSprite"), line);
        };
        if (!setup.rules.overdrive()) {  // the later version has a narrow black slit
            if (views > 2) girder(screen.down, 0);
            girder(screen.across, kPi / 2);
        }
        if (picture.opening.runs || views < 3 || setup.flags() || setup.teams() || picture.ranking.size() < 2) continue;
        if (const world::SeenCar* leader = carOf(picture, picture.ranking[0].car)) drawHead(screen, *seen.pack, *values, *leader, middleX, 230, setup.rules.overdrive());
    }
}

// HD 0x35d79c: health centred 86 from the left and 40 above the bottom. 0x35d180 mirrors the margin for boosts.
// Positions in the HD viewport, before the slit between views and our optional changes to score width and scale.
void Display::drawMeters(Of& of) {
    const Screen& screen = of.screen;
    const Box& room = of.look.touchArea;
    const float edge = screen.edge;
    const float from = room.width > 0 ? room.x / screen.unit : edge;
    const float to = room.width > 0 ? (room.x + room.width) / screen.unit : screen.across - edge;
    const float unit = std::min(screen.size, (to - from) / (148 + 108.44444f + 3 * 12));
    const float pixels = screen.unit * unit;
    const float left = from + 12 * unit, top = screen.down - (40 + 30.666668f / 2) * unit;
    const float life = std::clamp(of.own.life, 0.0f, 1.0f);
    const float pulse = 0.375f + 0.5f * of.picture.beatStrength;
    const auto draw = [&](const Picture& picture, float x, float y, float w, float h, float alpha = 1) {
        Flat::Style style;
        style.colour = {1, 1, 1, alpha};
        flat_.draw(picture, {x * screen.unit, y * screen.unit, w * pixels, h * pixels}, style, screen.width, screen.height);
    };
    const auto* bar = flat_.texture(*data_, "hudhealthbar");
    const auto* shield = flat_.texture(*data_, "hudhealth");
    if (bar && shield) {
        draw(*bar, left, top, 148, 30.666668f);
        // 0x35d024: 11 and 16 inside the ends, then 1.75 heights times the horizontal margins at the left.
        const float start = 30.666668f * 1.75f * (0.75f + 11.f / 148);
        const float x = left + start * unit, y = top + 5 * unit;
        const auto fill = [&](float part, Colour colour) {
            flat_.fill({x * screen.unit, y * screen.unit, (132 - start) * part * pixels, 20.666668f * pixels}, colour, screen.width, screen.height);
        };
        fill(1, {pulse * 0.125f, pulse * 0.125f, pulse * 0.25f, 1});
        fill(life, {std::min(1.f, pulse + 0.75f), std::min(1.f, pulse + life * 0.75f), pulse, 1});
        of.metersTop = screen.down - (40 + 54.22222f / 2) * unit;
        draw(*shield, left, of.metersTop, 48.444443f, 54.22222f);
        of.healthRight = left + 148 * unit;
    }
    const auto* backing = flat_.texture(*data_, "hudboostarrowbacking");
    const auto* arrow = flat_.texture(*data_, "hudboostarrow");
    if (backing && arrow) {
        if (!of.metersTop) of.metersTop = top;
        const float x = to - (12 + 108.44444f) * unit;
        draw(*backing, x, top, 108.44444f, 30.666668f);
        of.boostsLeft = x;
        // HD 0x35d1f4–0x35d300. Only the arrows in stock are drawn.
        constexpr float step = (104 - 15.111111f - 12) / 5;
        constexpr float width = step * 1.8157895f;
        for (int i = 0; i < std::min(5, of.own.turbos); i++)
            draw(*arrow, x + (104 - static_cast<float>(i) * (step + 3) - width) * unit,
                 top + 0.44444445f * unit, width, 30.222223f - 0.44444445f, std::min(1.f, pulse + 0.25f));
    }
}

void Display::drawScore(Of& of, const pita::Pack& pack, const pita::Object& values) {
    const Screen& screen = of.screen;
    const world::Picture& picture = of.picture;
    if (picture.decided) return;
    const float unit = screen.scoreSize;
    float left = screen.x(view::number(values, "l1_standingX")) + 16 * unit, top = screen.y(view::number(values, "l1_standingY")) + 10 * unit;
    if (of.setup.rules.overdrive() && !(of.look.touchArea.width > 0)) left = screen.edge + 26.5f * unit, top = 23.5f * unit;  // HD 0x374040, 0x374538: no margins
    if (of.setup.mode == pita::GameMode::Flags && !of.setup.rules.overdrive()) {
        int flags = of.own.flags;
        if (flags == 4 && picture.step * 4 & 0x20) flags = 0;  // all of them: it blinks, by the ticks (four a step)
        const Box part{0, static_cast<float>(flags) * 0.2f, 1, 0.2f};
        box(screen, texture(pack, values, "flagStatusSprite"), left, top, left + 137 * unit, top + 54 * unit, kWhite, part);
        of.score = {left + 137 * unit, top + 54 * unit};
        return;
    }
    if (picture.ranking.empty()) return;
    if (of.setup.teams()) return drawTeams(of, left, top);
    const auto [score, place, gates] = standingOf(picture, of.own.identity);
    const bool first = picture.ranking[0].car == of.own.identity;
    const world::SeenCar* leader = picture.ranking.size() > 1 ? carOf(picture, picture.ranking[0].car) : nullptr;
    const int other = picture.ranking.size() > 1 ? picture.ranking[first ? 1 : 0].score : 0;
    const bool race = of.setup.mode == pita::GameMode::Race;
    const int goal = of.setup.goal();
    const bool last = race && score >= (of.setup.rules.overdrive() ? goal : goal - 1);  // a lap that it is in, or gates behind it

    // With more views than one there is neither the plate nor the goal nor the disc, and with more than two the place is below the score.
    // HD 0x374538, 0x374040 have the whole of it in every view
    const size_t views = of.setup.rules.overdrive() ? 1 : of.look.views;
    Sprite back;
    back.halfWidth = 60 * unit, back.halfHeight = 29 * unit;
    back.x = left + back.halfWidth * 0.825f, back.y = top + back.halfHeight * 0.9f, back.turn = 0.125f;
    if (views < 2) sprite(screen, texture(pack, values, "smackSprite"), back);
    if (views < 2 && !last) {
        Sprite slash;
        slash.x = back.x + 8 * unit, slash.y = back.y, slash.halfWidth = 7 * unit, slash.halfHeight = 30 * unit, slash.turn = -0.5f;
        sprite(screen, texture(pack, values, "slashSprite"), slash);
    }
    Numbers& numbers = numbers_[of.player];
    const float letters = 1.5f * unit;
    const float scoreSize = numbers.score.take(score, of.time, 1, 2, 1.75f, 3), line = top - 6 * letters;
    if (last) {
        // In two views the rank starts at 108 - 14. Keep a gap after the last gate label.
        number(screen, texts_["last_one"], left + 12 * unit, line, letters, kGold, 0, 80 * unit);
    } else {
        const std::string text = std::to_string(score);
        const float across = text_.size(text)[0] * letters;
        if (views < 2) number(screen, std::to_string(goal), left + 74 * 0.8671875f * unit, top + 18 * 0.84375f * unit - 12 * unit, unit, kGold);
        number(screen, text, left + 34 * 0.8671875f * unit - across * 0.625f * unit - (scoreSize - 1) * across * 0.5f * unit,
               line - 4 * unit + (1 - scoreSize) * letters * 24, scoreSize * letters, kGold, keyOf(of.player, kScore, static_cast<uint32_t>(score)));
    }

    float placeSize = numbers.place.take(place, of.time, -1, 1, 3, 0.75f);
    if (score == 0) placeSize = 1;
    const float disc = 64 * unit;
    const float discTop = top - 16 * unit + disc + (views > 2 ? 56 * unit : 0), middle = discTop + 8 * unit - disc / 2;
    const float right = left + (views < 2 ? 135 : views > 2 ? 32 : last ? 108 : 80) * unit;
    if (views < 2) {
        const float halfDisc = 26 * unit;
        const float x = right + halfDisc / 4, y = middle - halfDisc / 16;
        box(screen, texture(pack, values, "discSprite"), x - halfDisc, y - halfDisc, x + halfDisc, y + halfDisc);
    }
    const int rank = std::min(place, 6);  // the picture has seven
    const float wide = placeSize * 56 * unit, high = placeSize * disc;
    Sprite rankSign;
    rankSign.x = right + wide / 4, rankSign.y = middle, rankSign.halfWidth = wide / 2, rankSign.halfHeight = high / 2;
    rankSign.part = {static_cast<float>(rank) / 7, 0, 1.0f / 7, 1};
    rankSign.key = keyOf(of.player, kRank, static_cast<uint32_t>(rank));
    sprite(screen, texture(pack, values, "numberSprite"), rankSign);

    // How far the leader is ahead, or how far behind the second one is
    const float arrow = right - 24 * unit, arrowTop = discTop + 14 * unit;
    const uint32_t colour = first ? kBetter : kWorse;
    const float arrowSize = 24 * unit, drop = 2.5f * 1.25f * unit;
    const float half = first ? -16 * unit : 16 * unit;  // the picture points up; it is turned over for the one behind
    const auto arrowAt = [&](float away, uint32_t shade) {
        Sprite s;
        s.x = arrow + arrowSize / 2 + away, s.y = arrowTop + away, s.halfWidth = arrowSize / 2, s.halfHeight = 16 * unit, s.colour = shade;
        s.part = half > 0 ? Box{0, 1, 1, -1} : Box{0, 0, 1, 1};
        sprite(screen, texture(pack, values, "arrowSprite"), s);
    };
    arrowAt(drop, kBlack), arrowAt(0, colour);
    const float small = 1.25f * unit;
    number(screen, std::to_string(std::abs(score - other)), arrow + arrowSize, arrowTop - 21.6f * small, small, colour);

    // Keep the animated rank clear, including the arrow and the difference below it.
    of.score.right = std::max(left + 116 * unit, rankSign.x + rankSign.halfWidth);
    of.score.bottom = std::max(arrowTop + 20 * unit, middle + rankSign.halfHeight);
    if (leader && of.look.views < 3 && (!of.look.radar || (race && of.setup.rules.overdrive())))
        of.leaderBottom = drawHead(screen, pack, values, *leader, left + 32 * unit, top + (of.setup.rules.overdrive() ? 89 : 96) * unit, of.setup.rules.overdrive());
}

// PS2 0x20a890, modes 4 and 5: both sums on their plate in one view, else only that of the own team. No goal, no rank.
// Ours with more than two: the own team at the left, and at the right the one that leads, or the second when it is the own
void Display::drawTeams(Of& of, float left, float top) {
    const Screen& screen = of.screen;
    const float unit = screen.scoreSize, letters = 1.5f * unit;
    const uint8_t own = teamOf(of.picture, of.own.identity);
    if (!own) return;
    const Teams all = teamsOf(of.picture);
    const bool many = of.setup.teamCount > 2;
    uint8_t other = 0;
    for (uint8_t team = 1; team <= of.setup.teamCount; team++)
        if (team != own && (!other || all[team].place < all[other].place)) other = team;
    Numbers& numbers = numbers_[of.player];
    const auto sum = [&](uint8_t team, float right) {
        const int score = all[team].score;
        const std::string text = std::to_string(score);
        const float size = (team == own ? numbers.score : numbers.place).take(score, of.time, 1, 2, 1.75f, 3);
        const float across = text_.size(text)[0] * letters;
        number(screen, text, right - across - (size - 1) * across * 0.5f, top - 6 * letters + 2 * unit + (1 - size) * letters * 24, size * letters,
               many ? teamColour(team) : 0xffe6aa1e, keyOf(of.player, kTeam, static_cast<uint32_t>(team) << 24 | static_cast<uint32_t>(score)));
    };
    const auto sign = [&](uint8_t team, float x, float y, float half) {
        Sprite s;
        s.x = x, s.y = y, s.halfWidth = s.halfHeight = half, s.colour = teamColour(team);
        sprite(screen, flat_.drawing(teamSign(team)), s);
    };
    if (of.look.views > 1 && !many) {  // ours: on its half of the plate. Orange numbers were lost in the desert
        Sprite half;
        half.halfWidth = 45 * unit, half.halfHeight = 32 * unit;
        half.x = left + half.halfWidth * 0.825f, half.y = top + half.halfHeight * 0.9f;
        half.part = {own == 1 ? 0.0f : 0.5f, 0, 0.5f, 1};
        sprite(screen, flat_.texture(*data_, "teamsmackhudback"), half);
        sum(own, half.x + (own == 1 ? 38.4f : 29.0f) * unit);  // as far from the edge as in one view
        of.score = {half.x + half.halfWidth, half.y + half.halfHeight};
        return;
    }
    if (of.look.views > 1) {
        const float from = left + 36 * unit, right = from + text_.size(std::to_string(all[own].score))[0] * letters;
        sign(own, left + 14 * unit, top + 22 * unit, 15 * unit);
        sum(own, right);
        of.score = {right, top + 40 * unit};
        return;
    }
    Sprite back;
    back.halfWidth = 90 * unit, back.halfHeight = 32 * unit;
    back.x = left + back.halfWidth * 0.825f, back.y = top + back.halfHeight * 0.9f;
    sprite(screen, many ? flat_.drawing("ours-teamsback") : flat_.texture(*data_, "teamsmackhudback"), back);
    const float first = left + 78 * 0.8671875f * unit, second = left + 171 * 0.8671875f * unit;
    sum(many ? own : 1, first), sum(many ? other : 2, second);
    of.score = {back.x + back.halfWidth, back.y + back.halfHeight};
    const float below = back.y + back.halfHeight + 6 * unit;
    if (!many) {  // ours: the own team's star, as the others have it on the radar
        Sprite star;
        star.x = back.x + (own == 1 ? -42 : 44) * unit, star.y = below - 4 * unit, star.halfWidth = star.halfHeight = 13 * unit;
        sprite(screen, flat_.texture(*data_, own == 1 ? "hudteama" : "hudteamb"), star);
        of.score.bottom = star.y + star.halfHeight;
        return;
    }
    sign(own, back.x - 42 * unit, below, 14 * unit), sign(other, back.x + 44 * unit, below, 14 * unit);
    of.score.bottom = below + 14 * unit;
}

void ScoreCorner::clear(float& x, float& y, float middleX, float middleY, float radius) const {
    const float clearX = right + radius, clearY = bottom + radius;
    if (!right || x >= clearX || y >= clearY) return;
    // First edge encountered on the ray from the middle towards the mark.
    const float alongX = middleX > clearX ? (middleX - clearX) / (middleX - x) : 0;
    const float alongY = middleY > clearY ? (middleY - clearY) / (middleY - y) : 0;
    const float along = std::max(alongX, alongY);
    if (along > 0) {
        x = middleX + (x - middleX) * along;
        y = middleY + (y - middleY) * along;
    } else y = clearY;  // the enlarged score reaches the centre of a small split view
}

// 0x78e40
float Display::drawHead(const Screen& screen, const pita::Pack& pack, const pita::Object& values, const world::SeenCar& car, float x, float y, bool later) {
    const pita::Object* head = headOf(*car.pack);
    if (!head) return 0;
    // PS2 0x20a360. Both this picture and the radar take the driver's face even while the car is cloaked.
    const float half = later ? 24 : 32, left = x - half;
    box(screen, texture(pack, values, "winnerSprite"), left - 18, y - half - 12, x + half + 6, y + half + 12, kBlack | (kGold & 0xffffff));
    box(screen, head, left, y - half, x + half, y + half);
    return y + half + 12;
}

RadarMark radarMark(const Camera& camera, Vec3 place, float width, float height, size_t views, bool flag) {
    const float z = place[2], focal = camera.upwards() * height * 0.5f;
    const float x = place[0] * focal, y = -place[1] * focal;
    if (z <= camera.nearest || z >= camera.farthest || std::abs(x) > width * z * 0.5f || std::abs(y) > height * z * 0.5f) {
        // 0x1f4bb0 normalizes the projected direction. A car exactly behind the eye goes to the right.
        const float length = std::sqrt(x * x + y * y);
        return length > 0 ? RadarMark{x / length, y / length, 1, false} : RadarMark{1, 0, 1, false};
    }
    const float distance = z * (flag ? 4 : 1) * (views > 2 ? 4 : views == 2 ? 2 : 1);
    return {x / z, y / z, std::clamp((distance - 64) / 32, 0.0f, 1.0f), true};
}

RivalBar rivalBar(float depth, float sinceHit) {
    const float far = 1 + (0.375f - 1) * std::clamp((depth - 16) / 112, 0.0f, 1.0f);  // 0x3618e8, 0x3618ec
    // Half a second, 0x3618d0 to 0x3618dc: a curve through 0, 1, 0, 0
    const float left = std::clamp(1 - 2 * sinceHit, 0.0f, 1.0f), flash = 3 * left * (1 - left) * (1 - left);
    const float size = far * (1 + 0.75f * flash);
    return {32 * size, 7 * size, flash};
}

// Who hits a car sees what it has left. Ours is the frame, and that a bar keeps its colours from the own one in drawMeters
void Display::drawRivalBar(const Of& of, const world::SeenCar& car, const Vec3& place) {
    const Screen& screen = of.screen;
    const RadarMark point = radarMark(of.camera, place, screen.across, screen.down, 1, false);
    if (!point.inside) return;
    const RivalBar bar = rivalBar(place[2], car.sinceHit);
    const float wide = bar.width * screen.size, high = bar.height * screen.size;
    const float x = screen.across * 0.5f + point.x - wide / 2, y = screen.down * 0.5f + point.y - high / 2;
    const auto at = [&](float left, float top, float width, float height) {  // parts of the bar
        return Box{(x + left * wide) * screen.unit, (y + top * high) * screen.unit, width * wide * screen.unit, height * high * screen.unit};
    };
    const uint64_t key = keyOf(of.player, kLife, car.identity);
    if (const auto* frame = flat_.drawing("ours-rivalbar")) {
        Flat::Style style;
        style.key = key;
        flat_.draw(*frame, at(-24.f / 128, -14.f / 28, 176.f / 128, 56.f / 28), style, screen.width, screen.height);
    }
    const float life = std::clamp(car.life, 0.0f, 1.0f), pulse = 0.375f + 0.5f * of.picture.beatStrength;
    const float dark = std::min(1.f, pulse * 0.125f + bar.flash);
    flat_.fill(at(0, 0, 1, 1), {dark, dark, std::min(1.f, pulse * 0.25f + bar.flash), 1}, screen.width, screen.height, 0, key | uint64_t{1} << 32);
    flat_.fill(at(1.f / 32, 1.f / 8, life * 30 / 32, 6.f / 8), {std::min(1.f, pulse + 0.75f), std::min(1.f, pulse + life * 0.75f), pulse, 1}, screen.width,
               screen.height, 0, key | uint64_t{2} << 32);
}

// 0x7f2b0 and 0x7ead0: at the edge of the picture, in the direction of what it tells of
// PS2 0x1fa840, 0x1fb800 and HD 0x35c660. A mark outside the view meets the
// edge along a ray from the middle of the available rectangle.
std::array<float, 2> raceMark(const Camera& camera, const Vec3& position, float height, float width, float down, Box edges) {
    const Vec3 way = position - camera.place.position;
    const auto& axis = camera.place.axis;
    const float depth = dot(way, axis[2]);
    const float scale = down * 0.5f * camera.upwards() / std::max(depth, 0.5f);
    const float x = width / 2 + dot(way, axis[0]) * scale;
    const float y = down / 2 - (dot(way, axis[1]) + height + depth / 16) * scale;
    if (depth > camera.nearest && depth < camera.farthest && x >= 0 && x <= width && y >= 0 && y <= down) return {x, y};
    const float mx = edges.x + edges.width / 2, my = edges.y + edges.height / 2;
    const float dx = x - mx, dy = y - my;
    const float length = std::max(std::abs(dx), std::abs(dy));
    if (length == 0) return {mx, my};
    return {mx + edges.width * 0.5f * dx / length, my + edges.height * 0.5f * dy / length};
}

float Display::heightOf(const pita::Pack& car) {
    auto [it, fresh] = heights_.try_emplace(&car);
    if (fresh && !car.frames.empty()) {
        const auto box = physics::pictureBox(car, car.frames.front());
        it->second = box.centre.z + box.half.z;
    }
    return it->second;
}

// Ours: the last minute of a match that has a time, under the weapon. Each of the last ten seconds jumps in; 0:00 blinks until a point decides.
// Where nobody comes back when it is over (world/match_time.h) it says so, then how many are left, and to whoever looks on whose car that is
void Display::drawTime(const Of& of) {
    const Screen& screen = of.screen;
    const float middle = screen.across / 2;
    const auto write = [&](const std::string& text, float x, float y, float size, float room, uint32_t colour) {
        const float wide = std::max(1.f, big_.size(text)[0] * size), part = std::min(1.f, room / wide);
        big_.draw(text, (x - wide * part / 2) * screen.unit, (y - big_.line() * size / 2) * screen.unit, {.scale = size * screen.unit, .wide = part, .colour = colourOf(colour), .shadow = true},
                  screen.width, screen.height);
    };
    const float usual = 0.8f * screen.scoreSize, room = 2 * (screen.across - 8 * screen.size - of.clock[0]);
    const auto corner = [&](const std::string& text, float larger, uint32_t colour) {
        of.clock[0] > 0 ? write(text, of.clock[0], of.clock[1], usual * larger, room, colour) : write(text, middle, screen.y(0) + 14 * screen.scoreSize, usual * larger, 0.6f * screen.across, colour);
    };
    if (const auto& last = of.picture.last) {
        const float since = static_cast<float>(last->since) / kStepsPerSecond;
        if (since >= 4) corner(Texts::fill(texts_["still_in"], {std::to_string(last->left)}), 1, last->left <= 3 ? kLate : kWhite);
        else {  // in a narrow view the two would lie on each other
            const auto [down, high] = drop(std::min(since, 0.5f + std::max(0.f, since - 3)));
            const std::string& words = texts_["sudden_death"];
            const float size = std::min(1.5f * screen.scoreSize, 0.9f * screen.across / std::max(1.f, big_.size(words)[0]));
            const float wide = size / std::sqrt(high), top = -16 + (screen.y(8) + 80 * screen.size + 16) * down;
            big_.draw(words, (middle - big_.size(words)[0] * wide / 2) * screen.unit, (top - 32 * size * high) * screen.unit,
                      {.scale = size * high * screen.unit, .wide = wide / (size * high), .shadow = true}, screen.width, screen.height);
            if (since > 0.5f) write(texts_["sudden_note"], middle, top + 24 * size, size * 2 / 3, 0.94f * screen.across, kWhite);
        }
        if (of.player < last->out.size() && last->out[of.player] && of.own.identity != of.picture.playerCars[of.player]) {
            const size_t whose = playerOf(of.picture, of.own.identity);
            const std::string name = whose < of.setup.players.size() && !of.setup.players[whose].name.empty() ? of.setup.players[whose].name : texts_.driverName(pita::driverOf(*of.own.pack));
            write("<  " + name + "  >", middle, screen.y(480) - 24 * screen.size, 0.9f * screen.size, 0.7f * screen.across, kWhite);
        }
        return;
    }
    const int left = *of.picture.left, seconds = (left + kStepsPerSecond - 1) / kStepsPerSecond;
    if (seconds > 60 || (!left && of.picture.step % 30 >= 20)) return;
    const float jump = seconds <= 10 && left ? 1 + 0.5f * std::max(0.f, static_cast<float>((left - 1) % kStepsPerSecond) / kStepsPerSecond * 4 - 3) : 1;
    corner(std::to_string(seconds / 60) + (seconds % 60 < 10 ? ":0" : ":") + std::to_string(seconds % 60), 1.25f * jump, seconds <= 10 ? kLate : kWhite);
}

void Display::drawRadar(const Of& of, const pita::Pack& pack, const pita::Object& values) {
    const Screen& screen = of.screen;
    const world::Picture& picture = of.picture;
    const bool later = of.setup.rules.overdrive();
    const Vec3 eye = later ? of.camera.place.position : Vec3(of.own.place);
    const std::array<Vec3, 3>& axis = of.camera.place.axis;
    const auto seen = [&](const Vec3& place) {
        const Vec3 way = place - eye;
        return Vec3{dot(way, axis[0]), dot(way, axis[1]), dot(way, axis[2])};
    };
    const auto markWith = [&](const Picture* what, const Vec3& place, float alpha, float size, float margin, bool turns, uint64_t key, uint32_t colour = kWhite) {  // and where it stands: without a size nowhere
        const float away = (margin + 6) * screen.size;
        float left = screen.x(0) + away, right = screen.x(640) - away;
        float top = screen.y(0) + away;
        float bottom = screen.y(480) - away;
        const auto marks = of.marks();
        if (marks) left = marks->x, right = left + marks->width, top = marks->y, bottom = top + marks->height;
        else if (of.metersTop) bottom = std::min(bottom, of.metersTop - 16 * screen.size * size);
        const Box& room = of.look.touchArea;
        if (room.width > 0) {
            const float radius = 16 * screen.size * size;
            left = room.x / screen.unit + radius;
            right = (room.x + room.width) / screen.unit - radius;
        }
        const float angle = std::atan2(place[0], place[2]);  // to the right of ahead

        Sprite s;
        s.halfWidth = s.halfHeight = 16 * screen.size * size;
        const RadarMark point = later ? radarMark(of.camera, place, screen.across, screen.down, of.look.views, turns) : RadarMark{};
        if (later) {
            alpha *= point.alpha;
            if (alpha <= 0) return Sprite{};
        }
        s.colour = static_cast<uint32_t>(std::clamp(std::lrint(alpha * 255), 0l, 255l)) << 24 | (colour & 0xffffff);
        s.key = key;
        const float middleX = (left + right) / 2, middleY = (top + bottom) / 2;
        if (point.inside) {
            s.x = screen.across * 0.5f + point.x;
            s.y = screen.down * 0.5f + point.y;
            of.score.clear(s.x, s.y, middleX, middleY, s.halfWidth);
            sprite(screen, what, s);
            return s;
        }
        const float across = later ? point.x * (right - left) * 4 : std::sin(angle) * (right - left) * 5;
        const float down = later ? point.y * (bottom - top) * 4 : -std::cos(angle) * (bottom - top) * 5;
        const auto side = [&](float x) {  // the left or right edge
            const float part = (x - middleX) / across;
            s.x = x, s.y = middleY + down * part;
            return across != 0 && part >= 0 && part <= 1 && s.y >= top && s.y <= bottom;
        };
        const auto end = [&](float y) {
            const float part = (y - middleY) / down;
            s.x = middleX + across * part, s.y = y;
            return down != 0 && part >= 0 && part <= 1 && s.x >= left && s.x <= right;
        };
        if (side(left)) s.turn = -kPi / 2;
        else if (end(top)) s.turn = kPi;
        else if (side(right)) s.turn = kPi / 2;
        else if (end(bottom)) s.turn = 0;
        else return Sprite{};
        if (!turns) s.turn = 0;
        if (later) of.score.clear(s.x, s.y, middleX, middleY, s.halfWidth);
        if (marks) of.clearMeters(s.x, s.y, s.halfHeight);
        // A portrait along the top edge can hide the double-smack line as it drops.
        const Box& line = of.message;
        if (line.width > 0 && s.x + s.halfWidth > line.x && s.x - s.halfWidth < line.x + line.width)
            s.y = std::max(s.y, line.y + line.height + s.halfHeight);
        sprite(screen, what, s);
        return s;
    };
    const auto mark = [&](const pita::Object* what, const Vec3& place, float alpha, float size, float margin, bool turns, uint64_t key) {
        return what ? markWith(flat_.texture(*data_, pita::pictureOf(*what)), place, alpha, size, margin, turns, key) : Sprite{};
    };
    // Every other half beat it is faint
    const float blink = std::lrint((picture.beat - 1.0f / 24) * 2 - 0.5f) & 1 ? 0.25f : 1.0f;
    const pita::Object* flag = texture(pack, values, "l1_flagSprite");
    if (of.look.radar && of.setup.coins()) {
        // Ours, there is no picture for them: a coin of its kind. Those in view, and of the others the four nearest, else the edge is full of them
        std::vector<std::pair<float, size_t>> hidden;
        const auto coin = [&](size_t i) {
            const int cents = i < picture.coins.size() ? picture.coins[i] : 1;
            markWith(flat_.drawing(cents == 10 ? "ours-coin10" : cents == 5 ? "ours-coin5" : "ours-coin1"), seen(picture.flags[i]), 1, 0.625f, 12, false,
                     keyOf(of.player, kLoose, static_cast<uint32_t>(i)));
        };
        for (size_t i = 0; i < picture.flags.size(); i++) {
            const Vec3 place = seen(picture.flags[i]);
            if (radarMark(of.camera, place, screen.across, screen.down, of.look.views, true).inside) coin(i);
            else hidden.emplace_back(dot(place, place), i);
        }
        std::sort(hidden.begin(), hidden.end());
        for (size_t i = 0; i < std::min<size_t>(4, hidden.size()); i++) coin(hidden[i].second);
    } else if (of.look.radar)
        for (size_t i = 0; i < picture.flags.size(); i++)
            mark(flag, seen(picture.flags[i]), 1, 0.75f, 12, true, keyOf(of.player, kLoose, static_cast<uint32_t>(i)));
    const bool positions = of.setup.rules.overdrive() && of.setup.mode == pita::GameMode::Race && !of.setup.teams();
    for (const world::SeenCar& car : picture.cars) {
        const auto key = std::make_pair(of.player, car.identity);
        if (!car.damage) hits_.erase(key);
        if (car.identity == of.own.identity || !function(*car.pack, "rh_flagHandler")) continue;
        const bool hit = later ? car.recentlyHit : car.damage && car.damagedBy == of.own.identity;
        if (!hit && ((!later && car.damage && !car.active) || !of.look.radar)) continue;
        Vec3 place = seen(car.place);
        if (later) place[1] += car.roof + place[2] * 0.0625f;  // PS2 0x1fa840
        if (later && hit && car.active) drawRivalBar(of, car, place);
        else if (hit) place = hits_.try_emplace(key, place).first->second;  // where it was, seen from the player, as long as it is damaged
        bool nearly = false;
        float size = later ? 0.75f : 1;
        uint8_t team = 0;
        bool racer = false;
        if (of.setup.flags()) {
            if (car.flags) size = later ? 1.0f : 1.25f;
            if (car.flags && of.setup.rules.overdrive())
                nearly = standingOf(picture, car.identity).score + car.flags * (car.flags + 1) / 2 >= of.setup.goal();
        } else {
            for (const world::SeenScore& score : picture.ranking)
                if (score.car == car.identity) {
                    // PS2 0x1fa840: a team by what it has together, 50 smacks or a lap before its end. In 52 Pickup ours: a dime before it, and
                    // then the driver is shown, too
                    team = score.team, racer = score.racer;
                    const int has = team ? ownStanding(picture, car.identity).score : score.score;
                    const int little = of.setup.mode == pita::GameMode::Smacks ? 50 : of.setup.coins() ? 10 : of.setup.rules.overdrive() && !team ? 0 : 1;
                    nearly = has + little >= of.setup.goal();
                }
            if (nearly) size = later && !team && of.setup.mode != pita::GameMode::Race ? 1.0f : 1.25f;
            else if (racer) size = 1;  // ours: whom to help and whom to hold up
        }
        if (positions && !hit) {
            const float unit = screen.size, margin = 18 * unit;
            const Box edges = of.marks().value_or(Box{screen.x(0) + margin, screen.y(0) + margin, screen.x(640) - screen.x(0) - 2 * margin,
                                                      screen.y(480) - screen.y(0) - 2 * margin});
            auto [x, y] = raceMark(of.camera, car.place, heightOf(*car.pack), screen.across, screen.down, edges);
            if (of.marks()) of.clearMeters(x, y, 16 * unit);
            if (nearly) {
                Sprite star;
                star.x = x, star.y = y, star.halfWidth = star.halfHeight = 12 * unit;
                star.colour = blink == 1 ? kWhite : 0x3fffffff;
                star.key = keyOf(of.player, kStar, car.identity);
                sprite(screen, texture(pack, values, "l1_starSprite"), star);
            }
            const auto rank = std::find_if(picture.ranking.begin(), picture.ranking.end(), [&](const world::SeenScore& s) { return s.car == car.identity; });
            if (rank == picture.ranking.end()) continue;
            const auto label = std::to_string(rank - picture.ranking.begin() + 1);
            const float scale = 1.25f * unit;
            const auto span = text_.size(label);
            const float left = std::clamp(x - span[0] * scale / 2, 0.f, std::max(0.f, screen.across - span[0] * scale));
            const float top = std::clamp(y - 32.5f * unit, 0.f, std::max(0.f, screen.down - span[1] * scale));
            text_.draw(label, left * screen.unit, top * screen.unit,
                       {.scale = scale * screen.unit, .colour = colourOf(0xffc8c8c8), .shadow = true, .key = keyOf(of.player, kPosition, car.identity)},
                       screen.width, screen.height);
            continue;
        }
        const uint64_t sign = keyOf(of.player, kSign, car.identity);
        if (nearly && car.flags) mark(texture(pack, values, "l1_starSprite"), place, blink, size * 1.5f, 12, false, keyOf(of.player, kStar, car.identity));
        if (car.flags == 4) mark(texture(pack, values, "l1_flagSprite4"), place, blink, size * 1.5f, 12, true, sign);
        else if (car.flags) mark(flag, place, 1, 0.75f, 33, true, sign);
        else if (nearly) mark(texture(pack, values, "l1_starSprite"), place, blink, size * 1.5f, 12, false, sign);
        const pita::Object* head = headOf(*car.pack);
        const uint64_t face = keyOf(of.player, kHead, car.identity);
        if (later && of.setup.flags()) continue;
        if (of.setup.coins() && !hit && !nearly) continue;
        if (!hit) {
            // PS2 0x1fa840: the team's star behind the head. Ours a third larger, there most heads hide it
            const uint64_t star = keyOf(of.player, kTeam, car.identity);
            if (team > 2) markWith(flat_.drawing("ours-teamstar"), place, 1, size * 1.375f, 12, false, star, teamColour(team));
            else if (team) markWith(flat_.texture(*data_, team == 1 ? "hudteama" : "hudteamb"), place, 1, size * 1.375f, 12, false, star);
            const Sprite shown = mark(head, place, 1, size, 12, false, face);
            if (team && of.setup.teamCount > 2 && shown.halfWidth > 0) {  // at its lower corner
                Sprite badge = shown;
                badge.x += shown.halfWidth * 0.8f, badge.y += shown.halfHeight * 0.8f, badge.halfWidth = badge.halfHeight = shown.halfWidth * 0.55f;
                badge.colour = (shown.colour & 0xff000000) | (teamColour(team) & 0xffffff), badge.key = star | uint64_t{1} << 32;
                sprite(screen, flat_.drawing(teamSign(team)), badge);
            }
            continue;
        }
        const float hitSize = later ? size : 2, margin = 12 * hitSize;
        if (!positions) mark(head, place, 1, hitSize, margin, false, face);
        mark(texture(pack, values, car.active ? "l1_stunnedSprite" : "l1_killedSprite"), place, 1, hitSize, margin, false, keyOf(of.player, kMark, car.identity));
    }
}

// 0x195d40: the face of who did it, then the weapon, in the middle above
void Display::drawWreck(Of& of, uint32_t car) {
    const auto& all = of.picture.wrecks;
    const auto last = std::find_if(all.rbegin(), all.rend(), [&](const world::SeenWreck& w) { return w.car == car; });
    // The latest message wins for this camera. Go! outlives the hold and can give way to a hit.
    const auto& opening = of.picture.opening;
    if (opening.countdown && (last == all.rend() || last->since < opening.since))
        return drawOpening(of.picture, of.setup, of.player, of.screen.width, of.screen.height);
    if (last == all.rend()) return;
    if (last->points || last->hint) return drawPoints(of, *last);
    const Screen& screen = of.screen;
    const bool later = of.setup.rules.overdrive();  // HD 0x24ecf0
    const float size = (of.look.views >= 3 ? 64.0f : 96.0f) * screen.size, between = 4 * screen.size, top = later ? 35 * screen.size : screen.y(8);
    float left = (later ? screen.across / 2 : screen.x(340)) - (last->face && last->weapon ? size + between / 2 : size / 2);
    for (const pita::Object* picture : {last->face, last->weapon}) {
        if (!picture) continue;
        box(screen, picture, left, top, left + size, top + size);
        left += size + between;
    }
}

void Display::drawPoints(Of& of, const world::SeenWreck& wreck) {
    Told& told = told_[wreck.car];
    if (told.since != wreck.since) told = {wreck.since, of.time};
    const auto [down, high] = drop(of.time - told.came);
    const std::string line = wreck.hint == 402 ? texts_["stunt_smacks"] : wreck.hint == 403 ? texts_["slide_smacks"] :
                             wreck.hint ? texts_.gateHint(wreck.hint) :
                             wreck.points == 1 ? texts_["flag_point"] : Texts::fill(texts_["flag_points"], {std::to_string(wreck.points)});
    const Screen& screen = of.screen;
    const float width = big_.size(line)[0];
    const float size = std::min(1.5f, (of.look.beside ? std::min(560.0f, screen.across - 24) : 560.0f) / std::max(1.0f, width)) * screen.size;
    float wide = 1 / std::sqrt(high), end = screen.y(8) + 80 * screen.size;
    if (wreck.hint == 402 || wreck.hint == 403) {
        // Between the place number and the weapon frame. At large score sizes let it settle below them.
        const float from = screen.x(0) + (of.look.views == 1 || of.setup.rules.overdrive() ? 208 : 128) * screen.scoreSize;
        const float to = screen.x(640) - 128 * screen.size;
        const float room = 2 * std::min(screen.x(340) - from, to - screen.x(340));
        if (room >= width * size / 2) wide = std::min(wide, room / std::max(1.f, width * size));
        else end += 80 * screen.scoreSize;
        of.message = {screen.x(340) - width * size * wide / 2, 0, width * size * wide, end};
    }
    Text::Style style;
    style.scale = size * high * screen.unit, style.wide = wide / high, style.shadow = true;
    const float left = screen.x(340) - width * size * wide / 2, top = -16 + (end + 16) * down - 32 * size * high;
    big_.draw(line, left * screen.unit, top * screen.unit, style, screen.width, screen.height);
}

void Display::drawWeapon(Of& of, const pita::Pack& pack, const pita::Object& values) {
    const Screen& screen = of.screen;
    const pita::Value* at = values.find("l1_weaponPosition");
    const Vec3* corner = at ? std::get_if<Vec3>(&at->data) : nullptr;
    if (!corner) throw FormatError("the display has no place for the weapon");
    // Leave room for Pause on the right and for the thumb below.
    const bool touch = of.look.touchArea.width > 0;
    const bool later = of.setup.rules.overdrive();  // HD 0x37c058: in the very corner
    const float unit = screen.size;
    const float x = touch ? screen.across - 144 : later ? screen.across - screen.edge - 3 * unit : screen.x((*corner)[0]);
    const float y = touch ? 12 : later ? 0 : screen.y((*corner)[1]);
    const float right = x - 50 * unit, left = right - 64 * unit, top = y + 14 * unit, bottom = top + 64 * unit;
    of.clock = {(left + right) / 2, y + (96 + 16) * unit};
    const size_t player = playerOf(of.picture, of.own.identity);  // whoever is looked at
    if (player >= of.picture.weapons.size() || !of.picture.weapons[player].pack) return;
    const world::SeenWeapon& weapon = of.picture.weapons[player];
    const bool alone = of.look.views <= 1;
    if (alone) box(screen, texture(pack, values, "weaponFrame"), left - 13 * unit, y, left + 115 * unit, y + 96 * unit);
    const pita::Object* unknown = texture(pack, values, "l1_defaultWeapon");
    const pita::Object* image = pita::iconOf(*weapon.pack, *weapon.weapon);
    box(screen, image ? image : unknown, left, top, right, bottom);
    if (of.own.damage == 2 || of.own.damage == 4) box(screen, unknown, left, top, right, bottom);
    if (weapon.left < 0) return;
    const float barRight = x - (alone ? 10 : later ? (of.look.views == 2 ? 27 : 17) : of.look.views == 2 ? 20 : 30) * unit;
    const float full = y + 76.5f * unit, end = full - std::clamp(weapon.left, 0.0f, 1.0f) * 54.75f * unit;
    if (!alone) {  // the original adds the 21.75 without the view's size
        const float away = 2.5f * unit, from = y + away + 21.75f, to = full + away;
        flat_.fill({(barRight - 12 * unit + away) * screen.unit, from * screen.unit, 12 * unit * screen.unit, (to - from) * screen.unit}, colourOf(0x80000000), screen.width, screen.height);
    }
    flat_.fill({(barRight - 12 * unit) * screen.unit, end * screen.unit, 12 * unit * screen.unit, (full - end) * screen.unit}, colourOf(kGold), screen.width, screen.height);
}

}  // namespace rerun::view

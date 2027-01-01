#include "shell/theatre.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "art/drawing.h"
#include "io/file.h"
#include "online/content.h"
#include "platform/log.h"
#include "shell/keeper.h"
#include "shell/rooms.h"
#include "sim_rate.h"

namespace rerun::shell {
namespace {

constexpr int kJump = 10;            // seconds
constexpr std::array<std::pair<float, const char*>, 5> kSpeeds{{{0.25f, "1/4 x"}, {0.5f, "1/2 x"}, {1, "1 x"}, {2, "2 x"}, {4, "4 x"}}};
constexpr double kAwake = 3.5, kPaused = 7;  // seconds that the bar stays after the last press
constexpr double kSigns = 0.25;      // seconds on the way to another moment before the bar says so

constexpr Argb kGround = 0xd0121218;

// Ours, white on nothing: what stands on the buttons
const char* const kPlay = R"(<svg viewBox="0 0 32 32"><path d="M9 4 L27 16 L9 28 Z" fill="#fff" stroke="#111" stroke-width="2"/></svg>)";
const char* const kPause = R"(<svg viewBox="0 0 32 32"><rect x="7" y="5" width="7" height="22" fill="#fff" stroke="#111" stroke-width="2"/><rect x="18" y="5" width="7" height="22" fill="#fff" stroke="#111" stroke-width="2"/></svg>)";
const char* const kArrow = R"(<svg viewBox="0 0 32 32"><path d="M20 5 L8 16 L20 27 Z" fill="#fff" stroke="#111" stroke-width="2"/></svg>)";
const char* const kCamera = R"(<svg viewBox="0 0 32 32"><rect x="3" y="10" width="18" height="13" rx="2" fill="#fff" stroke="#111" stroke-width="2"/><path d="M21 15 L29 10 L29 23 L21 18 Z" fill="#fff" stroke="#111" stroke-width="2"/><circle cx="8" cy="6.500" r="3.500" fill="#fff" stroke="#111" stroke-width="2"/><circle cx="16" cy="6.500" r="3.500" fill="#fff" stroke="#111" stroke-width="2"/></svg>)";

void icon(Canvas& canvas, const char* name, const char* drawing, float x, float y, float half, float turn = 0) {
    const std::string own = std::string("replay ") + name;
    if (!canvas.owns(own)) canvas.own(own, art::render(art::readDrawing(drawing), 128, 128));
    canvas.turned(own, x, y, half, half, {.colour = colour::kWhite, .turn = turn});
}

std::string clock(double seconds) {
    const int all = std::max(0, static_cast<int>(seconds)), s = all % 60;
    return std::to_string(all / 60) + (s < 10 ? ":0" : ":") + std::to_string(s);
}

}  // namespace

std::string refusalWords(const Texts& t, Refusal refusal, std::string_view edition) {
    switch (refusal) {
        case Refusal::None: return {};
        case Refusal::Unreadable: return t["replay_broken"];
        case Refusal::Edition: return Texts::fill(t["replay_edition"], {editionWords(edition)});
        case Refusal::Older: return t["replay_older"];
    }
    return {};
}

Theatre::Theatre(Context& context, const Editions& editions, const std::filesystem::path& file, bool waits) : c(context), editions_(editions), file_(file), waits_(waits) {
    try {
        replay_ = match::readReplay(readFile(file_));
    } catch (const std::exception& error) {
        log::print("replay %s: %s", file_.filename().string().c_str(), error.what());
        refuse(Refusal::Unreadable);
        return;
    }
    auto& about = replay_->about;
    about.online |= file_.stem().string().find(Keeper::kOnline) != std::string::npos;  // the older ones say it only in their name
    edition_ = about.edition;
    if (replay_->old) {
        for (const auto& edition : editions_.all()) tries_.emplace_back(edition, false);
        // Together with somebody who had only the Xbox version
        for (const auto& edition : editions_.all())
            if (edition.find("ps") != std::string::npos) tries_.emplace_back(edition, true);
    } else if (editions_.has(edition_)) tries_.emplace_back(edition_, about.original);
    player_ = about.seats.empty() ? 0 : about.seats.front();
    if (tries_.empty()) refuse(Refusal::Edition);
    else open();
}

Theatre::~Theatre() = default;

void Theatre::refuse(Refusal why) { refused_ = why, over_ = true; }
void Theatre::leave() { over_ = true, c.sounds.play("interfacepageturn"); }

void Theatre::open() {
    replayer_.reset(), level_.reset(), disc_.reset();
    const auto [edition, original] = tries_[try_];
    edition_ = edition;
    coming_ = std::async(std::launch::async, [this, edition, original, setup = replay_->about.setup] {
        Coming out;
        try {
            out.disc = editions_.open(edition);
            auto level = std::make_shared<LevelData>(original ? out.disc->level(setup.level, ArenaContent::Xbox) : out.disc->level(setup.level));
            if (setup.coins()) out.disc->addCoins(*level);
            out.level = std::move(level);
        } catch (const std::exception& error) {
            out.error = error.what();
        }
        return out;
    });
}

void Theatre::opening() {
    if (coming_.valid()) {
        if (coming_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        Coming got = coming_.get();
        disc_ = std::move(got.disc), level_ = std::move(got.level);
        if (level_) {
            const auto& about = replay_->about;
            const bool sure = c.state.replays.sure.contains(file_.filename().string()) || (!replay_->old && about.simulation == match::kSimulation && about.content == online::contentOf(*level_));
            replayer_ = std::make_unique<play::Replayer>(level_, *replay_, !sure);
            replayer_->watch(player_);
            return;
        }
        log::print("replay %s with %s: %s", file_.filename().string().c_str(), edition_.c_str(), got.error.c_str());
    } else {
        using Stand = play::Replayer::Stand;
        const Stand stand = replayer_->stand();
        if (stand == Stand::Checks) return;
        if (stand == Stand::Plays) {
            ready_ = true;
            c.state.replays.sure.insert(file_.filename().string());
            return;
        }
        if (stand == Stand::Strays) log::print("replay %s with %s: another way in second %u", file_.filename().string().c_str(), edition_.c_str(), *replayer_->strayed());
        else log::print("replay %s with %s: %s", file_.filename().string().c_str(), edition_.c_str(), replayer_->error().c_str());
    }
    if (++try_ < tries_.size()) return open();
    refuse(replay_->old || replay_->about.simulation != match::kSimulation || level_ ? Refusal::Older : Refusal::Unreadable);
}

float Theatre::opened() const {
    const float part = replayer_ ? 0.4f + 0.6f * replayer_->checked() : 0;
    return (static_cast<float>(try_) + part) / static_cast<float>(std::max<size_t>(tries_.size(), 1));
}

float Theatre::speed() const { return scene_ ? 1 : kSpeeds[speed_].first; }

void Theatre::wake() { awakeTill_ = std::max(awakeTill_, c.now() + (pauses_ ? kPaused : kAwake)); }

bool Theatre::barred() const { return !scene_ && (word_ != Word::None || c.now() < awakeTill_ || (aim_ && c.now() > aimedAt_ + kSigns)); }

void Theatre::step(std::array<Hands, kSeats> hands) {
    done_ = 0;
    for (Hands& h : hands)  // where a page has its way back stands the score here: this one is in the bar
        if (h.corner) h.corner = h.back = false, h.tap = true;
    const std::array<Hands, kSeats> old = std::exchange(held_, hands);
    if (over_) return;
    const auto fresh = [&](bool Hands::*key) {
        for (size_t p = 0; p < kSeats; p++)
            if (hands[p].*key && !(old[p].*key)) return true;
        return false;
    };
    if (fresh(&Hands::back)) return leave();
    if (opens()) {
        do opening();
        while (waits_ && opens() && !over_ && (std::this_thread::sleep_for(std::chrono::milliseconds(1)), true));
        if (!opens() && !over_) wake();
        return;
    }
    if (scene_) {
        bool on = false, again = false, onWas = false, againWas = false;
        for (size_t p = 0; p < kSeats; p++) {
            const Hands &h = hands[p], &o = old[p];
            const bool there = h.tap && scene_->replayAt(h.x, h.y);
            again |= h.again || there, on |= ((h.accept || h.start) && !h.again) || (h.tap && !there);
            againWas |= o.again, onWas |= (o.accept || o.start) && !o.again;
        }
        scene_->hold(on, again);
        if (on && !onWas) scene_->press(false);
        if (again && !againWas) scene_->press(true);
        if (scene_->end() == WinnersScene::End::Leave) return leave();
        if (scene_->end() == WinnersScene::End::Again) return go(1);
        if (fresh(&Hands::left)) act(Part::Back);
        return;
    }
    if (fresh(&Hands::accept) || (fresh(&Hands::start) && !fresh(&Hands::accept))) act(Part::Pause);
    if (fresh(&Hands::left)) act(Part::Back);
    if (fresh(&Hands::right)) act(Part::On);
    if (fresh(&Hands::up)) act(Part::Faster);
    if (fresh(&Hands::down)) act(Part::Slower);
    if (fresh(&Hands::older)) act(Part::Before);
    if (fresh(&Hands::newer)) act(Part::After);
    if (fresh(&Hands::view)) act(Part::Look);
    for (const Hands& h : hands) {
        if (!h.tap) continue;
        const Part part = barred() ? partAt(h.x, h.y) : Part::None;
        if (part == Part::Track) {
            const auto at = std::ranges::find(places_, Part::Track, &Place::part);
            go(static_cast<uint32_t>(std::lround(static_cast<double>(h.x - at->left) / static_cast<double>(at->right - at->left) * replayer_->length())));
            wake();
        } else if (part == Part::None && barred() && word_ == Word::None) awakeTill_ = 0;  // beside it: away with it
        else act(part);
    }
}

void Theatre::act(Part part) {
    wake();
    if (part == Part::None || part == Part::Bar) return;
    if (part == Part::Leave) return leave();
    c.sounds.play("interfacescroll");
    switch (part) {
        case Part::Pause:
            if (word_ != Word::None) return pauses_ = false, go(1);
            pauses_ = !pauses_;
            if (pauses_) c.sounds.endEffects(0.25f);
            else awakeTill_ = c.now() + 1;
            return;
        case Part::Back: return jump(-kJump);
        case Part::On: return jump(kJump);
        case Part::Slower: return faster(-1);
        case Part::Faster: return faster(1);
        case Part::Before: return look(-1);
        case Part::After: return look(1);
        case Part::Look: return turn();
        default: return;
    }
}

void Theatre::jump(int seconds) {
    const uint32_t length = replayer_->length();
    const int64_t from = aim_ ? *aim_ : scene_ ? length : moment_ ? moment_->step : 1;
    go(static_cast<uint32_t>(std::clamp<int64_t>(from + seconds * kStepsPerSecond, 1, std::max(length, 1u))));
}

void Theatre::go(uint32_t step) {
    step = std::clamp(step, 1u, std::max(replayer_->length(), 1u));
    if (!aim_) aimedAt_ = c.now();
    aim_ = step, fresh_ = true, word_ = Word::None;
    scene_.reset();
    c.sounds.endEffects(0.1f);
    replayer_->go(step);
}

void Theatre::faster(int by) {
    speed_ = static_cast<size_t>(std::clamp(static_cast<int>(speed_) + by, 0, static_cast<int>(kSpeeds.size()) - 1));
    if (quiet()) c.sounds.endEffects(0.25f);
}

void Theatre::look(int by) {
    const size_t many = moment_ ? moment_->picture.cameras.size() : 0;
    if (many < 2) return;
    if (usual_) moment_->picture.cameras[player_] = *usual_;
    player_ = (player_ + many + static_cast<size_t>(by + static_cast<int>(many))) % many;
    replayer_->watch(player_);
    cut_ = true;
    adopt(*moment_);
    catchUp();
}

// The other views of the one who is watched come with the steps that are worked out from now on: one that stands still is worked out again
void Theatre::catchUp() {
    if (pauses_ && !scene_ && view_ != View::Usual && moment_->player != player_) go(moment_->step);
}

void Theatre::turn() {
    view_ = static_cast<View>((static_cast<int>(view_) + 1) % 4);
    if (!moment_) return;
    if (usual_ && !scene_) moment_->picture.cameras[player_] = *usual_;
    cut_ = true;
    adopt(*moment_);
    catchUp();
}

void Theatre::adopt(play::Moment& moment) {
    usual_.reset();
    world::Picture& picture = moment.picture;
    if (moment.scene || player_ >= picture.cameras.size()) return;
    world::SeenCamera& camera = picture.cameras[player_];
    usual_ = camera;
    if (picture.opening.touring) return;
    if (view_ == View::Near || view_ == View::Far) {
        const auto& other = moment.views[static_cast<size_t>(view_ == View::Near ? match::CarView::Near : match::CarView::Far)];
        if (moment.player == player_ && other) camera = *other;
    } else if (view_ == View::Above && moment.player == player_ && moment.above) camera = *moment.above;
}

void Theatre::celebrate(play::Moment& moment) {
    if (!scene_) {
        log::print("replay %s with %s: the same to its end", file_.filename().string().c_str(), edition_.c_str());
        const auto& setup = this->setup();
        scene_ = std::make_unique<WinnersScene>(c, arenaCanvas(), *level_, match::Event{setup.mode, setup.variant}, false, std::vector<Opened>{});
        if (replay_->about.online) {
            Together all;
            for (const auto& row : moment.result.standings) {
                const bool plays = row.player && *row.player < setup.players.size();
                all.names.push_back(plays ? setup.players[*row.player].name : std::string());
                all.mine.push_back(plays && std::ranges::find(replay_->about.seats, *row.player) != replay_->about.seats.end());
            }
            scene_->tell(std::move(all));
        }
    }
    scene_->step(moment.picture);
    if (scene_->atTable()) replayer_->showTable();
}

void Theatre::move(float until, const std::function<void(const Next&)>& shows) {
    if (over_ || opens()) return;
    const double part = std::max(0.0, static_cast<double>(until) - done_);
    done_ = std::max(done_, static_cast<double>(until));
    const bool cut = fresh_;
    if (fresh_) at_ = 2;  // this one at once, also while it is paused
    else if (!pauses_) at_ += part * static_cast<double>(speed());
    while (at_ > 1) {
        while (waits_ && !replayer_->waiting() && !replayer_->ends()) std::this_thread::sleep_for(std::chrono::microseconds(200));
        const size_t wanted = static_cast<size_t>(std::ceil(at_ - 1)), left = std::min(wanted, replayer_->waiting());
        play::Moment* const next = left ? replayer_->take() : nullptr;
        if (!next) {
            if (!fresh_) at_ = 1;
            if (replayer_->ends() && word_ == Word::None && !scene_) {
                word_ = replayer_->strayed() ? Word::Strayed : Word::Ends;
                log::print("replay %s with %s: %s step %u", file_.filename().string().c_str(), edition_.c_str(), word_ == Word::Strayed ? "another way after" : "breaks off after", moment_ ? moment_->step : 0);
                c.sounds.endEffects(0.5f);
            }
            return;
        }
        moment_ = next, at_ -= 1, fresh_ = false;
        aim_.reset();
        adopt(*next);
        if (next->scene) celebrate(*next);
        shows({*next, cut, left <= 2});
    }
}

std::string Theatre::name(size_t player) const {
    const auto& players = setup().players;
    if (player >= players.size()) return {};
    if (!players[player].name.empty()) return players[player].name;
    const size_t driver = players[player].character;
    return driver < c.lists.characters.size() ? c.lists.characters[driver].name : std::string();
}

Theatre::Part Theatre::partAt(float x, float y) const {
    for (const Place& p : places_)
        if (x >= p.left && x < p.right && y >= p.top && y < p.bottom) return p.part;
    return Part::None;
}

void Theatre::drawWord(Canvas& canvas) const {
    constexpr float kScale = 0.9f, kWide = 420;
    const std::string words = canvas.wrapped(c.texts[word_ == Word::Strayed ? "replay_strayed" : "replay_ends"], kWide, kScale);
    const auto [wide, high] = canvas.textSize(words, kScale);
    const float top = 150, half = std::max(wide, 200.0f) / 2 + 24;
    canvas.area(320 - half, top, 320 + half, top + high + 32, kGround);
    canvas.text(words, colour::kWhite, 320, top + 12, {.scale = kScale, .centred = true, .maxWidth = kWide});
}

void Theatre::drawBar(Canvas& canvas, double now) const {
    using input::Family;
    const bool touching = canvas.touching;
    const float half = std::min((canvas.right() - canvas.left()) / 2 - 8, 440.0f), left = 320 - half, right = 320 + half;
    const float high = touching ? 104.0f : 82.0f, top = canvas.bottom() - high - 6;
    const auto place = [&](Part part, float l, float t, float r, float b) { places_.push_back({part, l, t, r, b}); };
    canvas.area(left - 2, top - 2, right + 2, top + high + 2, colour::kBlack);
    canvas.area(left, top, right, top + high, colour::kPage);
    canvas.area(left, top + high - 3, right, top + high, colour::kPanel);

    // The time: what is over in green, and where a jump leads to
    const double length = static_cast<double>(std::max(replayer_->length(), 1u)) / kStepsPerSecond;
    const double at = aim_ ? static_cast<double>(*aim_) / kStepsPerSecond : moment_ ? (static_cast<double>(moment_->step) - 1 + std::clamp(at_, 0.0, 1.0)) / kStepsPerSecond : 0;
    const float road = top + 17, from = left + 64, to = right - 64, here = from + (to - from) * static_cast<float>(std::clamp(at / length, 0.0, 1.0));
    const Lettering small{.scale = 0.7f, .centred = true, .small = true, .maxWidth = 56};
    canvas.text(clock(at), colour::kWhite, left + 32, top + 4, small);
    canvas.text(clock(length), colour::kWhite, right - 32, top + 4, small);
    canvas.area(from - 2, road - 6, to + 2, road + 6, colour::kBlack);
    canvas.area(from, road - 4, to, road + 4, colour::kDarkGreen);
    canvas.area(from, road - 4, here, road + 4, colour::kGreen);
    const bool travels = aim_ && now > aimedAt_ + kSigns;
    const float knob = travels ? 9 + 3 * static_cast<float>(std::sin(now * 12)) : 9;
    canvas.area(here - 5, road - knob, here + 5, road + knob, colour::kBlack);
    canvas.area(here - 3, road - knob + 2, here + 3, road + knob - 2, travels ? colour::kTrademark : colour::kWhite);
    place(Part::Track, from, top, to, top + 30);

    // The buttons, each beside what it does. For a finger there are plates instead
    struct Cell {
        float wide;
        Part less, more;  // None: there is one button alone
        SDL_Scancode keys[2];
        SDL_GameControllerButton pads[2];
        std::string words;
    };
    const auto& controls = c.state.machine.controls;
    const Cell cells[] = {
        {0.75f, Part::None, Part::Pause, {SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_RETURN}, {SDL_CONTROLLER_BUTTON_INVALID, SDL_CONTROLLER_BUTTON_A}, {}},
        {1.4f, Part::Back, Part::On, {SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT}, {SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT}, Texts::fill(c.texts["replay_seconds"], {std::to_string(kJump)})},
        {1.35f, Part::Slower, Part::Faster, {SDL_SCANCODE_DOWN, SDL_SCANCODE_UP}, {SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_UP}, kSpeeds[speed_].second},
        {2.4f, Part::Before, Part::After, {SDL_SCANCODE_Q, SDL_SCANCODE_E}, {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER}, name(player_)},
        {1.9f, Part::None, Part::Look, {SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN}, {SDL_CONTROLLER_BUTTON_INVALID, SDL_CONTROLLER_BUTTON_INVALID}, c.texts[std::array{"view_near", "view_usual", "view_far", "view_above"}[static_cast<size_t>(view_)]]},
        {1.35f, Part::None, Part::Leave, {SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_ESCAPE}, {SDL_CONTROLLER_BUTTON_INVALID, SDL_CONTROLLER_BUTTON_B}, c.texts["back"]},
    };
    float all = 0;
    for (const Cell& cell : cells) all += cell.wide;
    const float cellTop = top + 34, cellBottom = top + high - 6, middle = (cellTop + cellBottom) / 2, each = (right - left - 8) / all;
    const float mark = touching ? 15.0f : 13.0f;
    const Family family = canvas.buttons.family;
    float x = left + 4;
    for (const Cell& cell : cells) {
        const float l = x + 3, r = x + each * cell.wide - 3, centre = (l + r) / 2;
        x += each * cell.wide;
        canvas.area(l - 1, cellTop - 1, r + 1, cellBottom + 1, colour::kBlack);
        canvas.area(l + 1, cellTop + 1, r - 1, cellBottom - 1, colour::kDarkGreen);
        const auto button = [&](int which, float at2, Part part) {
            if (touching) {
                if (part != Part::Pause && part != Part::Look) {
                    constexpr float kQuarter = 1.5707964f;
                    const float turned = part == Part::On || part == Part::After ? 2 * kQuarter : part == Part::Faster ? kQuarter : part == Part::Slower ? -kQuarter : 0;
                    icon(canvas, "arrow", kArrow, at2, middle, mark, turned);
                }
                return;
            }
            std::optional<Source> source;
            if (part == Part::Look) {
                const auto& own = (family == Family::Keyboard ? controls.keys : controls.pad)[Action::View];
                if (!own.empty()) source = own.front();
            } else source = family == Family::Keyboard ? Source::key(cell.keys[which]) : Source::button(cell.pads[which]);
            if (source) canvas.button(*source, family, at2, middle, mark, colour::kWhite, canvas.buttons.turned);
        };
        float wordsLeft = l + 4, wordsRight = r - 4;
        if (cell.less != Part::None) {
            button(0, l + mark + 2, cell.less), button(1, r - mark - 2, cell.more);
            wordsLeft = l + 2 * mark + 5, wordsRight = r - 2 * mark - 5;
            place(cell.less, l, cellTop - 2, centre, cellBottom + 6), place(cell.more, centre, cellTop - 2, r, cellBottom + 6);
        } else {
            if (!touching) button(1, l + mark + 2, cell.more), wordsLeft = l + 2 * mark + 5;
            place(cell.more, l, cellTop - 2, r, cellBottom + 6);
        }
        const float room = wordsRight - wordsLeft, wordsMiddle = (wordsLeft + wordsRight) / 2;
        if (cell.more == Part::Pause) {
            const bool still = pauses_ || word_ != Word::None;
            icon(canvas, still ? "play" : "pause", still ? kPlay : kPause, wordsMiddle, middle, touching ? 15.0f : 12.0f);
            continue;
        }
        if (cell.more == Part::Look) {
            icon(canvas, "camera", kCamera, wordsLeft + 11, middle, 11);
            canvas.text(cell.words, colour::kWhite, wordsLeft + 25, middle - canvas.lineHigh(0.7f, true) / 2, {.scale = 0.7f, .small = true, .maxWidth = room - 25});
            continue;
        }
        canvas.text(cell.words, colour::kWhite, wordsMiddle, middle - canvas.lineHigh(0.75f, true) / 2, {.scale = 0.75f, .centred = true, .small = true, .maxWidth = room});
    }
    place(Part::Bar, left, top, right, canvas.bottom());
}

void Theatre::draw(Canvas& canvas, double now) const {
    places_.clear();
    if (opens() || over_ || scene_) return;
    if (word_ != Word::None) drawWord(canvas);
    if (!barred()) return;
    drawBar(canvas, now);
}

}  // namespace rerun::shell

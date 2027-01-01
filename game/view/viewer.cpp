#include "view/viewer.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <numbers>
#include <unordered_map>
#include <utility>
#include <variant>

#include "data/menu_lists.h"
#include "io/file.h"
#include "io/text.h"
#include "match/replay_file.h"
#include "physics/cut.h"
#include "pita/original.h"
#include "pita/parts.h"
#include "platform/log.h"
#include "platform/paths.h"
#include "sim_rate.h"
#include "view/match_view.h"

namespace rerun::view {
namespace {

constexpr float kDegree = std::numbers::pi_v<float> / 180;
constexpr float kSpeed = 15.0f;  // of the camera, metres a second
constexpr uint32_t kBehindPack = 0xff9c8f86;

constexpr std::string_view kKeys =
    "W A S D move, Q E down and up, Shift faster, mouse with a button held or arrows: look\n"
    "N next arena, M next mode, C next car (with Shift: back), V drive, H hides this, Esc quits\n"
    "Pad: sticks and triggers fly, A car, X arena, Y mode, Back drive, Start hides this";
constexpr std::string_view kDriveKeys =
    "W S ahead and back, A D turn, up and down pitch, Space and left Control weapons, T taunt, F horn\n"
    "N next arena, M next mode, V free camera or next player, H hides this, Esc quits\n"
    "Pad: triggers ahead and back, left stick turns, A and B weapons, Y taunt, X horn, Back free camera, Start hides this";

std::vector<std::string> arenaNames(const Disc& disc) {
    std::vector<std::string> out;
    for (const auto& arena : readArenas(disc)) out.push_back(arena.level);
    return out;
}

const pita::Object* functionOf(const pita::Pack& pack, std::string_view name) {
    for (const pita::Object& object : pack.objects)
        if (object.behaviour && object.behaviour->name == name) return &object;
    return nullptr;
}

}  // namespace

Viewer::Viewer(const Disc& disc, const ViewerOptions& options)
    : disc_(disc), options_(options), arenas_(arenaNames(disc)), scene_(disc), flat_(disc), text_(std::make_unique<Text>(disc, flat_, options.font)), display_(disc, flat_) {
    flat_.originalLetters(options.originalLetters);
    display_.language(options.language);
    view_ = options.view;
    load();
    if (!options.hasCamera) return;
    eye_ = {options.camera[0], options.camera[1], options.camera[2]};
    turn_ = options.camera[3] * kDegree, tilt_ = options.camera[4] * kDegree;
}

Viewer::~Viewer() { saveRecording(); }

namespace {

// What fades by a signal of its own is all there until a match says otherwise
void showWhole(Posed& thing) {
    if (!thing.pack->mesh) return;
    const uint32_t signal = pita::signalNumber(thing.pack->mesh->opacity);
    if (signal && signal <= thing.signals.size()) thing.signals[signal - 1] = 1;
}

}  // namespace

void Viewer::load() {
    saveRecording();
    match_.reset();
    if (!options_.replay.empty()) options_.match = match::readReplay(readFile(paths::fromUtf8(options_.replay))).about.setup;
    auto data = std::make_unique<LevelData>(disc_.level(options_.match.level));
    if (options_.match.coins()) disc_.addCoins(*data);
    for (const std::string& car : std::exchange(options_.drivers, {})) {
        const std::optional<size_t> character = data->character(car);
        if (!character) throw FormatError("no character has the car " + car);
        options_.match.players.push_back({"", static_cast<match::CharacterId>(*character), match::Difficulty::ToonPro});
    }
    look_ = {};
    look_.signals.fill(1);
    things_.clear();
    scene_.use(*data);
    effects_.use(*data);
    data_ = std::move(data);
    cut_ = true;
    if (!options_.pack.empty()) {
        const pita::Pack* pack = data_->pack(options_.pack);
        if (!pack) throw FormatError("no pack named " + options_.pack);
        things_.push_back(pose(*pack, {}));
        things_[0].identity = 1;
        showWhole(things_[0]);
        look_.surroundings = {0.125f, 0.125f, 0.125f};  // as in most levels
        const Posed& thing = things_[0];
        turn_ = 215 * kDegree, tilt_ = -20 * kDegree;
        eye_ = thing.middle - Camera::at({}, turn_, tilt_).place.axis[2] * (length(thing.half) * 1.6f);
        return;
    }
    const Surroundings around = surroundingsOf(*data_);
    look_ = around.look, ownSurroundings_ = look_.surroundings;
    background_ = around.background, farthest_ = around.farthest;
    display_.use(*data_);
    if (options_.state.empty()) startMatch();
    else {
        look_.surroundings = surroundingsIn(options_.drawing, ownSurroundings_, options_.hdLighting);
        readState();
    }
}

void Viewer::startMatch() {
    saveRecording();
    if (!options_.replay.empty()) {
        match_ = std::make_unique<play::RunningMatch>(*data_, match::readReplay(readFile(paths::fromUtf8(options_.replay))).match);
        options_.replay.clear();  // the next arena is a match of its own
    } else {
        match_ = std::make_unique<play::RunningMatch>(*data_, options_.match);
        if (!options_.record.empty()) match_->keep();
    }
    const std::vector<match::PlayerInput> nothing(players());
    display_.use(*data_);
    // Let the display see half a second of score and message changes, plus the step before.
    // Keep the last frame for motion without presenting any of the skipped frames.
    bool before = false;
    for (uint32_t left = std::exchange(options_.skip, 0); left; left--) {
        if (left <= kStepsPerSecond / 2 + 1 && view_ && view_ <= match_->picture().cameras.size()) {
            show();
            record(options_.width, options_.height);
            before = left == 1;
        }
        match_->step(nothing);
    }
    show();
    view_ = std::min(view_, match_->picture().cameras.size());
    log::print("%s: %zu things, %zu cars", options_.match.level.c_str(), seen_.all().size(), cars().size());
    car_ = 0;
    const std::vector<const world::SeenPack*> all = cars();
    for (size_t i = all.size(); i-- > 0;)
        if (all[i]->player == 0) car_ = i;
    behindCar();
    if (before && view_) cut_ = false, afterSkip_ = true;
}

void Viewer::show() {
    const auto& picture = match_->picture();
    seen_.take(picture);
    seen_.paintFlags(flat_);
    scene_.keep(picture.made);
    look_.signals = picture.signals;
    look_.surroundings = surroundingsIn(options_.drawing, ownSurroundings_, options_.hdLighting, &picture);
}

void Viewer::saveRecording() {
    if (match_) match_->finish();
    if (options_.record.empty() || !match_ || !match_->steps()) return;
    const std::vector<uint8_t> bytes = match::writeRecording(match_->recording());
    if (writeFile(paths::fromUtf8(options_.record), bytes.data(), bytes.size())) log::print("%s: %u steps", options_.record.c_str(), match_->steps());
    else log::print("cannot write %s", options_.record.c_str());
    options_.record.clear();
}

std::vector<const world::SeenPack*> Viewer::cars() const {
    std::vector<const world::SeenPack*> out;
    if (!match_) return out;
    for (const world::SeenPack& pack : match_->picture().packs)
        if (!pack.holder && !pack.onScreen && pack.frames && pita::kindOf(*pack.pack) == pita::kCarKind) out.push_back(&pack);
    return out;
}

void Viewer::readState() {
    std::ifstream in(paths::fromUtf8(options_.state));
    std::string word;
    things_.clear();
    displays_ = {};
    const auto named = [&](const std::string& name) {
        const pita::Pack* pack = data_->pack(name);
        if (!pack) pack = data_->pack(std::string(pita::laterCar(name)));
        if (!pack) log::print("%s: no pack %s", options_.state.c_str(), name.c_str());
        return pack ? &data_->original(*pack) : nullptr;  // as in a match under the Xbox's rules
    };
    const auto packOf = [&] {
        std::string name;
        in >> name;
        return named(name);
    };
    const pita::Level level = ownLevel(*data_);
    airTextures_.clear();
    const auto textureOf = [&](std::string_view function, std::string_view field) -> const pita::Object* {
        for (const pita::InstanceObject& object : level.objects) {
            if (!object.behaviour || object.behaviour->name != function) continue;
            for (const pita::Value& value : object.values) {
                const auto* to = value.name == field ? std::get_if<pita::Reference>(&value.data) : nullptr;
                if (!to || to->index >= level.objects.size()) continue;
                pita::Object& texture = airTextures_.emplace_back();
                texture.info = level.objects[to->index].info, texture.values = std::vector<pita::Value>(level.objects[to->index].values);
                return &texture;
            }
        }
        return nullptr;
    };
    std::vector<Posed> balls;
    std::unordered_map<std::string, const pita::Pack*> batches;
    const auto firstOf = [&](const std::string& batch) {
        const auto [it, added] = batches.emplace(batch, nullptr);
        if (added)
            if (const auto read = data_->batch(batch)) it->second = read->instances.at(0).pack;
        return it->second;
    };
    bool shown = false;  // the last thing
    while (in >> word) {
        if (word == "signals") {
            for (float& v : look_.signals) in >> v;
        } else if (word == "camera") {
            Transform& place = camera_.place;
            for (float& v : place.position) in >> v;
            for (Vec3& axis : place.axis)
                for (float& v : axis) in >> v;
            place.axis[0] = place.axis[0] * -1.0f;  // the original's goes to the left
            in >> camera_.focal >> camera_.nearest >> camera_.farthest;
            fixedCamera_ = true;
            const Vec3& ahead = place.axis[2];
            eye_ = place.position, turn_ = std::atan2(ahead[1], ahead[0]), tilt_ = std::asin(std::clamp(ahead[2], -1.0f, 1.0f));
        } else if (word == "around") {
            for (float& v : look_.surroundings) in >> v;
        } else if (word == "thing") {
            std::string name;
            int hidden = 0, bits = 0;
            size_t count = 0;
            in >> name >> hidden >> bits >> count;
            decltype(Posed::signals) signals;
            uint32_t picture = 0;
            for (float& v : signals) in >> v;
            in >> picture;
            std::vector<Transform> frames;
            for (size_t i = 0; i < count && in; i++) {
                Vec3 position;
                Quat turn;
                for (float& v : position) in >> v;
                for (float& v : turn) in >> v;
                frames.push_back(Transform::from(position, turn));
            }
            const pita::Pack* pack = named(name);
            shown = pack && !hidden && !frames.empty();
            if (shown) {
                things_.push_back(poseFrames(*pack, std::move(frames)));
                things_.back().signals = signals, things_.back().picture = picture;
            }
        }
        else if (word == "top") {
            Vec3 place{};
            for (float& v : place) in >> v;
            if (shown) things_.back().shadowFrom = place;
        } else if (word == "bend") {
            Bent bent;
            int axis = 0, kind = 0;
            size_t count = 0;
            in >> bent.frame >> axis >> kind >> count;
            const physics::SoftForm form{static_cast<uint8_t>(axis), static_cast<uint8_t>(kind)};
            std::vector<physics::V3> coefficients(count);
            for (physics::V3& c : coefficients) {
                Vec3 v;
                for (float& x : v) in >> x;
                c = v;
            }
            if (!shown) continue;
            bent.now = bent.before = bendOf(form, coefficients);
            things_.back().bends.push_back(bent);
        } else if (word == "sprite") {
            int which = 0;
            size_t count = 0;
            world::SeenSprite seen;
            in >> which >> seen.frame >> count;
            for (size_t i = 0; i < count && in; i++) {
                std::array<Vec3, 2> v{};
                for (Vec3& of : v)
                    for (float& x : of) in >> x;
                seen.particles.push_back({v[0], v[0], v[1]});
            }
            if (!shown) continue;
            for (const pita::Object& object : things_.back().pack->objects)
                if (object.info && object.info->name == "l1_rtf_sprite" && which-- == 0) seen.sprite = &object;
            if (!seen.sprite) throw FormatError(options_.state + ": a sprite that its pack has not");
            seen.pack = things_.back().number = static_cast<uint32_t>(things_.size());
            displays_.sprites.push_back(std::move(seen));
        } else if (word == "half") {  // the last thing is what a plane leaves of a pack
            std::string of;
            Vec3 normal{};
            float way = 0;
            in >> of;
            for (float& x : normal) in >> x;
            in >> way;
            const pita::Pack* whole = data_->pack(of);
            if (!whole) throw FormatError(options_.state + ": no pack " + of);
            if (!shown) continue;
            halves_.push_back(physics::halfOf(*whole, *things_.back().pack, {normal, way}).pack);
            things_.back() = poseFrames(*halves_.back(), std::vector<Transform>(things_.back().frames));
        } else if (word == "burn") {
            std::string by;
            Vec3 middle{}, normal{};
            world::SeenBurn seen;
            in >> by >> seen.ash;
            for (float& x : middle) in >> x;
            for (float& x : normal) in >> x;
            in >> seen.way;
            seen.middle = middle, seen.normal = normal;
            const pita::Pack* burner = data_->pack(by);
            const pita::Object* cinder = burner ? functionOf(*burner, "dp_cinder") : nullptr;
            if (!cinder) throw FormatError(options_.state + ": nothing burns by " + by);
            seen.texture = pita::referred(*burner, *cinder, seen.ash ? "m1_CinderAshTexture" : "m1_CinderBurnTexture");
            if (shown) things_.back().burn = burnOf(seen, things_.back().frames.front());
        } else if (word == "line") {
            size_t frame = 0;
            int steps = 0;
            std::array<Vec3, 5> v{};  // in the frame: the point and the one outside; in the world: its way
            in >> frame;
            for (Vec3& of : v)
                for (float& x : of) in >> x;
            in >> steps;
            if (!shown) continue;
            const Posed& thing = things_.back();
            const auto bent = std::ranges::find(thing.bends, frame, &Bent::frame);
            const auto inWorld = [&](const Vec3& p) { return bent != thing.bends.end() ? bentPlace(bent->now, p) : thing.frames.at(frame)(p); };
            displays_.speedLines.push_back({0, static_cast<uint32_t>(displays_.speedLines.size()), inWorld(v[0]), {v[2], v[3], v[4]}, inWorld(v[1]), static_cast<uint8_t>(steps)});
        } else if (word == "ball") {
            std::string batch, lit;
            Vec3 position, middle;
            Quat turn;
            Vec3 stretch{};
            Posed ball;
            float size = 0, film = 0, fifteen = 0;
            Posed::Ball own;
            in >> batch;
            for (float& x : position) in >> x;
            for (float& x : turn) in >> x;
            in >> size >> film >> fifteen;
            for (float& x : middle) in >> x;
            in >> own.outlined >> own.nearest >> own.end >> lit;
            for (float& x : stretch) in >> x;
            ball.pack = firstOf(batch);
            if (!ball.pack) continue;
            Transform place = Transform::from(position, turn);
            if (stretch != Vec3{}) {
                const Bend bend = stretched(place, stretch, position, size);
                ball.bends.push_back({0, bend, bend});
            }
            for (Vec3& axis : place.axis) axis = axis * size;
            ball.frames.assign(std::max<size_t>(ball.pack->frames.size(), 1), place);
            ball.middle = own.middle = middle, own.scattered = true;
            if (fifteen >= 0) own.fifteen = fifteen;
            if (const pita::Pack* maker = lit == "-" ? nullptr : data_->pack(lit))
                if (const pita::Object* fire = functionOf(*maker, "dwFireBallHack")) own.flame = pita::spriteTexture(*maker, *fire);
            ball.signals[0] = film, ball.ball = own;
            balls.push_back(std::move(ball));
        } else if (word == "match") {
            int mode = 0;
            in >> mode >> options_.match.rules.smacksToWin >> options_.match.rules.gatesToWin >> displays_.decided >> displays_.beat;
            if (mode < 0 || static_cast<size_t>(mode) >= pita::kGameModes) throw FormatError(options_.state + ": no such mode");
            options_.match.mode = static_cast<pita::GameMode>(mode), options_.match.rules.set = match::RuleSet::Xbox;
        } else if (word == "screen") {
            world::SeenPack screen;
            screen.pack = packOf(), screen.onScreen = true;
            if (screen.pack) displays_.packs.push_back(screen);
        } else if (word == "car") {
            world::SeenCar car;
            int damage = 0, flags = 0;
            Vec3 place;
            in >> car.identity;
            car.pack = packOf();
            in >> car.active >> damage >> car.damagedBy >> flags;
            for (float& v : place) in >> v;
            car.damage = static_cast<uint8_t>(damage), car.flags = static_cast<uint8_t>(flags), car.place = place;
            if (car.pack) displays_.cars.push_back(car);
        } else if (word == "rank") {
            world::SeenScore& score = displays_.ranking.emplace_back();
            in >> score.car >> score.score;
        } else if (word == "player") {
            in >> displays_.playerCars.emplace_back();
        } else if (word == "flag") {
            Vec3 place{};
            for (float& v : place) in >> v;
            displays_.flags.push_back(place);
        } else if (word == "pointer") {
            world::SeenPointer pointer;
            uint32_t car = 0;
            Vec3 goal{};
            in >> car;
            pointer.arrow = packOf();
            for (float& v : goal) in >> v;
            pointer.goal = goal;
            pointer.player = static_cast<uint32_t>(std::ranges::find(displays_.playerCars, car) - displays_.playerCars.begin());
            if (pointer.arrow) displays_.pointers.push_back(pointer);
        } else if (word == "clock") {
            in >> displays_.step >> displays_.ticks;
        } else if (word == "mist") {
            world::SeenFog::View v;
            in >> v.bottom >> v.top >> v.ground;
            for (auto& centre : v.centres) in >> centre[0] >> centre[1];
            in >> v.other[0] >> v.other[1];
            if (const pita::Object* mist = textureOf("dwGroundFog", "fogTexture")) displays_.fog.push_back({mist, {v}});
        } else if (word == "rod") {
            world::SeenRod& rod = displays_.rods.emplace_back();
            for (physics::V3& end : rod.now) {
                Vec3 place;
                for (float& x : place) in >> x;
                end = place;
            }
            in >> rod.colour >> rod.width;
            rod.before = rod.now;
        } else if (word == "rain") {
            world::SeenRain::View v;
            Vec3 splash;
            in >> v.level;
            for (float& x : splash) in >> x;
            in >> v.since;
            v.splashes = true, v.splash = splash;
            if (const pita::Object* wet = textureOf("dwRain", "rainTexture")) displays_.rain.push_back({wet, {v}});
        }
        if (!in) throw FormatError(options_.state + " is no state");
    }
    log::print("%s: %zu things, %zu balls, %zu sprites", options_.state.c_str(), things_.size(), balls.size(), displays_.sprites.size());
    std::move(balls.begin(), balls.end(), std::back_inserter(things_));
}

// In a match messages start and stop it; here it goes round
void Viewer::moveFilm() {
    Posed& thing = things_[0];
    if (!thing.pack->film || thing.pack->meshes.size() < 2) return;
    const float whole = thing.pack->meshes.back()->filmTime;
    if (whole > 0) thing.signals.at(thing.pack->film - 1u) = std::fmod(static_cast<float>(steps_) / kStepsPerSecond, whole);
}

// Where the game's own camera would stand
void Viewer::behindCar() {
    cut_ = true;
    fixedCamera_ = false;
    const std::vector<const world::SeenPack*> all = cars();
    if (all.empty()) return;
    const physics::Pose& root = match_->picture().framesOf(*all[car_ % all.size()]).front().place;
    const Transform car = Transform::from(root.position, root.turn);
    turn_ = std::atan2(car.axis[0][1], car.axis[0][0]), tilt_ = -12 * kDegree;
    eye_ = car.position - car.axis[0] * 9.0f + Vec3{0, 0, 4};
}

void Viewer::nextArena(int way) {
    options_.state.clear();
    if (arenas_.empty()) return;
    const auto same = [&](const std::string& name) { return sameText(name, options_.match.level); };
    const auto now = std::find_if(arenas_.begin(), arenas_.end(), same);
    const size_t at = now == arenas_.end() ? 0 : static_cast<size_t>(now - arenas_.begin()) + arenas_.size() + static_cast<size_t>(way);
    options_.match.level = arenas_[at % arenas_.size()];
    options_.pack.clear();
    load();
}

void Viewer::nextMode() {
    if (!match_) return;
    options_.match.mode = static_cast<pita::GameMode>((static_cast<size_t>(options_.match.mode) + 1) % pita::kGameModes);
    cut_ = true;
    startMatch();
}

void Viewer::nextCar(int way) {
    const size_t count = cars().size();
    if (!count) return;
    car_ = (car_ + count + static_cast<size_t>(way)) % count;
    view_ = 0;
    behindCar();
}

void Viewer::nextView() {
    if (match_) view_ = (view_ + 1) % (match_->picture().cameras.size() + 1);
}

std::string Viewer::title() const {
    if (!options_.pack.empty()) return options_.pack;
    constexpr const char* kModes[] = {"flags", "race", "smacks"};
    std::string out = options_.match.level + ", " + kModes[static_cast<size_t>(options_.match.mode)];
    if (view_) out += ", player " + std::to_string(view_);
    if (const auto all = cars(); !view_ && !all.empty()) {
        std::string name = all[car_ % all.size()]->pack->name;
        if (name.starts_with("rh")) name.erase(0, 2);
        out += ", car " + std::to_string(car_ % all.size() + 1) + " of " + std::to_string(all.size()) + ": " + name;
    }
    if (match_ && match_->replays()) {
        out += ", recording, second " + std::to_string(match_->steps() / kStepsPerSecond) + " of " + std::to_string(match_->length() / kStepsPerSecond);
        if (match_->strayed()) out += ", another way since " + std::to_string(*match_->strayed());
    }
    return out;
}

void Viewer::step(const ViewerInput& input, std::span<const match::PlayerInput> players, bool here) {
    if (match_) {
        const std::vector<match::PlayerInput> nothing(this->players());
        arrive();
        match_->begin(driving() && players.size() == nothing.size() ? players : nothing, here);
    }
    if (input.turn != 0 || input.tilt != 0 || input.right != 0 || input.up != 0 || input.forward != 0) fixedCamera_ = false;
    turn_ += input.turn;
    tilt_ = std::clamp(tilt_ + input.tilt, -89 * kDegree, 89 * kDegree);
    const Transform view = Camera::at({}, turn_, tilt_).place;
    const float way = kSpeed * input.fast / kStepsPerSecond;
    eye_ = eye_ + (view.axis[0] * input.right + view.axis[2] * input.forward + Vec3{0, 0, 1} * input.up) * way;
    steps_++;
    if (!options_.pack.empty()) moveFilm();
    if (options_.spin != 0 && !options_.pack.empty()) {
        spun_ += options_.spin * kDegree / kStepsPerSecond;
        const Posed before = std::move(things_[0]);
        things_[0] = pose(*before.pack, Transform::from({}, {std::cos(spun_ / 2), 0, 0, std::sin(spun_ / 2)}));
        things_[0].identity = before.identity, things_[0].signals = before.signals, things_[0].picture = before.picture;
    }
}

void Viewer::arrive() {
    if (!working()) return;
    match_->finish();
    show();
}

void Viewer::record(int width, int height) {
    flat_.pictureHeight(height);
    gpu::Device& device = gpu::Get();
    if (width != width_ || height != height_) {
        if (colour_) device.DestroyTexture(colour_), device.DestroyTexture(depth_);
        gpu::TextureInfo info;
        info.width = width_ = width, info.height = height_ = height;
        info.target = info.scene = true;
        colour_ = device.CreateTexture(info, nullptr, "picture");
        info.format = gpu::Format::Depth;
        depth_ = device.CreateTexture(info, nullptr, "depth");
    }
    device.Begin();
    if (std::exchange(cut_, false)) device.Cut();
    device.SetTarget(colour_, depth_);
    device.SetViewport({0, 0, width, height});
    device.Clear(7, options_.pack.empty() ? backgroundIn(options_.drawing, background_, options_.hdLighting) : kBehindPack, 1.0f, 0);
    look_.hdLighting = options_.hdLighting;
    look_.outlines = options_.outlines, look_.shadows = options_.shadows, look_.samples = options_.samples, look_.drawing = options_.drawing, look_.pixel = static_cast<float>(height) / 480;
    Camera camera = Camera::at(eye_, turn_, tilt_);
    camera.farthest = farthest_;
    if (fixedCamera_) camera = camera_;
    if (!match_ && fixedCamera_ && displays_.playerCars.size() == 2) camera.focal *= 2;  // half of the screen: see MatchView
    if (match_ && view_) {
        const world::Picture& picture = match_->picture();
        camera = cameraOf(picture.end ? picture.end->camera : picture.cameras[view_ - 1], view_ - 1);
        camera.farthest = farthest_;
    }
    Scene::Others others;
    std::vector<Posed> own;
    Display::Look view;
    if (!match_) view.views = std::max<size_t>(displays_.playerCars.size(), 1);  // a state's first player alone, as large as there
    if (match_ || (fixedCamera_ && !options_.state.empty())) {
        // The free camera has the mist and rain of the first player's
        const size_t player = view_ ? view_ - 1 : 0;
        const world::Picture& picture = match_ ? match_->picture() : displays_;
        others = effects_.of({picture, player, camera, static_cast<float>(width) / static_cast<float>(height), look_, match_ ? seen_.all() : things_});
        if (match_ ? view_ && !picture.end : !displays_.pointers.empty()) own = display_.arrows(picture, match_ ? match_->setup() : options_.match, player, camera, view, width, height);
    }
    scene_.draw(match_ ? seen_.all() : things_, own, camera, look_, width, height, others);
    if (!match_ && fixedCamera_) {
        display_.draw(displays_, options_.match, 0, camera, view, width, height);
    }
    if (match_ && view_ && !match_->picture().end) display_.draw(match_->picture(), match_->setup(), view_ - 1, camera, {}, width, height);
    if (!options_.picture.empty()) {
        const float line = static_cast<float>(height) / 480;
        flat_.draw(flat_.picture(options_.picture), {(static_cast<float>(width) - 640 * line) / 2, 0, 640 * line, 480 * line}, width, height);
    }
    Text::Style style;
    style.scale = static_cast<float>(height) / 480, style.shadow = true;  // the original's screen has 480 lines
    if (!options_.text.empty()) text_->draw(options_.text, 32 * style.scale, 24 * style.scale, style, width, height);
    if (options_.help) {
        const std::string_view keys = driving() ? kDriveKeys : kKeys;
        style.scale *= 0.6f;
        const float left = 20 * style.scale, high = text_->size(keys)[1] * style.scale;
        text_->draw(title(), left, left, style, width, height);
        text_->draw(keys, left, static_cast<float>(height) - left - high, style, width, height);
    }
    device.End(colour_);
    // A large move is a jump only relative to the previous move (Blend::Match).
    if (std::exchange(afterSkip_, false)) device.PrepareBlend();
}

}  // namespace rerun::view

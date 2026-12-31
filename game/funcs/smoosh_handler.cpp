// What happens around crashes: dents and flat cars, the camera's halt, smoke, sparks and sounds; what is left of a broken thing by what it is made
// of; and a car's driver who flies past the camera. It listens to the events that contacts, damage and weapons raise
#include <array>
#include <bit>
#include <utility>

#include "data/disc.h"
#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/custom_car.h"
#include "funcs/debris.h"
#include "funcs/figure.h"
#include "funcs/flatten.h"
#include "funcs/match_parts.h"
#include "funcs/sprite.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/events.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::Pose;
using physics::V3;
using Sound = world::Ref<world::Object>;

struct SmooshShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float dentBySmack = 0, deepest = 0;              // +3c, +40: handed on to the dent (0x1a3f70), which does not look at them
    float flatFor = 0, dentFor = 0, cameraFor = 0;   // +44, +48, +4c: seconds
    float smoosh = 0, birds = 0, flatten = 0;        // +50, +54, +58: how hard; nothing asks for the birds
    Sound chime;  // PS2 +44
    Sound stunned, reflate, midReflate, misfire, start;                 // +64, +6c, +74, +1c4, +1cc
    std::array<Sound, 3> carOnCar, ballOnWorld;                         // +7c, +b4
    std::array<Sound, 4> carOnWorld;                                    // +94
    Sound ballOnCar, smokeBreaks, rockBreaks, woodBreaks, stoneBreaks;  // +cc, +19c, +1a4, +1ac, +1bc
    Sound steelBreaks;                                                  // +1b4: only the later versions ask for it
    std::string smoke, dirt, orangeRock, greyRock, wood, spark, brownRock, steel, flash, pebble, ghost;
    void load(world::Fields& f) override;
};

void SmooshShared::load(world::Fields& f) {
    f("damage_to_deform_scale", dentBySmack), f("max_deform_dist", deepest);
    f("flatten_duration", flatFor), f("dent_duration", dentFor), f("camera_stun_duration", cameraFor);
    f("damage_needed_to_smoosh", smoosh), f("damage_needed_for_birds", birds), f("damage_needed_to_flatten", flatten);
    if (f.has("chaChingSound")) f("chaChingSound", chime);
    f("stunned_sound", stunned), f("reflate_sound", reflate), f("mid_reflate_sound", midReflate), f("soundMisfire", misfire), f("soundEventStart", start);
    f("car_hit_car_0", carOnCar[0]), f("car_hit_car_1", carOnCar[1]), f("car_hit_car_2", carOnCar[2]);
    f("car_hit_world_0", carOnWorld[0]), f("car_hit_world_1", carOnWorld[1]), f("car_hit_world_2", carOnWorld[2]), f("car_hit_world_3", carOnWorld[3]);
    f("ball_hit_world_0", ballOnWorld[0]), f("ball_hit_world_1", ballOnWorld[1]), f("ball_hit_world_2", ballOnWorld[2]), f("ball_hit_car", ballOnCar);
    f("DestroySoundSmoke", smokeBreaks), f("DestroySoundRock", rockBreaks), f("DestroySoundWood", woodBreaks), f("DestroySoundGraveStone", stoneBreaks), f("DestroySoundSteel", steelBreaks);
    f("pid_greySmoke", smoke), f("pid_dirtPuff", dirt), f("pid_orangeRock0", orangeRock), f("pid_greyRock0", greyRock), f("pid_wood0", wood);
    f("pid_spark0", spark), f("pid_brownRock0", brownRock), f("pid_steel0", steel), f("pid_explode1", flash), f("pid_pebble", pebble), f("pid_ghostFx", ghost);
    // Nothing in the original asks for these
    Sound sound;
    std::string batch;
    world::MessageList birdsOver;
    f("stars_and_birds", birdsOver);
    for (const char* field : {"player_death_0", "player_death_1", "player_death_2", "player_death_3"}) f(field, sound);
    for (const char* field : {"pid_stars", "pid_toonRunner", "pid_explode0", "damage_debris_3", "damage_debris_4", "damage_debris_5",
                             "damage_debris_6", "damage_debris_7", "damage_debris_8", "damage_debris_9"})
        f(field, batch);
}

// ---- The driver who is thrown out: on the way to the camera, through everything at first

// 0x50580: he fades, `left` eighths of a second
void fadeRunner(world::World& world, world::Object* object, int left) {
    auto& runner = static_cast<world::Pack&>(*object);
    if (!runner.active) return;
    if (left < 2) return runner.setDamage(5);
    if (!runner.children.empty()) runner.children.front()->setSignal(1, static_cast<float>(left) * 0.125f);
    world.after(0.125f, {fadeRunner, &runner, left - 1});
}

// 0x507f0: asked once a second, `left` times at most: as soon as there is any car or driver but him he goes. The original looks how far his figure is from
// himself, not from the others
void watchRunner(world::World& world, world::Object* object, int left) {
    auto& runner = static_cast<world::Pack&>(*object);
    if (!runner.active) return;
    if (left < 1) return fadeRunner(world, &runner, 7);
    if (runner.children.empty()) return;
    constexpr uint8_t kCar = 6, kDriver = 10;
    const V3 way = runner.children.front()->root().place().position - runner.root().place().position;
    const bool near = way.z * way.z + way.y * way.y + way.x * way.x <= 2304.0;
    for (const world::Ref<world::Pack>& other : world.active)
        if ((other->kind() == kCar || other->kind() == kDriver) && other != &runner && near) return fadeRunner(world, &runner, 5);
    world.after(1, {watchRunner, &runner, left - 1});
}

void standsInTheWay(world::World&, world::Object* object, int aside) { static_cast<world::Pack&>(*object).standAside(aside == 0); }  // 0x17e580

// 0x50940
void throwDriver(world::Pack& car, const world::Pack* by) {
    world::World& world = car.world;
    const world::Func* custom = car.find("dp_CustomCar");
    if (!custom) return;
    const std::string& batch = static_cast<const CustomCarShared&>(*custom->shared).runner;
    if (batch.empty()) return;
    const world::Camera* camera = by ? world.cameraOf(by) : nullptr;
    if (!camera && !world.onAScreen(car)) return;
    Pose place = car.root().place();
    if (!camera) camera = world::nearestCamera(world, place.position);
    if (Figure* figure = figureOn(car, false)) {  // 0x6afb0
        figure->sayNow();
        figure->say(9, 0.5f, 0);
        figure->say(8, 2);
    }
    const world::Ref<world::Pack> made = world.makeBatch(batch);
    if (!made) return;
    world.after(3, {watchRunner, made, 16});
    physics::Motion speed;
    if (camera) {
        const V3 ahead = axisX(camera->place.turn);
        const f32 aheadY = ahead.y * 3.0;
        double x = ahead.x * 3.0 + camera->lookAt.x, y = aheadY + camera->lookAt.y;
        if (const world::Pack* watched = camera->watched.get()) {
            const V3& moves = watched->root().speed().linear;
            x += moves.x, y += moves.y;
        }
        const f32 toX = x - place.position.x;
        const double toY = y - place.position.y, far = std::sqrt(toX * toX + toY * toY);
        const double part = far > 5.4f ? 5.4f / far : static_cast<double>(0.675f);
        speed.linear.x = toX * part, speed.linear.y = toY * part;
    } else {
        speed.linear.x = aside(world.random) * 6.0, speed.linear.y = aside(world.random) * 6.0;
    }
    speed.linear.z = 8.0;
    speed.angular.x = aside(world.random), speed.angular.y = aside(world.random);
    normalizeFlat(speed.angular);
    speed.angular.x = speed.angular.x * static_cast<double>(3.958407f), speed.angular.y = speed.angular.y * static_cast<double>(3.958407f);
    place.position = {speed.linear.x * 0.125 + place.position.x, speed.linear.y * 0.125 + place.position.y, f32(speed.linear.z * 0.125) + place.position.z};
    made->standAside(true);
    world.after(0.5f, {standsInTheWay, made, 1});
    if (Car* driven = carOf(*made)) driven->takeOver(2, 2, 0x0d);  // 0x4f920
    made->setPlace(place);
    made->setSpeed(speed);
    made->activate();
}

// ---- The events

// The Xbox bank has both waves, but its handler binds a different misfire and has no health cue.
// Use the two non-positional rt_sound settings from the later handler (see SOUND.md).
pita::Object announcement(std::string file, float volume) {
    pita::Object sound;
    sound.info = pita::findClass("rt_sound");
    std::vector<uint8_t> fields;
    for (float value : {volume, 1.0f, 16.0f, 64.0f}) {  // level, pitch, near, far
        const auto bits = std::bit_cast<uint32_t>(value);
        for (int shift = 0; shift < 32; shift += 8) fields.push_back(static_cast<uint8_t>(bits >> shift));
    }
    sound.values.push_back({{}, 0x14, std::move(fields)});
    sound.values.push_back({{}, 0x2c, std::vector<uint8_t>(3)});  // no position or Doppler
    sound.values.push_back({{}, 0x30, std::move(file)});
    return sound;
}

// Construct before any match. Lazy initialization during a step would allocate
// the shared settings in the first match's rewindable memory.
const auto kHealthChime = announcement("chaching", 1);
const auto kAnnouncement = announcement("interfaceminorselectc", 2);

class Smoosh final : public world::EventHandler, public world::MisfireSound {
public:
    using EventHandler::EventHandler;

    void listen() override {  // 0x4f330
        if (world.setup.rules.overdrive()) {
            listenFor(0x1e);
            listenFor(0x28);
        }
        for (const uint32_t event : {0x00, 0x1b, 0x1a, 0x25, 0x27, 0x0e, 0x17, 0x13, 0x04, 0x08, 0x1d, 0x01}) listenFor(event);
    }

    void event(const world::GameEvent& e) override {  // 0x51f60
        const SmooshShared& s = data();
        const Pose& at = e.delivery.place;
        if (world.setup.rules.overdrive() && later(e)) return;
        switch (e.what) {
            case 0x00: return crash(e);
            case 0x01:  // cut by a weapon that only the later versions have (HD 0xaf660; funcs/wound.h)
                sparks(world, s.spark, 8, at, 6);
                return flash(world, s.flash, at, 0.75);  // twice that of 4, as there
            case 0x04:  // it lost some of its life
                puffs(world, s.smoke, 1, at, 1.0);
                if (e.frame->pack->driven) sparks(world, s.spark, 6, at, 6);
                return flash(world, s.flash, at, 0.375);
            case 0x08: {
                const f32 size = sizeOfBreak(*e.frame->pack, 8);
                puffs(world, s.smoke, 2 + whole(size * 0.75), at, size);
                return flash(world, s.flash, at, size * 0.5);
            }
            case 0x0e: return breaks(*e.frame->pack, at);
            case 0x13:  // a car is done for
                if (const uint8_t kind = e.frame->pack->kind(); kind == 6 || kind == 5) throwDriver(*e.frame->pack, e.pack);
                return;
            case 0x17: {
                const f32 size = sizeOfBreak(*e.frame->pack, 8);
                return puffs(world, s.smoke, 2 + whole(size * 0.75), at, size);
            }
            case 0x1a: return play(s.midReflate, at);
            case 0x1b: return play(s.reflate, at);
            case 0x1d: return play(s.start, at);
            case 0x1e:  // HD 0xb0538: a caption lands
            case 0x28:  // HD 0xb0564: a player takes health
                return laterCue(e.what == 0x28, at, 2);  // 0xaf638, applied at 0x2d78d8
            case 0x25: return touches(at);
            case 0x27: {  // Blocked trigger. HD 0xb04b8 uses the same sound as a caption at a lower level.
                const bool later = world.setup.rules.overdrive();
                if (last + (later ? 0.5 : 0.375) >= world.time()) return;
                last = world.time();
                if (later) return laterCue(false, at, 0.25f);
                return play(s.misfire, at);
            }
            default: return;
        }
    }

    void state(world::StateHash& h) const override {
        EventHandler::state(h);
        h.add(last);
    }

private:
    const SmooshShared& data() const { return static_cast<const SmooshShared&>(*shared); }
    void play(const Sound& sound, const Pose& at) {
        if (const auto* one = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&one->data, at.position, {}});
    }

    void laterCue(bool health, const Pose& at, float part) {
        world::Heard cue{nullptr, at.position, {}, true};
        if (pack()->shared->data.layout == pita::Layout::Xbox) {
            cue.sound = health ? &kHealthChime : &kAnnouncement;
        } else {
            const auto* one = dynamic_cast<const world::Resource*>((health ? data().chime : data().misfire).get());
            if (!one) return;
            cue.sound = &one->data;
        }
        cue.part = part;
        world.hear(*this, cue);
    }

    // ---- The later versions' looks of the same events, for the eye only (HD 0xaf660)

    // HD 0xaeaa0: each car has its own chips
    void chips(int count, const world::Pack& of, const Pose& at) {
        const pita::Pack* chip = nullptr;
        std::vector<std::string> own;
        if (const auto* car = dynamic_cast<const world::CarParts*>(of.kind() == 6 ? of.find("dp_CustomCar", false) : nullptr)) car->chips(own);
        if (!own.empty()) chip = world.data().shownBy(own.front());
        world.bursts.chips(world, count, at, chip ? chip : world.data().shownBy("dw_WoodchipFowlMouth"));
    }

    void crackle(int count, const Pose& at) {
        // The Xbox's files have no such spark, but a picture of its own
        if (world.data().laterPictures().pack("dwSpark")) return world.bursts.sparks(world, count, at);
        sparks(world, data().spark, std::clamp(count, 1, 8), at, 6, &world.bursts.dice());
    }

    bool later(const world::GameEvent& e) {
        const Pose& at = e.delivery.place;
        const bool seen = world.onAScreen(at.position, 128);
        auto& bursts = world.bursts;
        switch (e.what) {
            case 0x01:
                if (!seen) return true;
                crackle(8, at);
                if (const world::Pack& car = *e.frame->pack; car.driven) {
                    bursts.loosePanel(car, at);
                    chips(2, car, at);
                    bursts.star(world, at, 2, 0xffd7d7);
                }
                bursts.cut(world, at);
                bursts.flash(world, at.position, 3);
                return true;
            case 0x04:
                if (!seen) return true;
                bursts.puffs(world, 1, at, 1);
                bursts.flash(world, at.position, 1.5);
                return true;
            case 0x08: {
                if (!seen) return true;
                const world::Pack& hit = *e.frame->pack;
                const bool scenery = (hit.kind() == 1 || hit.kind() == 3) && !hit.shared->damageScale && hit.contacts.empty();
                const double strength = hit.driven ? 1 : scenery ? 0.5 : 0.75;
                if (scenery) {
                    bursts.puffs(world, 2, at, 0.75);
                } else {
                    chips(hit.driven ? 2 : 1, hit, at);
                    if (hit.driven) bursts.loosePanel(hit, at);
                    bursts.flash(world, at.position, strength * 1.5);
                }
                bursts.star(world, at, strength * 0.375, 0x00ffff);
                return true;
            }
            case 0x0e:
                if (seen) laterBreaks(*e.frame->pack, at);
                return true;
            case 0x17: {
                const f32 size = sizeOfBreak(*e.frame->pack, 6);
                if (seen) bursts.puffs(world, 3 + whole(size * 0.75), at, size);
                return true;
            }
            default: return false;
        }
    }

    void laterBreaks(const world::Pack& pack, const Pose& at) {
        const SmooshShared& s = data();
        const f32 size = sizeOfBreak(pack, 6);
        const auto shatter = [&](const Sound& sound, const std::string& debris, uint32_t star, double most) {
            play(sound, at);
            world.bursts.shatter(pack.root(), debris.empty() ? nullptr : world.data().shownBy(debris));
            if (most > 0) crackle(whole(size * most), at);
            world.bursts.star(pack, star);
            world.bursts.flash(world, at.position, size * 1.25);
        };
        switch (pack.shared->brittle) {
            case 2: return shatter(s.smokeBreaks, {}, 0x80dcdc, 0);
            case 3: return shatter(s.rockBreaks, s.orangeRock, 0x80ffff, 5);
            case 4: return shatter(s.rockBreaks, s.brownRock, 0xffffff, 5);
            case 5:
            case 13: return shatter(s.woodBreaks, s.wood, 0x00ffff, 0);
            case 6: return shatter(s.rockBreaks, s.greyRock, 0xffc8c8, 6);
            case 7: return shatter(s.steelBreaks, world.bursts.upTo(2) ? "dw_Blueswirl" : "dw_Greenpop", 0xffc8c8, 6);
            case 8:
                shatter(s.stoneBreaks, s.pebble, 0xffffff, 6);
                return haunt(at);
            case 17:
                shatter(s.stoneBreaks, s.pebble, 0x80ffff, 0);
                if (const world::WinController* controller = world::findWinController(world); controller && controller->theme == 2) haunt(at);
                return;
            default: return;
        }
    }

    void crash(const world::GameEvent& e) {
        const SmooshShared& s = data();
        const Pose& at = e.delivery.place;
        if (!e.frame || !e.frame->body || !e.frame->body->active) return;
        world::Pack& hit = *e.frame->pack->rootPack();
        const float smack = world.signal(13);
        if (const int count = std::min(whole(static_cast<double>(smack) * 32.0), 8)) {
            if (world.setup.rules.overdrive()) {
                if (world.onAScreen(at.position, 128)) world.bursts.puffs(world, 4 + world.bursts.upTo(4), at, 1), crackle(count, at);
            } else {
                const int smoke = static_cast<int>(world.random.next() & 1) + 3;
                puffs(world, s.smoke, smoke, at, 1.0);
                sparks(world, s.spark, count, at, 6);
            }
        }
        if (!carOf(hit) || !hit.active || hit.kind() != 6 || smack < s.smoosh || shielded(hit)) return;
        V3 local = pointBack(hit.root().place(), at.position);
        world::Pack* by = e.pack && e.pack->driven ? e.pack : nullptr;
        if (smack < s.flatten) {
            // The original gives it the place as seen from the car, and the dent takes it for one in the world: which side is bent depends on where in the
            // arena it happens
            dent(hit, local, s.dentFor, by, nullptr, 0);
        } else {
            normalize(local);
            flatten(hit, local, s.flatFor, by, nullptr, 0);
        }
        play(s.stunned, at);
        if (world::Camera* camera = world.cameraOf(&hit)) camera->standStillFor(s.cameraFor, 2);
    }

    // Two surfaces: signals 23 and 14 say which. 4 to 7 are cars, 24 is a ball
    void touches(const Pose& at) {
        const SmooshShared& s = data();
        const int own = whole(world.signal(23)), other = whole(world.signal(14));
        const auto isCar = [](int surface) { return surface > 3 && surface < 8; };  // 0x4f2e0
        if (isCar(own)) return play(isCar(other) ? s.carOnCar[world.random.below(3)] : s.carOnWorld[world.random.below(4)], at);
        if (own != 24) return;
        play(isCar(other) ? s.ballOnCar : s.ballOnWorld[world.random.below(3)], at);
    }

    // By what it is made of (l1_pack +48)
    void breaks(const world::Pack& pack, const Pose& at) {
        const SmooshShared& s = data();
        const f32 size = sizeOfBreak(pack, 8);
        struct Kind {
            const Sound& sound;
            double smoke;  // so many more puffs for its size
            const std::string* splinters = nullptr;
            double most = 0, sparks = 0;
        };
        const auto shatter = [&](const Kind& kind) {
            play(kind.sound, at);
            puffs(world, s.smoke, 2 + whole(size * kind.smoke), at, size);
            if (kind.splinters) splinters(world, *kind.splinters, 1 + whole(size * kind.most), at, false);
            if (kind.sparks > 0) sparks(world, s.spark, whole(size * kind.sparks), at, 6);
            flash(world, s.flash, at, size * 1.25);
        };
        uint8_t material = pack.shared->brittle;
        if (material == 0 && pack.kind() == 6) material = 7;
        switch (material) {
            case 2:
                play(s.smokeBreaks, at);
                return puffs(world, s.smoke, 2 + whole(size), at, size);
            case 3: return shatter({s.rockBreaks, 4, &s.orangeRock, 0.5, 5});
            case 4: return shatter({s.rockBreaks, 1.5, &s.brownRock, 1, 5});
            case 5: return shatter({s.woodBreaks, 2, &s.wood, 1, 0});
            case 6: return shatter({s.rockBreaks, 2, &s.greyRock, 1, 6});
            case 7: return shatter({s.rockBreaks, 2, &s.steel, 1, 6});
            case 8:
                shatter({s.stoneBreaks, 2, &s.pebble, 1, 6});
                return haunt(at);
            case 13:
                play(s.woodBreaks, at);
                dust(pack, size * 0.5);
                return flash(world, s.flash, at, size * 1.25);
            case 17:
                shatter({s.stoneBreaks, 2});
                if (const world::WinController* controller = world::findWinController(world); controller && controller->theme == 2) haunt(at);
                return;
            default: return;
        }
    }

    void haunt(const Pose& at) {
        const world::Ref<world::Pack> ghost = world.makeBatch(data().ghost);
        if (!ghost) return;
        ghost->setPlace(at);
        ghost->activate();
    }

    // 0x51020: from the bottom to the top of it, four a metre
    void dust(const world::Pack& pack, f32 fast) {
        f32 low = -0.25, high = 0.25;
        for (const world::Ref<world::Frame>& part : pack.frames) {
            const physics::Box& box = boxOf(*part);
            if (const f32 z = static_cast<double>(box.centre.z) - box.half.z; z < low) low = z;
            if (const f32 z = static_cast<double>(box.half.z) + box.centre.z; high < z) high = z;
        }
        const int count = whole((static_cast<double>(high) - low) * 4.0);
        if (count <= 0) return;
        const world::Ref<world::Pack> made = world.makeBatch(data().dirt);
        if (!made || !made->find("rtf_sprite", false)) return;
        const f32 seconds = static_cast<double>(world.stepLength()) + world.stepLength();
        std::vector<Particle> all;
        double z = low;
        for (int i = 0; i < count; i++, z += 0.25) {
            const double x = aside(world.random) * 4.0 * fast, y = aside(world.random) * 4.0 * fast;
            all.push_back({{x * seconds, y * seconds, z}, {x, y, 0}});
        }
        give(*made, all);
        made->setPlace(pack.root().place());
        made->activate();
    }
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(smoosh_handler, rerun::funcs::SmooshShared, rerun::funcs::Smoosh);
}

// What is left of the arenas' own things when they break: a tube, a glass dome, trees, a gargoyle, sheep, a flying saucer, an alligator. The rest is
// smoosh_handler's
#include <array>
#include <cmath>
#include <span>
#include <utility>

#include "data/disc.h"
#include "funcs/arena.h"
#include "funcs/chance.h"
#include "funcs/debris.h"
#include "world/behaviours.h"
#include "world/events.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::Pose;

struct DamageFxShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    std::array<world::Ref<world::Object>, 14> sounds;  // +3c; nothing asks for the last two
    std::string smoke, spark, rocks, flash;            // +ac to +c4
    std::array<std::string, 7> tube;                   // +cc: four parts, droplets, brains, glass
    std::array<std::string, 3> bubble;                 // +104
    std::array<std::string, 4> needles, chunks, scaryChunks;  // +11c, +13c, +15c
    std::string stump;                                 // +17c
    std::array<std::string, 5> gargoyle;               // +184
    std::array<std::string, 6> sheep;                  // +1ac: two parts of all of them, then a third by the arena
    std::array<std::string, 4> saucer;                 // +1dc
    std::array<std::string, 7> gator;                  // +1fc

    void load(world::Fields& f) override {
        for (size_t i = 0; i < sounds.size(); i++) f("m1_DestroySound" + std::to_string(i), sounds[i]);
        f("m1_GreySmoke", smoke), f("m1_Sparks", spark), f("m1_TinyIttyBittyRocks", rocks), f("m1_Flash", flash);
        const auto all = [&](std::span<std::string> to, std::initializer_list<const char*> fields) {
            for (size_t i = 0; const char* field : fields) f(field, to[i++]);
        };
        all(tube, {"m1_tubeChunkA", "m1_tubeChunkB", "m1_tubeChunkC", "m1_tubeChunkD", "m1_tubeDroplets", "m1_tubeBrains", "m1_tubeGlass"});
        all(bubble, {"m1_bubbleGlass_A", "m1_bubbleGlass_B", "m1_bubbleGlass_C"});
        all(needles, {"m1_treeNeedles_A", "m1_treeNeedles_B", "m1_treeNeedles_C", "m1_treeNeedles_D"});
        all(chunks, {"m1_treeChunk_A", "m1_treeChunk_B", "m1_treeChunk_C", "m1_treeChunk_D"});
        all(scaryChunks, {"m1_scaryTreeChunk_A", "m1_scaryTreeChunk_B", "m1_scaryTreeChunk_C", "m1_scaryTreeChunk_D"});
        f("m1_scaryTreeStump", stump);
        all(gargoyle, {"m1_gargoyle_Arm_R", "m1_gargoyle_Arm_L", "m1_gargoyle_Body", "m1_gargoyle_Head", "m1_gargoyle_Legs"});
        all(sheep, {"m1_SheepChunk_A", "m1_SheepChunk_B", "m1_DSSheepChunk", "m1_JGSheepChunk", "m1_TRSheepChunk", "m1_SPSheepChunk"});
        all(saucer, {"m1_UFOChunk_A", "m1_UFOChunk_B", "m1_UFOChunk_C", "m1_UFOChunk_D"});
        all(gator, {"m1_GatorChunk_Head", "m1_GatorChunk_Body", "m1_GatorChunk_Tail", "m1_GatorChunk_Leg_A", "m1_GatorChunk_Leg_B", "m1_GatorChunk_Leg_C",
                    "m1_GatorChunk_Leg_D"});
    }
};

class DamageFx final : public world::EventHandler {
public:
    using EventHandler::EventHandler;

    void listen() override { listenFor(0x0e); }  // 0xb25f0

    void event(const world::GameEvent& e) override {  // 0xb3950
        const double since = static_cast<double>(world.time()) - last_;
        last_ = world.time();
        lately_ = (1.0 - since / (since + 1.0)) * static_cast<double>(lately_);
        if (e.what != 0x0e) return;
        if (world.setup.rules.overdrive()) return later(e);
        const DamageFxShared& s = data();
        const world::Pack& pack = *e.frame->pack;
        const Pose& at = e.delivery.place;
        const f32 size = sizeOfBreak(pack, 4);
        const auto parts = [&](std::span<const std::string> batches, int count, double height = 0) {
            for (const std::string& batch : batches) splinters(world, batch, count, above(at, height), true);
        };
        switch (pack.shared->brittle) {  // l1_pack +48
            case 9:
                play(0, at), smoke(at, size);
                splinters(world, s.rocks, 10 + whole(size), at, true);
                return end(at, size);
            case 10: {
                play(1, at);
                const Pose high = above(at, 3);
                smoke(high, size);
                constexpr std::array<int, 7> kCounts{1, 1, 1, 1, 32, 4, 28};
                for (size_t i = 0; i < kCounts.size(); i++) splinters(world, s.tube[i], kCounts[i], high, true);
                return end(high, size);
            }
            case 11:
                play(2, at), parts(s.bubble, 8), smoke(at, size);
                return end(at, size);
            case 12: return tree(at, size);
            case 18:
                play(4, at);
                splinters(world, s.stump, 2, at, true);
                for (int i = 0; i < 7; i++) splinters(world, s.scaryChunks[any()], 1, above(at, 4), true);
                smoke(at, size);
                return end(at, size);
            case 19:
                play(5, at);
                for (const size_t i : {1u, 0u, 2u, 3u, 4u}) splinters(world, s.gargoyle[i], 1, above(at, 5), true);
                smoke(at, size);
                return end(at, size);
            case 20: return sheep(6, 2, 1, at, size);
            case 21: return sheep(7, 3, 1, at, size);
            case 22: return sheep(8, 4, 2, at, size);
            case 23: return sheep(9, 5, 1, at, size);
            case 24:
                play(10, at), parts(s.saucer, 3), smoke(at, size);
                return end(at, size);
            case 25:
                play(11, at), parts(s.gator, 1, 1), smoke(at, size);
                return end(at, size);
            default: return;
        }
    }

    void state(world::StateHash& h) const override {
        EventHandler::state(h);
        h.add(lately_), h.add(last_);
    }

private:
    // The later versions' looks of the same ends, for the eye only (HD 0x20490)
    void later(const world::GameEvent& e) {
        const DamageFxShared& s = data();
        const world::Pack& pack = *e.frame->pack;
        const Pose& at = e.delivery.place;
        const f32 size = sizeOfBreak(pack, 4);
        const bool alone = world.setup.viewsOnScreen == 1;
        auto& bursts = world.bursts;
        const auto mesh = [&](const std::string& name) { return world.data().shownBy(name); };
        const auto parts = [&](const std::string& batch, int count, const Pose& from) { bursts.parts(world, count, from, mesh(batch)); };
        const auto all = [&](std::span<const std::string> batches, int count, const Pose& from) {
            for (const std::string& batch : batches) parts(batch, count, from);
        };
        const auto one = [&](std::span<const std::string> batches) -> const std::string& {
            return batches[static_cast<size_t>(bursts.upTo(3))];  // the last one never comes there
        };
        const auto puffs = [&](const Pose& from) { bursts.puffs(world, 2 + whole(size * 2.0), from, size, 0.5); };
        const auto end = [&](const Pose& from, bool star) {
            if (world.data().laterPictures().pack("dwSpark")) bursts.sparks(world, whole(size * 3.0), from);
            else sparks(world, s.spark, whole(size * 3.0), from, 12, &bursts.dice());
            if (star) bursts.star(pack, 0x40ffff);
            else bursts.flash(world, at.position, size * 1.25);
        };
        const auto sheep = [&](size_t sound, size_t third, int count, bool star) {
            play(sound, at);
            parts(s.sheep[0], 1, at), parts(s.sheep[1], 1, at), parts(s.sheep[third], count, at);
            puffs(at), end(at, star);
        };
        switch (pack.shared->brittle) {
            case 9:
                play(0, at);
                bursts.shatter(pack.root(), mesh(s.rocks));
                return end(at, false);
            case 10: {
                play(1, at);
                const Pose high = above(at, 3);
                puffs(high);
                constexpr std::array<int, 7> kCounts{1, 1, 1, 1, 32, 4, 28};
                for (size_t i = 0; i < kCounts.size(); i++) parts(s.tube[i], kCounts[i], high);
                return end(high, false);
            }
            case 11:
                play(2, at), all(s.bubble, 8, at), puffs(at);
                return end(at, false);
            case 12:
                play(3, at);
                if (alone)
                    for (int i = 0; i < 2; i++) parts(one(s.chunks), 1, at);
                bursts.shatter(pack.root(), mesh(s.needles[0]));
                if (alone) return end(at, false);
                return bursts.flash(world, at.position, size * 1.25);
            case 18:
                play(4, at), parts(s.stump, 2, at);
                for (int i = 0; i < 7; i++) parts(one(s.scaryChunks), 1, above(at, 4));
                puffs(at);
                return end(at, false);
            case 19:
                play(5, at), all(s.gargoyle, 1, above(at, 5)), puffs(at);
                return end(at, false);
            case 20: return sheep(6, 2, 1, true);
            case 21: return sheep(7, 3, 1, true);
            case 22: return sheep(8, 4, 2, true);
            case 23: return sheep(9, 5, 1, false);
            case 24:
                play(10, at), all(s.saucer, 3, at), puffs(at);
                return end(at, false);
            case 25:
                play(11, at), all(s.gator, 1, at), puffs(at);
                return end(at, false);
            default: return;
        }
    }

    const DamageFxShared& data() const { return static_cast<const DamageFxShared&>(*shared); }
    static Pose above(const Pose& at, double height) {
        Pose out = at;
        out.position.z = height + out.position.z;
        return out;
    }
    size_t any() { return static_cast<size_t>(whole(std::abs(aside(world.random) * 3.0))); }  // 0 to 3, the ends half as often
    void play(size_t sound, const Pose& at) {
        if (const auto* one = dynamic_cast<const world::Resource*>(data().sounds[sound].get())) world.hear(*this, {&one->data, at.position, {}});
    }
    void smoke(const Pose& at, f32 size) {  // 0xb3490
        for (int count = 2 + whole(size * 2.0); count > 0; count--) {
            const world::Ref<world::Pack> made = world.makeBatch(data().smoke);
            if (!made) continue;
            physics::V3 speed;
            for (int i = 0; i < 2; i++) speed[i] = aside(world.random) * size * 6.0;
            speed.z = world.random.next() * static_cast<double>(size) * 0.000183111057f;
            const f32 y = speed.y * 0.03125, z = speed.z * 0.03125;
            made->setPlace({{speed.x * 0.03125 + at.position.x, y + at.position.y, z + at.position.z}, at.turn});
            made->setSpeed({speed, {}});
            made->activate();
        }
    }
    void end(const Pose& at, f32 size) {
        sparks(world, data().spark, whole(size * 3.0), at, 12);
        flash(world, data().flash, at, size * 1.25);
    }
    void sheep(size_t sound, size_t third, int count, const Pose& at, f32 size) {
        const DamageFxShared& s = data();
        play(sound, at);
        splinters(world, s.sheep[0], 1, at, true), splinters(world, s.sheep[1], 1, at, true), splinters(world, s.sheep[third], count, at, true);
        smoke(at, size);
        end(at, size);
    }
    // The more trees fell lately, the less flies; also with more views on the screen. The original counts cameras; here those of players on other machines
    // do not count
    void tree(const Pose& at, f32 size) {
        const DamageFxShared& s = data();
        const int views = world.setup.viewsOnScreen;
        const double lately = lately_;
        if (lately < 1) play(3, at);
        const int count = 4 - whole(views * lately * 0.5);
        splinters(world, s.needles[0], count, above(at, 5), true), splinters(world, s.needles[2], count, above(at, 5), true);
        if (views == 1 && lately <= 2)
            for (int i = lately < 1 ? 2 : 1; i > 0; i--) splinters(world, s.chunks[any()], 1, at, true);
        if (views <= 2 && lately < 3) smoke(at, size);
        if (views == 1 && lately < 1) sparks(world, s.spark, whole(size * 3.0), at, 12);
        flash(world, s.flash, at, size * 1.25);
        lately_ = lately + 1.0;
    }

    f32 lately_;      // +14: trees, half forgotten after a second
    float last_ = 0;  // +18
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(cf_DamageFx, rerun::funcs::DamageFxShared, rerun::funcs::DamageFx);
}

#pragma once
// What flies apart for a moment where a weapon of the later versions meets somebody (addresses: HD): flames and balls of smoke (0x1b13f0), a glow
// (0x1b10f0) and a star (0x1b0608). For the eye only: nobody meets them, their chances are their own and no hash has them.
#include <array>
#include <vector>

#include "physics/space.h"
#include "pita/pack.h"
#include "world/picture.h"
#include "world/random.h"

namespace rerun::physics {
struct TyrePrint;
}

namespace rerun::world {

class World;
class Pack;
class Frame;

class Bursts {
public:
    // 0x244270: a shock at a place of something that moves at `speed`
    void shock(const World& world, const physics::V3& at, const physics::V3& speed, double strength);
    void fire(const World& world, const physics::Pose& source, const physics::V3& speed, float scale, float width, bool smoke);
    void fuse(const World& world, const physics::Pose& place, const physics::V3& speed, int count);
    void topSpark(const World& world, const physics::Pose& place, const physics::V3& speed);
    void explosion(const World& world, const physics::V3& at, const pita::Pack& ball, const pita::Pack* hdBall, double scale, bool stalk);
    void trail(const World& world, const Frame& source, const pita::Pack& ball, const physics::V3& now, physics::V3& last, double scale);
    // What flies about at crashes, hits and ends (HD 0xaf660, 0x20490). A mesh that the installed edition does not have is left out
    void puffs(const World& world, int count, const physics::Pose& from, double fast, double spin = 0.125);
    void chips(const World& world, int count, const physics::Pose& from, const pita::Pack* mesh);
    void sparks(const World& world, int count, const physics::Pose& from);
    void spark(const World& world, const physics::V3& at, const physics::V3& speed);
    void flash(const World& world, const physics::V3& at, double size);
    void cut(const World& world, const physics::Pose& from);
    void shatter(const Frame& frame, const pita::Pack* debris);
    void parts(const World& world, int count, const physics::Pose& from, const pita::Pack* mesh);
    void loosePanel(const Pack& car, const physics::Pose& from);
    Random& dice() { return random_; }  // for what only the eye sees
    int upTo(int most) { return static_cast<int>(random_.below(static_cast<uint32_t>(most))); }  // for the eye only: 0 to most - 1
    void ice(const World& world, const physics::V3& at, const physics::V3& out, const pita::Pack& shard);  // PS2 0x268650
    void shield(const Frame& frame);
    void wake(const Frame& frame, float surface);  // of a body that goes through water
    void skid(const Pack& car, const Frame& wheel, const physics::TyrePrint& print);
    // PS2 0x230060: a piece of a pack's own mesh, to look at only
    using Sizes = std::array<float, 4>;
    static constexpr Sizes kSmokeSizes{1, 3, 3, 0.625f}, kPieceSizes{1, 1.25f, 1.25f, 0.625f}, kOneSize{1, 1, 1, 1};  // 0x327630, 0x327640
    void debris(const World& world, const pita::Pack& piece, const physics::Pose& at, const physics::Motion& speed, double lasts, const Sizes& sizes = kOneSize);
    void panel(const Frame& car, const pita::Pack& part, const physics::Pose& at);
    physics::V3 dent();
    void star(const Pack& struck, uint32_t colour = 0xffffff);
    void star(const World& world, const physics::Pose& place, double radius, uint32_t colour);
    void show(const World& world, Picture& picture) const;
    void step(const World& world);

private:
    struct Track {
        uint32_t wheel = 0, jumps = 0, touched = 0, seen = 0;
        std::vector<SeenSkid> rows;
        physics::V3 low, high;
        bool visible(const World& world) const;
    };
    std::vector<Track> tracks_;
    size_t nextTrack_ = 0;
    void stepTracks(const World& world);

    struct Piece {
        const pita::Pack* pack;
        uint32_t number;
        uint32_t born;            // World::ticks()
        double lasts;             // seconds
        physics::Pose place;
        physics::Motion speed;
        Sizes sizes;  // its size goes through the first and the last of them, bent towards the other two
        float panelExpiry = 0;       // HD panels use an absolute deadline on the world clock
        uint32_t panelCar = 0;       // the owner of the cloak callback, even in flight
        enum class Smoke { Shared, Original, HD } smoke = Smoke::Shared;
        bool xboxSmokeInHD() const { return smoke == Smoke::HD && pack->layout == pita::Layout::Xbox; }
    };
    void addSmoke(Piece puff, const pita::Pack* hdBall);
    struct Glow {
        uint32_t number;
        uint32_t born;
        physics::V3 at;
        float size;                       // 0: a star
        std::array<physics::V3, 4> ways;  // of the star's points; it has as many on the other side
        uint32_t colour = 0xffffff;
    };

    void flame(const World& world, const pita::Pack* mesh, const physics::V3& at, const physics::V3& speed, double scale);
    std::vector<Piece> pieces_;
    std::vector<Glow> glows_;
    std::vector<SeenShield> shields_;  // and the lines of the water
    Random random_{};
    Random panelRandom_{};  // HD throws must not shift the other effects under Original
    uint32_t made_ = 0;
    std::array<float, 2> pulseStrength_{};  // now and one step ago
};

}  // namespace rerun::world

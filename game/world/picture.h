#pragma once
// What a step leaves for drawing: World::see fills it, and nothing of it leads back into the world. A picture stands
// between two steps: every place is there as it is now and as it was one step before.
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "physics/soft_body.h"

namespace rerun::pita {
struct Object;
struct Pack;
}

namespace rerun::world {

// A row across a tyre strip. The leading edge moves with the car between steps.
struct SeenSkid {
    struct Edge {
        physics::V3 a, b;
        float strength = 0;
    } now, before;
    bool first = false;
};

struct SeenFrame {
    physics::Pose place;   // in the world
    physics::Pose before;  // one step ago; the same as `place` after a jump
    uint32_t bend = 0;     // not 0: it is bent, by Picture::bends[bend - 1]; then `place` only turns its normals
    uint8_t axle = 0;      // of a car's wheels and what is on them: 1 to 3, the axis that they turn about
};

// A bent frame: what is at p in it is at physics::evaluate(form, now, p) in the world. Between two steps it turns with its frame.
struct SeenBend {
    physics::SoftForm form;
    std::vector<physics::V3> now, before;
};

constexpr std::string_view kTeamFlag = "rhTeamFlag";  // A, B: on the cars where there are teams

struct SeenPack {
    // The same number for the same thing as long as the match lasts, never given twice; 0 for the ground, which never moves
    uint32_t identity = 0;
    uint32_t number = 0;  // the same, but the ground's packs have theirs too
    uint32_t jumps = 0;  // goes up when it was put somewhere else: nothing slides there
    const pita::Pack* pack = nullptr;
    uint32_t firstFrame = 0, frames = 0;  // of Picture::frames, in the order of the pack's skeleton
    uint32_t holder = 0;  // identity of what it hangs on
    uint32_t top = 0;     // in Picture::packs: the first of all that hangs together, itself if it hangs on nothing
    int32_t player = -1;  // whose car it is
    uint8_t damage = 0;   // 0 whole to 5 destroyed
    std::array<float, 4> signals{};  // 1 to 4: films, fading and colours go by them
    float life = 1;       // signal 5
    bool hidden = false;    // it or what it hangs on: nothing of it is drawn
    uint32_t cloakedFor = 0;  // identity of a car: only the view that follows it shows this, and half
    uint32_t picture = 0;   // of a part with a series of textures: which weapon a shelf shows; of a flag on a car: which team's
    bool onScreen = false;  // kind 7: places are in the picture, not in the world
};

struct SeenCamera {
    physics::Pose place, before;
    uint32_t jumps = 0;
    physics::V3 lookAt, speed;  // for the ears: the car's speed as long as it looks at one (0x186f70)
    uint32_t watched = 0;       // identity of what it follows
};

// What the displays of the match tell, besides the setup's rules. A list stays empty as long as the function that keeps it is
// not here: then its display shows nothing, as in the original without it.
struct SeenCar {
    uint32_t identity = 0;
    float roof = 0;  // height of the top of the root picture box above the origin
    const pita::Pack* pack = nullptr;
    physics::V3 place;        // also while it is destroyed
    bool active = false;
    uint8_t damage = 0;
    uint32_t damagedBy = 0;   // identity of the car that did it (0x2874b8)
    uint8_t flags = 0;        // rh_flagHandler, vtable +2c: 0 to 4
    bool recentlyHit = false;  // Overdrive radar, for three seconds after a player hit this car
    float sinceHit = 3;        // seconds, as long as that is so
    float life = 1;
    int turbos = 0;
};
struct SeenScore {
    uint32_t car = 0;
    int32_t score = 0;        // smacks or gates; Overdrive: smacks, laps, points for flags
    int32_t gates = 0;        // Overdrive's race: all it has gone through
    uint8_t team = 0;         // from 1, where there are teams
    bool racer = false;       // Team Gate Relay: its gates count
};
// rh_weaponHud 0x76d00: of the weapons in slots 3 and 4 the one with the least left; one that does not run out only without another
struct SeenWeapon {
    const pita::Pack* pack = nullptr;     // null: none
    const pita::Object* weapon = nullptr; // its l1_rtf_weapon, in `pack`
    float left = -1;                      // 0 to 1, below 0: does not run out
    const pita::Object *personal = nullptr, *pickup = nullptr;  // pictures for the two triggers, slots 2 and 3
};

// rh_hudPointer: the arrow to where a player has to go
struct SeenPointer {
    uint32_t player = 0;
    const pita::Pack* arrow = nullptr;
    physics::V3 goal;      // in the world
    uint32_t what = 0;     // the gate's number: when it changes, the arrow swells
};
// A line in the air behind something fast (dwSpeedLiner)
struct SeenSpeedLine {
    uint32_t pack = 0, number = 0;    // identity of its pack, and which of its lines
    physics::V3 at;                   // where its point is
    std::array<physics::V3, 3> way;   // of the point: at this step and the two before
    physics::V3 out;                  // 1/16 outwards from the surface
    uint8_t steps = 0;                // that it still has: 8 to 1
};

// dwRain. The drops go by the ticks and stand still in the world (view/effects); here is what a step finds out for them
struct SeenRain {
    const pita::Object* texture = nullptr;
    struct View {
        float level = 0;         // height at which they end
        bool splashes = false;   // one place on the ground at a time, near the camera
        physics::V3 splash;
        uint32_t number = 0;     // of the splash: another one is somewhere else
        float since = 0;         // seconds
    };
    std::vector<View> views;     // by the player's number
};
// dwGroundFog: four rings of mist around the camera
struct SeenFog {
    const pita::Object* texture = nullptr;
    struct View {
        float bottom = 0, top = 0;
        float ground = 0;        // where they go to
        std::array<std::array<float, 2>, 2> centres{};  // on the ground: the ones left behind, of 38 and 44 m
        std::array<bool, 2> other{};
    };
    std::vector<View> views;     // none with two or more on one screen
};
// A rope or bar between two places, as thick as `width` (rtf_rod, 0x12edd0)
struct SeenRod {
    std::array<physics::V3, 2> now, before;
    uint32_t colour = 0;  // as the file has it
    float width = 0;
};

// The wind of a tornado (dp_tornado 0x93d30), by the clock and as its body is bent: eight bands, for k = 0, 1/8 .. 7/8 each with 16 corners, i = 0 .. 15,
// in turn at its low and its high edge. All in the frame, taken through softPoint():
//   edge e: x = (k + sin((3 - 1.5 k) time) * 0.046875) * 80 + 20 e, y = 2.5 sin(6351.5 k), z = 2.5 cos(6351.5 k)
//   P = softPoint(x, y, z), Y = softPoint(x, y + r, z) - P, Z = softPoint(x, y, z + r) - P, the corner P + Y sin(a) + Z cos(a)
//   r = 6 (1 - t)^2 + 10 t (1 - t) + 24 t^2 with t = k + e / 4
//   a = 2 pi fraction((0.875 k - 1) time) + 0.44879895 i; texture: the same fraction - i / 14, and 0 or 2 at the edges
struct SeenWhirl {
    uint32_t pack = 0;
    uint16_t frame = 0;   // the one that is bent
    const pita::Object* texture = nullptr;
    float time = 0;
};

// A ghost that flies before a camera and thins out there (dwGhostFx 0x5d090): not its pack's mesh but a strip along it
struct SeenGhost {
    uint32_t pack = 0;
    uint16_t frame = 0;
    const pita::Mesh* path = nullptr;  // two corners by two they are its left and right side, from the end to the beginning
    const pita::Object* texture = nullptr;
    std::vector<uint32_t> cameras;     // that saw where it began: only those see it. By their number in Picture::cameras
    float before = 1, life = 1;
};

// A ring that flies through the air and gets wider (dp_weaponShrinkRay)
struct SeenRing {
    uint32_t pack = 0, number = 0;  // identity of its pack, and which of its rings
    const pita::Object* texture = nullptr;
    physics::V3 at, speed;
    float since = 0;  // when it began, seconds
    float part = 0;   // of its life
};

// The beam of a saucer (jh_Ufo 0xbe0c0): rings that go down it, or up when it takes something
struct SeenBeam {
    uint32_t maker = 0;  // number of the function
    const pita::Object* texture = nullptr;
    physics::V3 at, up;  // of the saucer; 1 upwards in the world
    struct Ring {
        float since = 0;  // when it began, seconds
        float part = 0;   // of its way down
    };
    std::vector<Ring> rings;  // the oldest first
};

// The flash of a freeze ray (dp_weaponFreezeRay): always another one, by its pack and the step
// The later cars leave these in the air at the place of takeoff.
struct SeenStunt {
    uint32_t born, seed;
    physics::Pose place;
    bool boost;
};

// A line through three points that drifts and fades: around a car with a shield, and beside what goes through water (PS2 0x22eab0, HD 0x1b0e08)
struct SeenShield {
    uint32_t born;
    std::array<physics::V3, 3> points;
    physics::V3 speed, pull;
    float seconds = 0.5f;
    bool white = false;  // of the water: a plain line and no light
};

struct SeenFlash {
    uint32_t pack = 0;  // identity of the weapon
    const pita::Object* texture = nullptr;
    physics::V3 from, before;  // where it begins, now and one step ago
    struct Meeting {
        physics::V3 at, normal;  // no normal: it ends in the air
    };
    std::vector<Meeting> meets;
};

// Lightning (HD 0x177220, 0x1895b0): from `from` to the first end, from there to the next one and so on, each in `pieces` edges of which all but the ends
// tremble by the clock
struct SeenBolts {
    const pita::Object* texture = nullptr;
    physics::V3 from, before;     // where it begins, now and one step ago
    std::vector<physics::V3> ends;
    physics::Q4 turn;             // along whose axes it trembles
    physics::V3 far;              // and how far
    int32_t pieces = 0;
    float width = 0;              // half
    float quick = 0;              // how quickly
    float seen = 0;               // from no farther away than this
    bool loose = false;           // its last end hangs in the air and trembles too
};

// White light at a place, added to the picture (world/bursts.h)
struct SeenGlow {
    uint32_t number = 0;
    physics::V3 at;
    float size = 0;
    float bright = 1;
    std::optional<std::array<physics::V3, 4>> ways;  // a star with points there and on the other side; else a round spot that faces the eye
    uint32_t colour = 0xffffff;
};

// What a vacuum draws in (dp_weaponVacuum): lines that fly to its mouth
struct SeenSuction {
    uint32_t pack = 0;  // identity of the weapon
    struct Mouth {
        physics::V3 at, ahead, across;  // the last two of length 1
    };
    Mouth now, before;
};

// What a chainsaw's blade throws off (dw_weaponBat): lines beside it that move away
struct SeenSaw {
    uint32_t pack = 0;  // identity of the weapon
    struct Blade {
        physics::V3 at, way;  // of its tip; from its other end to there
    };
    Blade now, before;
};

// Something on fire (dp_cinder, 0x90f30): a texture over all its meshes in place of their own, by where a plane goes through it. In the
// world, with N the normal, C the middle and W = way: the first coordinate is N.p - N.C - W + 0.5, as ash -(N.p - N.C - W) + 0.5. The second is
// D.v, v the vertex as its mesh has it and D = (y + z, z + x, x + y) of the normal in the pack, turned with the pack
struct SeenBurn {
    uint32_t pack = 0;  // SeenPack::number of what burns: all its meshes, what hangs on it does not (0x11b9f0)
    const pita::Object* texture = nullptr;
    physics::V3 middle, normal;  // in the pack
    float before = 0, way = 0;   // of the plane from the middle
    bool ash = false;            // then with the alpha test of 0x8fb30, and flags 8 and 10 of the mesh
};

// Lines over the head of a driver who is angry (dw_toon_controller_1, 0x68ce0)
struct SeenFume {
    uint32_t pack = 0;  // of the driver
    uint32_t until = 0; // which of its fumes
    physics::V3 place;  // of the driver: not drawn from 128 m on
    physics::V3 head;
    float left = 0;     // seconds, of 0.375
};
// The tour uses one camera. Overdrive restores the other views before releasing the cars.
struct SeenOpening {
    bool runs = false;
    bool speaks = false;                 // there is something to read
    const pita::Pack* driver = nullptr;  // whose name it is; null: the greeting
    bool touring = false;
    uint8_t countdown = 0;  // 1..4 for 3, 2, 1, Go!
    float since = 0;        // world time of the latest line
    bool each = false;      // every camera is on a way of its own, and `drivers` has whom it looks at, by the player's number
    std::vector<const pita::Pack*> drivers;
    std::vector<uint8_t> teams;  // ours: with teams it is these whose name it is, by the player's number
    enum class Preview : uint8_t { None, Flags, Race, Take, Return, TeamRace, TeamSmacks, Coins } preview = Preview::None;
};
// The last ones of a match whose time is over
struct SeenLast {
    uint32_t since = 0;         // steps
    size_t left = 0;            // cars that are still in the match
    std::vector<uint8_t> out;   // by the players: whoever looks on
};
// Wreck, points or hint for the camera that follows this car (0x195d40).
struct SeenWreck {
    uint32_t car = 0;  // identity
    const pita::Object *face = nullptr, *weapon = nullptr;
    int32_t points = 0;    // not 0: no wreck, but flags brought in for so many points
    float since = 0;       // the world's time
    uint16_t hint = 0;
};
// A picture that looks at the camera, or the particles of one (rtf_sprite, 0x113300); drawing takes the rest from `sprite` and from its pack's signals
struct SeenSprite {
    uint32_t pack = 0;    // its number
    uint16_t frame = 0;   // of it: places and speeds are along the axes of this frame, seen from it
    const pita::Object* sprite = nullptr;  // the l1_rtf_sprite
    uint32_t filled = 0;  // how often it was given particles: those before have nothing to do with these
    struct Particle {
        physics::V3 now, before, speed;
    };
    std::vector<Particle> particles;
};

// A ball of fire or smoke: a pack that is not in the world, drawn by a function itself, as often as it likes (dwFireBallHack 0x5f5f0,
// dwSmokeExplode 0x4edb0, dwSmokeTrail 0x5a570)
struct SeenBall {
    static constexpr uint32_t kTemporary = 0xffffffff;  // maker for pieces from Bursts
    uint32_t pack = 0;      // number of the function's own pack: where that is not seen, none of these is, unless `end` says when
    uint32_t maker = 0;     // number of the function
    uint32_t number = 0;    // which of its balls
    uint32_t life = 0;      // changes when the ball begins again somewhere else
    const pita::Pack* ball = nullptr;
    physics::Pose place;
    float size = 1;
    float film = 0;         // signal 1 of the ball
    std::optional<float> fifteen;  // signal 15 of the world while it is drawn
    const pita::Object* fire = nullptr;  // the function whose texture (+34) lights it in place of the arena's light; that shines away from the eye, level
    physics::V3 middle;     // of all balls: the way from the eye to it
    bool outlined = false;
    float outlinedWithin = 0;  // an additional limit on the pack's outline distance, 0 for none
    float nearest = 0;      // not drawn when the eye is nearer than this
    float end = 0;          // drawn while `middle` is nearer than this, whatever becomes of the function's pack
    struct Stretch {        // each place p of the mesh goes to p + by (by p); its normals only turn
        physics::V3 by;     // along the ball's own axes
        physics::V3 placeBefore;  // one step before, as the size
        float sizeBefore = 1;
    };
    std::optional<Stretch> stretch;
    uint32_t bend = 0;      // not 0: its first frame is bent, by Picture::bends[bend - 1], as SeenFrame's
    physics::Q4 turnBefore;  // with `bend`: how `place` was turned one step before
    std::optional<bool> hdLighting;  // set for an effect specific to one display setting
    float outlineRange = 0;  // unscaled range for the local box test, 0 uses the installed pack
};

// A pack that each view sees turned towards its own eye, rolled around that way (jh_ExplosionFx 0xde660)
struct SeenFacing {
    uint32_t pack = 0;  // its number
    physics::f32 roll;
    physics::V3 middle;
    float forward = 0;  // so far before the middle; 0: where the pack is
};

// What plays (world/beat.h). The name can come from a rewindable level instance.
struct SeenMusic {
    std::string name;
    uint32_t since = 0;  // the step in which it began
    float loudness = 1;  // of the scene
};

// When the match stands still: the winner's scene (0x75000), over the whole screen. What it shows of itself is the shell's (shell/winner.h)
struct SeenEnd {
    struct Row {
        const pita::Pack* car = nullptr;
        int32_t score = 0;
        int32_t player = -1;
        uint8_t team = 0;
        std::optional<size_t> standing = {};  // its number in MatchResult::standings
    };
    SeenCamera camera;
    uint32_t steps = 0;      // since then
    Row winner;              // whom the camera goes round
    std::vector<Row> table;  // the best first; in a flag match by their number, and those on the road only.
                             // Teams stand together, the one that has won first, and each its best first
    struct Weapon {
        std::string picture;
        int32_t points = 0;
    };
    bool later = false;           // by the Overdrive rules
    std::vector<Weapon> weapons;  // Overdrive's Smack Attack: what has brought in the most, seven of them
    int32_t voice = -1;      // of the first in the table, as in Spoken; -1: its driver is not in it
    std::vector<const pita::Pack*> cars;  // all of the match, by their number in its standings
};

struct Picture {
    uint32_t step = 0;
    uint32_t ticks = 0;                // since the match began, four in a step
    std::array<float, 28> signals{};  // 12 to 39 of the world
    std::optional<std::array<float, 3>> surroundings;  // light from everywhere, red, green, blue, in place of the arena's own (jh_LevelFlasher)
    std::vector<SeenPack> packs;  // in the world's order; what hangs on others comes after them
    std::vector<std::shared_ptr<const pita::Pack>> made;  // of these the ones whose shape the match made: they live as long as a picture shows them
    std::vector<std::shared_ptr<const pita::Object>> textures;  // instance textures copied out of rewindable memory
    std::vector<SeenFrame> frames;
    std::vector<SeenBend> bends;
    // Those of the step before, for their memory only: a copy of the picture has nothing of them. Whoever shows a bend takes it from here
    struct Spares : std::vector<SeenBend> {
        Spares() = default;
        Spares(const Spares&) : std::vector<SeenBend>() {}
        Spares(Spares&&) = default;
        Spares& operator=(const Spares&) { return *this; }
        Spares& operator=(Spares&&) = default;
    } spareBends;
    SeenBend& addBend();
    std::vector<SeenCamera> cameras;  // by the player's number
    std::vector<SeenCar> cars;
    std::vector<uint32_t> playerCars;  // identities
    std::vector<SeenWeapon> weapons;   // by the player's number, empty as long as there are no weapons
    std::vector<SeenScore> ranking;    // the best first, as rh_fragController (+14) and race_rookie (+20) keep it
    std::vector<uint8_t> coins;        // 52 Pickup: what each of `flags` is worth
    std::optional<int> left;           // where a match has a time (MatchTime): so many steps of it; 0: the first ones are equal, the next point decides
    std::optional<SeenLast> last;      // the time is over and nobody comes back (MatchTime::sudden)
    std::vector<physics::V3> flags;    // that lie in the arena (rh_flagSpawnController +1c), at the height of their packs' middle (+28)
    // What the player's picture is about: their own car, or whose they look at when they are out
    uint32_t carFor(size_t player) const { return last && player < last->out.size() && last->out[player] && player < cameras.size() ? cameras[player].watched : playerCars[player]; }
    bool decided = false;              // somebody has won: +18 and +25 of these
    std::vector<SeenRain> rain;
    std::vector<SeenFog> fog;
    std::vector<SeenPointer> pointers;
    std::vector<SeenSpeedLine> speedLines;
    std::vector<SeenRing> rings;
    std::vector<SeenWhirl> whirls;
    std::vector<SeenGhost> ghosts;
    std::vector<SeenStunt> stunts;
    std::vector<SeenShield> shields;
    std::vector<SeenSkid> skids;
    std::vector<SeenFlash> flashes;
    std::vector<SeenBeam> beams;
    std::vector<SeenBolts> bolts;
    std::vector<SeenGlow> glows;
    std::vector<SeenSuction> suctions;
    std::vector<SeenSaw> saws;
    std::vector<SeenBurn> burns;
    std::vector<SeenRod> rods;
    std::vector<SeenFume> fumes;
    std::vector<SeenSprite> sprites;
    std::vector<SeenBall> balls;
    std::vector<SeenFacing> facing;
    std::array<float, 2> pulseStrength{};  // four-step pulse, now and one step ago
    float beatStrength = 0;            // for the Overdrive meters
    float beat = 0;                    // of the music (0x2cb330)
    SeenMusic music;
    SeenOpening opening;
    std::vector<SeenWreck> wrecks;     // the newest last
    std::optional<SeenEnd> end;

    // Whose camera shows the way round the cars to whoever sits at `player`. Of many cars every player has a way of their own; otherwise there is
    // only the first camera, and whoever only looks on has that one, too
    size_t touringCamera(size_t player) const { return opening.each && player < cameras.size() ? player : 0; }

    void stand();  // nothing moves from now on: what was one step before is as it is now
    std::span<const SeenFrame> framesOf(const SeenPack& pack) const { return std::span(frames).subspan(pack.firstFrame, pack.frames); }
};

}  // namespace rerun::world

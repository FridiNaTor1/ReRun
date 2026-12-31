#pragma once
// The head-up display of a match (rh_raceHud 0x79840, rh_flagHud 0x7f2b0, rh_weaponHud 0x76d00): score and place, the way to
// the other cars, the weapon. Its places and pictures come from the arena's own pack for the screen.
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "data/disc.h"
#include "data/texts.h"
#include "match/match.h"
#include "view/camera.h"
#include "view/flat.h"
#include "view/scene.h"
#include "view/text.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::view {

// What the score display tells of one player
struct Standing {
    int score = 0, place = 0;  // place 0: the first
    int gates = 0;             // Overdrive's race: its score is the lap
};
Standing standingOf(const world::Picture& picture, uint32_t car);

// How far a line of the opening has fallen (0 to 1) and how high it is meanwhile, `age` seconds after it came (HD 0x24f000)
struct Drop {
    float down, high;
};
Drop drop(float age);

// The current line in a 640 by 480 view, with the width and height multipliers of its letters.
struct OpeningLine {
    std::string text;
    float top = 0, wide = 1, high = 1;
};
OpeningLine openingLine(const world::SeenOpening& opening, float time, const Texts& texts, size_t player = 0);

// Overdrive race radar. Project the top of a car or find the edge in its direction.
std::array<float, 2> raceMark(const Camera& camera, const Vec3& position, float height, float width, float down, Box edges);

// The score in the upper left can cover a radar mark. Keep the bearing from the middle of the view.
struct ScoreCorner {
    float right = 0, bottom = 0;
    void clear(float& x, float& y, float middleX, float middleY, float radius) const;
};

// Space occupied by the display, in fractions of this player's view.
struct HudBounds {
    float scoreRight = 0, scoreBottom = 0, metersTop = 1;
};

// PS2 0x1fb800. A mark in the camera frustum stays above its car. Outside, it goes to the edge.
struct RadarMark {
    float x, y, alpha;  // in view coordinates, with the origin at the centre
    bool inside;
};
// Overdrive: the life of a car over its roof, for three seconds after a player hit it (PS2 0x1fa840, 0x1f9e70). So wide and high at that
// depth, in places of the screen, and how white its ground flashes
struct RivalBar {
    float width, height, flash;
};
RivalBar rivalBar(float depth, float sinceHit);

RadarMark radarMark(const Camera& camera, Vec3 place, float width, float height, size_t views, bool flag);

// The score display's sounds (0x79dfd, 0x7a01f). The original makes them as it draws; here with the steps, so that no other
// frame rate changes them
class DisplaySounds {
public:
    void start() { last_.clear(); }  // a new match
    // After every step; `players` are those with a view of their own, and each of them hears their own
    std::vector<world::Heard> step(const world::Picture& picture, const match::MatchSetup& setup, const std::vector<size_t>& players);

private:
    std::map<size_t, Standing> last_;  // by the player
};

class Display {
public:
    Display(const Disc& disc, Flat& flat);
    void language(std::string_view tag) { texts_.select(tag); }

    void use(const LevelData& data);  // a new match: its pictures, and nothing of the last one's numbers
    struct Look {
        Box touchArea{};     // empty with no touch controls
        bool scores = true;  // `drawScore`
        bool radar = true;   // `drawRadar`: the heads at the edges; the leader's big head without it
        bool halts = false;  // the match stands still: nothing but the score
        size_t views = 1;    // on the screen; with more of them the displays are smaller
        bool beside = false;  // two views beside each other: as high as the screen
        bool left = false, top = false;  // the view does not begin at the screen's left or top edge
        float bigger = 1;    // than the original's
        float aspect = 0;    // everything stays inside of this shape, in the middle of the view; 0: it goes to the edges
    };
    // One player's, over the whole target
    HudBounds draw(const world::Picture& picture, const match::MatchSetup& setup, size_t player, const Camera& camera, const Look& look, int width, int height);

    // What lies over all views together when there are more than one, over the whole screen (0x78f60, 0x79130): the girders between them,
    // the picture in the quarter that nobody has, and with three and more the leader's head in the middle
    void drawBetween(const world::Picture& picture, const match::MatchSetup& setup, size_t views, std::optional<size_t> emptyQuarter, int width, int height);

    // Its things of the world: rh_hudPointer (0x7c760), the arrow to where the player has to go
    std::vector<Posed> arrows(const world::Picture& picture, const match::MatchSetup& setup, size_t player, const Camera& camera, const Look& look, int width, int height);

private:
    // The original's screen has 640 x 480 places. A wider picture has more of them to the sides, at the same size
    struct Screen {
        int width = 0, height = 0;   // of the target
        float unit = 1;              // pixels for each place
        float across = 640, down = 480;
        float edge = 0;  // where the display begins at both sides, without margins
        float shift[2]{}, scale[2]{};  // 0x121c40: the pack's places keep away from the edges
        float size = 1;        // of the marks and the weapon (0x2bc330)
        float scoreSize = 1;   // `local_94` of 0x79840

        float x(float place) const { return place * scale[0] + shift[0]; }
        float y(float place) const { return place * scale[1] + shift[1]; }
    };
    // 0x79580: a number that has just changed is bigger for half a second
    struct Pulse {
        int value = 0;
        float strength = 0, since = 0;
        float take(int now, float time, float from, float to, float low, float high);
    };
    // 0x7c760: at another goal the arrow is bigger for 0.375 s
    struct Aim {
        uint32_t what = 0;
        float until = 0;
    };
    struct Numbers {
        Pulse score, place;
    };
    struct Sprite {
        float x = 0, y = 0;          // the middle
        float halfWidth = 0, halfHeight = 0;
        float turn = 0;              // against the clock
        uint32_t colour = 0xffffffff;
        Box part{0, 0, 1, 1};
        uint64_t key = 0;            // moves between two steps
        bool repeat = false;         // `part` goes past the picture
    };
    static Screen screenOf(const Look& look, int width, int height);
    void sprite(const Screen& screen, const pita::Object* texture, const Sprite& sprite);
    void sprite(const Screen& screen, const Picture* picture, const Sprite& sprite);
    void box(const Screen& screen, const pita::Object* texture, float left, float top, float right, float bottom, uint32_t colour = 0xffffffff, const Box& part = {0, 0, 1, 1});
    void number(const Screen& screen, const std::string& line, float x, float y, float size, uint32_t colour, uint64_t key = 0, float room = 0);

    struct Of;  // what all parts need
    void drawOpening(const world::Picture& picture, const match::MatchSetup& setup, size_t player, int width, int height);
    void drawMeters(Of& of);
    void drawScore(Of& of, const pita::Pack& pack, const pita::Object& values);
    void drawTeams(Of& of, float left, float top);
    void drawRivalBar(const Of& of, const world::SeenCar& car, const Vec3& place);
    void drawRadar(const Of& of, const pita::Pack& pack, const pita::Object& values);
    void drawTime(const Of& of);
    float heightOf(const pita::Pack& car);
    void drawWeapon(Of& of, const pita::Pack& pack, const pita::Object& values);
    void drawWreck(Of& of, uint32_t car);
    void drawPoints(Of& of, const world::SeenWreck& wreck);
    float drawHead(const Screen& screen, const pita::Pack& pack, const pita::Object& values, const world::SeenCar& car, float x, float y, bool later);

    Flat& flat_;
    Text text_, big_;
    Texts texts_;
    const LevelData* data_ = nullptr;
    std::map<size_t, Numbers> numbers_;  // by the player
    std::map<size_t, Aim> aims_;
    std::map<const pita::Pack*, float> heights_;  // top of the root frame at rest
    // 0x7f2b0 +14: where a car stood on the player's own when the player damaged it
    std::map<std::pair<size_t, uint32_t>, Vec3> hits_;
    // By the car: which points are told of, and when they came
    struct Told {
        float since = 0, came = 0;
    };
    std::map<uint32_t, Told> told_;
};

}  // namespace rerun::view

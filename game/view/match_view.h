#pragma once
// The picture of a running match for those who sit at this machine: one view for each, the screen divided as the original does it
// (0x10f5d0). Fewer shadows and shorter distances with more views (0x115c50, 0x2a340c) were for the console's speed and are not here.
#include <cstdint>
#include <span>
#include <vector>

#include "data/disc.h"
#include "match/match.h"
#include "render/gpu.h"
#include "view/display.h"
#include "view/drawing.h"
#include "view/effects.h"
#include "view/scene.h"
#include "view/things.h"

namespace rerun::view {


// What a level says about its light and its background
struct Surroundings {
    Scene::Look look;
    uint32_t background = 0;  // RGBA8 from the lowest byte; no shadow falls on it: alpha 0
    float farthest = 0;
};
Surroundings surroundingsOf(const LevelData& level);
// 0x1859c0: a level drawn in Plastic has no light from everywhere, unless something in the match gives one
Vec3 surroundingsIn(Drawing drawing, const Vec3& ofLevel, bool hdLighting, const world::Picture* picture = nullptr);
uint32_t backgroundIn(Drawing drawing, uint32_t ofLevel, bool hdLighting);

// 0x1966e0: how much of the picture a demonstration still shows when so many seconds are left. It closes from above and below, then the
// line that is left gets shorter
struct Shown {
    float wide = 1, high = 1;
};
Shown demonstrationPart(float left);
// Whose view is where, in parts of the whole picture (0x10ebd0, 0x10ed00, 0x10ee00). With three the places go by the players' pads, and the one
// that is left has a picture of its own. Two are above each other, on a wide screen under the later rules beside each other
struct Share {
    float left = 0, top = 0, width = 1, height = 1;
};
Share shareOf(size_t seat, const std::vector<match::Seat>& seats, bool beside);
bool besideEachOther(size_t seats, const match::Rules& rules, bool wanted, float width, float height);  // HD 0x1c9538
// The zoom for so many per cent of the angle that it shows at 4:3
float widened(float focal, int percent);

class MatchView {
public:
    MatchView(const Disc& disc, Flat& flat);
    ~MatchView();
    MatchView(const MatchView&) = delete;
    MatchView& operator=(const MatchView&) = delete;

    void speak(std::string_view language) { display_.language(language); }  // of the words in the match
    // `level` stays as it is until the next one
    void start(const LevelData& level, const match::MatchSetup& setup, std::vector<match::Seat> seats);
    void sit(std::vector<match::Seat> seats) { seats_ = std::move(seats); }  // others look on from now on
    void step(const world::Picture& picture);  // the state after a step; the picture stays as it is until the next one

    struct Look {
        bool halts = false;  // timescale 0: the displays keep only the score (0x76d00, 0x7c760, 0x7f2b0)
        int samples = 1;     // of a pixel
        Drawing drawing = Drawing::Cartoon;
        int viewAngle = 100;     // per cent of the original's
        float worldScale = 1;    // the world gets so many pixels for each of the screen's, in one row; the displays always as many as there are
        gpu::Handle colour = 0, depth = 0;  // the target that is drawn on; needed when worldScale is not 1
        float scoreSize = 1, scoreAspect = 0;  // Display::Look
        Box touchArea{};          // space between the driving controls
        std::vector<bool> radar;  // by the seat; missing: on
        bool hdLighting = false;
        bool beside = true;       // two players on a wide screen
        bool displays = true;
        float left = 1;           // seconds, of a demonstration: at its end the picture goes out like an old television's
    };
    // Between Begin and End of a frame, into this part of the target
    void draw(const gpu::Rect& screen, const Look& look, std::span<HudBounds> hud = {});

private:
    void drawWorld(const Camera& camera, size_t player, const std::vector<Posed>& arrows, const gpu::Rect& rect, const Look& look, float pixel, Scene::FrameRows shared, gpu::Draw& skids);
    struct View {
        gpu::Rect rect;  // on the target
        Camera camera;
        size_t player = 0;
        Display::Look display;
        size_t seat = 0;
    };
    std::vector<View> views(const gpu::Rect& screen, const Look& look) const;
    // On a target of its own, that then goes onto the screen
    struct World {
        gpu::Handle colour = 0, depth = 0;
        int width = 0, height = 0;
    };
    void sizeWorld(int width, int height);

    Scene scene_;
    Display display_;
    Effects effects_;
    Flat& flat_;
    World world_;
    Things things_;
    Surroundings around_;
    Vec3 ownSurroundings_{};  // light from everywhere, when nothing flashes
    match::MatchSetup setup_;
    std::vector<match::Seat> seats_;
    const world::Picture* picture_ = nullptr;
};

}  // namespace rerun::view

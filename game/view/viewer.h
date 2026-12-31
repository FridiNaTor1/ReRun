#pragma once
// Shows a match that runs in an arena, a recording of one, or one thing from the disc. The world takes steps of 1/30 s,
// pictures at any rate stand between the last two of them. A free camera is always there beside the players' own.
#include <deque>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "data/disc.h"
#include "play/running_match.h"
#include "view/display.h"
#include "view/effects.h"
#include "view/scene.h"
#include "view/text.h"
#include "view/things.h"

namespace rerun::view {

struct ViewerOptions {
    std::string language = "en";
    match::MatchSetup match;  // its level: dw_DS1_Arena
    std::vector<std::string> drivers;  // cars of players who come to `match`, as the disc's list names them
    std::string replay;  // in place of `match`: a recording of one
    std::string record;  // where the first match is kept
    int width = 640, height = 480;  // target of the frame just before a skip
    uint32_t skip = 0;   // so many steps are over before the first picture
    size_t view = 0;     // 0 the free camera, else that of player 1, 2 ...
    std::string pack;   // in place of a match: one pack of the level, at the middle of the world
    std::string state;  // in place of a match: a file with what the original had in its world
    float spin = 0;     // the pack turns by so many degrees a second
    bool outlines = true, shadows = true;
    bool hdLighting = true;
    bool originalLetters = false;
    Drawing drawing = Drawing::Cartoon;
    std::string picture;  // a file of the disc over everything: piLaunch\loading.dds
    std::string text;     // lines at the top, with this font of the disc
    std::string font = "CelDamage_16";
    int samples = 1;    // of a pixel, as the display has them
    bool help = false;  // which arena, mode and car, and the keys
    bool hasCamera = false;
    float camera[5]{};  // place, turn and tilt in degrees
};

struct ViewerInput {
    float right = 0, up = 0, forward = 0;  // -1 to 1
    float turn = 0, tilt = 0;              // radians in this step
    float fast = 1;
};

class Viewer {
public:
    Viewer(const Disc& disc, const ViewerOptions& options);
    ~Viewer();

    // `players`: what those at this machine do, looked at while driving(). The match only begins its step, `here` or on its own thread: arrive() ends it
    void step(const ViewerInput& input, std::span<const match::PlayerInput> players = {}, bool here = true);
    bool working() const { return match_ && match_->working(); }
    bool ready() const { return match_ && match_->ready(); }
    void arrive();  // waits if need be; then what is seen is the new step
    const play::RunningMatch* match() const { return match_.get(); }
    // The state after the last step becomes the frame that pictures are made of
    void record(int width, int height);

    // Each of them needs a new record() before the next picture
    void nextArena(int way = 1);
    void nextMode();
    void nextCar(int way = 1);  // the free camera goes behind it
    void nextView();            // free camera, player 1, player 2 ...
    // A player's camera is shown and the players' inputs count; else they move the free camera
    bool driving() const { return view_ && match_ && !match_->replays(); }
    bool strayed() const { return match_ && match_->strayed(); }  // the recording that runs goes another way
    bool overdrive() const { return match_ && match_->setup().rules.overdrive(); }
    size_t players() const { return match_ ? match_->setup().players.size() : 0; }
    void showHelp(bool on) { options_.help = on; }
    bool helpShown() const { return options_.help; }

private:
    void load();
    void startMatch();
    void show();        // what the world is now
    void saveRecording();
    std::vector<const world::SeenPack*> cars() const;
    void moveFilm();
    void behindCar();
    void readState();
    std::string title() const;

    const Disc& disc_;
    ViewerOptions options_;
    std::vector<std::string> arenas_;
    std::unique_ptr<LevelData> data_;
    std::unique_ptr<play::RunningMatch> match_;  // of data_
    Things seen_;
    size_t view_ = 0;
    Scene scene_;
    Flat flat_;
    std::unique_ptr<Text> text_;
    Display display_;
    Effects effects_;
    std::vector<Posed> things_;  // without a match
    std::vector<std::unique_ptr<const pita::Pack>> halves_;  // of a state
    world::Picture displays_;    // of a state: what its displays, mist and rain need
    std::deque<pita::Object> airTextures_;  // theirs
    size_t car_ = 0;
    Scene::Look look_;
    Vec3 ownSurroundings_{};
    uint32_t background_ = 0;  // RGBA8 from the lowest byte; no shadow falls on it: alpha 0
    float farthest_ = Camera{}.farthest;
    bool fixedCamera_ = false;  // the state's own, until something moves it
    Camera camera_;
    Vec3 eye_{};
    float turn_ = 0, tilt_ = 0;
    float spun_ = 0;
    uint32_t steps_ = 0;
    bool cut_ = false;  // the camera is somewhere else now: it does not fly there
    bool afterSkip_ = false;  // keep the distance from the last skipped frame to the first new one
    gpu::Handle colour_ = 0, depth_ = 0;
    int width_ = 0, height_ = 0;
};

}  // namespace rerun::view

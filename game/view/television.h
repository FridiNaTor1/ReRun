#pragma once
// An old television around a picture of 4:3, and the living room around that. The HD version draws a set over everything that is 4:3
// (0x344880); this one is ours, after its idea. At 16:9 the set fills the screen, wider ones show the room.
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "view/flat.h"

namespace rerun::view {

// Where things stand, for any shape of the screen. Drawings and places are in points, 1080 from the top to the bottom of the screen
struct TelevisionPlan {
    enum class Kind { Bare, Set, Room } kind = Kind::Bare;  // the picture alone; the set up to the edges; the set in the room
    float point = 1;          // pixels
    float size = 1;           // of the set: 1 = its glass is 1020 points high
    float x = 0, y = 0;       // of the set's middle, points from the screen's
    float panel = 0;          // of the wood beside the glass that is seen, in points of the set
    Box picture;              // the corners of the 4:3 picture, in pixels
    static TelevisionPlan of(int width, int height);
    static Box alone(int width, int height);  // 4:3 without anything around it, as large as it can be
    bool operator==(const TelevisionPlan& o) const;
};

class Television {
public:
    Television();
    ~Television();
    Television(const Television&) = delete;
    Television& operator=(const Television&) = delete;

    // Between Begin and End of a frame, before anything is drawn on `colour`: `draw` draws the 4:3 picture into the part of the target that it is told.
    // Then the target is black, and `screen` of it has the television
    // `alone`: without a television, whatever the shape
    void draw(gpu::Handle colour, gpu::Handle depth, const gpu::Rect& screen, bool alone, const std::function<void(const gpu::Rect&)>& draw);
    void prepare(int width, int height);  // the drawings for such a screen, which take a moment. Else the first picture waits for them
    void rest();                          // nothing is shown for now: keeps only the drawings

private:
    void around(const TelevisionPlan& plan);
    void front(const TelevisionPlan& plan);
    void size(int width, int height);
    struct Light { float ambient, film, lamp; };
    void make(const TelevisionPlan& plan);  // the drawings that are missing or have another size, all at once
    void put(std::string_view name, float x, float y, float scale, const Light& light, bool mirrored = false, const Box* part = nullptr);
    void room(const TelevisionPlan& plan);
    void set(const TelevisionPlan& plan);
    void glass(const TelevisionPlan& plan);
    void sizeFilm(int width, int height);
    void lightOf();

    struct Kept {
        Picture picture;
        float scale = 0, left = 0, top = 0;  // the drawing's own corner, in points
    };
    std::unordered_map<std::string, Kept> pieces_;
    gpu::Handle film_ = 0, filmDepth_ = 0;
    static constexpr int kLights = 6;  // each half as large as the one before, down to 4 x 3
    std::array<gpu::Handle, kLights> lights_{};
    int filmWidth_ = 0, filmHeight_ = 0;
    int width_ = 0, height_ = 0;  // of the screen
    bool asks_ = false;           // nothing is drawn, `wanted_` hears what would be, in pixels per point
    std::vector<std::pair<std::string, float>> wanted_;
    int settled_ = 0;             // pictures since the size last changed: the drawings follow a window that somebody pulls when it stays
    float lampX_ = 0, lampY_ = 0;
    Box glass_;
    gpu::Handle room_ = 0, tube_ = 0;
    uint16_t layout_ = 0;
};

}  // namespace rerun::view

#pragma once
// A film (NAME.cut and rtd\NAME.pix): the shape of everything in it and the camera, at any moment between two of its pictures. The original shows
// 30 a second and leaves some out when it is late (0x14100); here the shapes go smoothly from one to the next.
#include <array>
#include <string_view>
#include <vector>

#include "data/cutscene.h"
#include "data/disc.h"
#include "view/scene.h"

namespace rerun::view {

class Film {
public:
    Film(const Disc& disc, std::string_view name);  // throws FormatError
    Film(const Film&) = delete;
    Film& operator=(const Film&) = delete;

    const LevelData& data() const { return data_; }
    size_t pictures() const { return scene_.frameCount(); }

    // Everything seen `picture` pictures after the first one: 2.25 is a quarter of the way from the third to the fourth
    struct Moment {
        std::vector<Shaped> things;  // in the order in which they are drawn
        Camera camera;
        Vec3 light{};
    };
    const Moment& at(double picture);

    // The file does not mark where one shot ends and the next begins, and nothing may slide from the one into the other. Ours, by the
    // camera of the disc's 13 films: a cut is a way of more than 1.25 or a turn of more than half a radian that the pictures
    // before and after do not have, or one of more than 5
    bool cutBefore(size_t picture) const;

private:
    struct Shape {
        bool visible = false;
        std::vector<ShapePoint> mesh, outline;
        std::vector<std::array<float, 2>> uv;
        Vec3 middle{};  // of the mesh's places, if it has any here
    };
    struct Shown {
        size_t number = SIZE_MAX;
        std::vector<Shape> shapes;  // one for each track
    };
    const Shown& shown(size_t number);
    void work(size_t number, Shown& out) const;
    // Whether a thing leaps from this picture to the next: puffs, shells and bullets are used again somewhere else in the middle of a shot. Ours:
    // a way of more than 0.6 and more than four times those before and after
    bool leaps(size_t track, size_t number);
    void slide(size_t track, std::vector<std::array<float, 2>>& uv, const std::vector<std::array<float, 2>>& later, float part) const;
    void posed(size_t track, const CutsceneShape& shape, Shape& out) const;

    LevelData data_;
    pita::Level level_;
    Cutscene scene_;
    std::vector<Posed> things_;                      // of the tracks, at rest
    std::vector<std::vector<ShapePoint>> outlines_;  // of the posed ones, at rest
    std::array<Shown, 4> kept_;  // the two around the moment, one before and one after
    Moment moment_;
    double at_ = -1;
};

}  // namespace rerun::view

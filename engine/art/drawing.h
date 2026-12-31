#pragma once
// Drawings made of shapes: reads an .svg and makes a picture of it at any size. For our own art, which is drawn once and sharp on every screen.
//
// What an .svg may have here: svg with a viewBox, g, defs, use, clipPath, linearGradient, radialGradient, path (all commands), rect, circle, ellipse, line, polyline,
// polygon; fill, fill-rule, stroke, stroke-width, stroke-linecap, stroke-linejoin, opacity, fill-opacity, stroke-opacity, clip-path, transform, as attributes or
// in style. Anything else is an error, so that no picture looks different here than in a drawing program. Corners of lines are round unless they say miter.
#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "formats/image.h"

namespace rerun::art {

struct Vec {
    float x = 0, y = 0;
};
struct Matrix {
    float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;  // as in SVG: x' = a x + c y + e, y' = b x + d y + f
    Vec operator()(Vec v) const { return {a * v.x + c * v.y + e, b * v.x + d * v.y + f}; }
    Matrix operator*(const Matrix& in) const;  // `in` first
    float size() const;                        // how much larger something gets
};

// Lines and curves; each outline starts with a Move
struct Path {
    enum class Kind : uint8_t { Move, Line, Curve, Close };
    struct Step {
        Kind kind;
        Vec one, two, to;  // the first two only with Curve
    };
    std::vector<Step> steps;
};
Path readPath(std::string_view d);

struct Paint {
    enum class Kind : uint8_t { None, Plain, Linear, Radial } kind = Kind::None;
    std::array<float, 4> colour{0, 0, 0, 1};  // red, green, blue, how much it covers; 0 to 1
    struct Stop {
        float at;
        std::array<float, 4> colour;
    };
    std::vector<Stop> stops;
    Matrix toUnit;  // from the drawing to where a gradient goes from 0 to 1 along x, or from the middle on
};

struct Piece {
    Path path;
    Matrix place;
    Paint fill, line;
    float wide = 1;
    bool evenOdd = false;
    enum class End : uint8_t { Flat, Round, Square } end = End::Flat;
    bool pointed = false;                    // corners of lines
    std::vector<std::shared_ptr<Path>> clip;  // in the drawing's own places; inside of all of them
};

struct Drawing {
    float left = 0, top = 0, width = 0, height = 0;
    std::vector<Piece> pieces;  // from back to front
};

Drawing readDrawing(std::string_view svg);  // throws FormatError

struct Tint {  // for the pictures of what is switched off or locked
    std::array<float, 4> times{1, 1, 1, 1}, plus{0, 0, 0, 0};
    float grey = 0;  // 1: no colour left
};
// width x height pixels, with all the smaller sizes
Image render(const Drawing& drawing, uint32_t width, uint32_t height, const Tint& tint = {});

}  // namespace rerun::art

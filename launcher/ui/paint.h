#pragma once
// Draws the launcher: flat shapes with thick outlines, letters and pictures. Everything is triangles in one stream, so any place can be turned, squeezed and
// bent. Sizes are in units of a screen 800 high; whoever draws says how a unit becomes pixels with the first transform.
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "formats/image.h"
#include "render/gpu.h"

namespace rerun::ui {

struct Vec {
    float x = 0, y = 0;
    Vec operator+(Vec o) const { return {x + o.x, y + o.y}; }
    Vec operator-(Vec o) const { return {x - o.x, y - o.y}; }
    Vec operator*(float f) const { return {x * f, y * f}; }
};

struct Colour {
    float r = 0, g = 0, b = 0, a = 1;
    Colour faded(float part) const { return {r, g, b, a * part}; }
};
constexpr Colour rgb(uint32_t hex, float a = 1) {
    return {static_cast<float>(hex >> 16 & 255) / 255, static_cast<float>(hex >> 8 & 255) / 255, static_cast<float>(hex & 255) / 255, a};
}
Colour mix(Colour from, Colour to, float part);

// x' = a x + c y + e, y' = b x + d y + f
struct Transform {
    float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    Vec operator()(Vec p) const { return {a * p.x + c * p.y + e, b * p.x + d * p.y + f}; }
    Transform operator*(const Transform& inner) const;
    static Transform move(float x, float y) { return {1, 0, 0, 1, x, y}; }
    static Transform turn(float degrees);
    static Transform scale(float x, float y) { return {x, 0, 0, y, 0, 0}; }
    static Transform lean(float x, float y) { return {1, y, x, 1, 0, 0}; }
};

using Shape = std::vector<Vec>;

enum class Face : uint8_t {
    Loud,   // headings and buttons
    Plain,  // sentences, paths, numbers
};
enum class Align : uint8_t { Left, Middle, Right };

struct Lettering {
    Face face = Face::Plain;
    float size = 24;             // from one line to the next is `leading` times this
    Colour fill{1, 1, 1, 1};
    Colour edge{0, 0, 0, 1};
    float edgeWidth = 0;         // around the letters, in units; at most 0.16 of the size
    Vec drop{0, 0};              // a hard shadow in the edge's colour
    float crooked = 0;           // 0 straight, 1 every letter stands and is as large as it likes
    float leading = 1.2f;
    Align align = Align::Left;
    float squeeze = 1;           // of the width
};

class Letters;

struct Picture {
    gpu::Handle texture = 0;
    float width = 0, height = 0;
};

class Paint {
public:
    Paint();
    ~Paint();
    Paint(const Paint&) = delete;
    Paint& operator=(const Paint&) = delete;

    Picture load(const Image& image, const std::string& name);  // kept until the end
    void begin(int width, int height);  // of the target, which is set already
    void end();

    // What is drawn while a Keep lives goes through its transform first
    class Keep {
    public:
        ~Keep() { paint_.now_ = before_; }
        Keep(const Keep&) = delete;
        Keep& operator=(const Keep&) = delete;

    private:
        friend class Paint;
        Keep(Paint& paint, const Transform& more) : paint_(paint), before_(paint.now_) { paint.now_ = before_ * more; }
        Paint& paint_;
        Transform before_;
    };
    [[nodiscard]] Keep with(const Transform& more) { return Keep(*this, more); }
    const Transform& now() const { return now_; }

    void fill(std::span<const Vec> shape, Colour colour);
    // Round at its corners. `taper`: both ends of an open line get thin, as a brush does it
    void line(std::span<const Vec> points, float width, Colour colour, bool closed = false, bool taper = false);
    void fillCircle(Vec middle, float radius, Colour colour);
    void quad(Vec a, Vec b, Vec c, Vec d, Colour colour);

    // What `details` draws is seen only inside of the shape; at most kDeep in each other
    template <class F>
    void inside(std::span<const Vec> shape, F&& details) {
        beginMask(shape);
        details();
        endMask();
    }

    float width(std::string_view text, const Lettering& style);
    // `at`: on the base line of the first line, at its left end, middle or right end. \n starts a new line
    void text(std::string_view text, Vec at, const Lettering& style);
    // Lines no wider than `width`; words longer than that are cut anywhere (paths)
    std::string wrapped(std::string_view text, float width, const Lettering& style);
    // Smaller, if it has to be, until it fits
    Lettering fitted(std::string_view text, float width, Lettering style);
    float capHeight(const Lettering& style) const;

    void picture(const Picture& picture, Vec corner, float width, float height, Colour colour = {1, 1, 1, 1});
    // Only its shape, in one colour
    void pictureShape(const Picture& picture, Vec corner, float width, float height, Colour colour);
    void picturePart(const Picture& picture, float u, float v, float du, float dv, Vec corner, float width, float height, Colour colour = {1, 1, 1, 1});

    // Nothing is drawn outside of this box (units of the transform now), for lists that scroll; an empty one takes it away
    void clip(Vec corner, float width, float height);
    void unclip();

private:
    struct Vertex {
        float place[4], colour[4], kind[4];
    };
    enum class Mask : uint8_t { Off, Write, More, Less, Within };
    static constexpr int kDeep = 4;
    void beginMask(std::span<const Vec> shape);
    void endMask();
    void triangle(Vec a, Vec b, Vec c, Colour colour);
    void box(const Picture& picture, float u, float v, float du, float dv, Vec corner, float width, float height, Colour colour, float kind);
    void use(gpu::Handle texture, Mask mask);
    void flush();

    std::vector<Vertex> vertices_;
    std::unique_ptr<Letters> letters_;
    std::vector<gpu::Handle> pictures_;
    Transform now_;
    gpu::Handle program_ = 0, texture_ = 0, white_ = 0;
    uint16_t layout_ = 0;
    Mask mask_ = Mask::Off;
    uint8_t maskNumber_ = 0;
    std::vector<std::pair<Transform, Shape>> masks_;
    int width_ = 0, height_ = 0;
};

// Shapes to begin with
Shape box(float x, float y, float width, float height);
Shape roundBox(float x, float y, float width, float height, float radius);
Shape ellipse(Vec middle, float rx, float ry, int corners = 72);
Shape star(Vec middle, float outer, float inner, int points, float turn = 0, float uneven = 0, uint32_t seed = 1);
Shape smooth(std::span<const Vec> points, int steps = 8);  // a closed round line through the points
Shape curve(std::span<const Vec> points, int steps = 8);   // an open one
// Every corner a little somewhere else, always the same for the same seed
Shape rough(Shape shape, float by, uint32_t seed);
float chance(uint32_t seed, uint32_t number);  // 0 to 1

}  // namespace rerun::ui

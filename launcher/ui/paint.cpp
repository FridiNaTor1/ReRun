#include "paint.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <utility>

#include "letters.h"

namespace rerun::ui {
namespace {

constexpr uint32_t kVertex[] = {
#include "paint.vert.inc"
};
constexpr uint32_t kFragment[] = {
#include "paint.frag.inc"
};

constexpr float kTurn = 2 * std::numbers::pi_v<float>;

float cross(Vec a, Vec b) { return a.x * b.y - a.y * b.x; }
float length(Vec v) { return std::hypot(v.x, v.y); }

}  // namespace

Colour mix(Colour from, Colour to, float part) {
    const auto at = [&](float a, float b) { return a + (b - a) * part; };
    return {at(from.r, to.r), at(from.g, to.g), at(from.b, to.b), at(from.a, to.a)};
}

Transform Transform::operator*(const Transform& i) const {
    return {a * i.a + c * i.b, b * i.a + d * i.b, a * i.c + c * i.d, b * i.c + d * i.d, a * i.e + c * i.f + e, b * i.e + d * i.f + f};
}

Transform Transform::turn(float degrees) {
    const float r = degrees / 360 * kTurn, cosine = std::cos(r), sine = std::sin(r);
    return {cosine, sine, -sine, cosine, 0, 0};
}

Paint::Paint() : letters_(std::make_unique<Letters>()) {
    gpu::Device& device = gpu::Get();
    gpu::ProgramInfo program;
    program.name = "paint";
    program.vertex = kVertex, program.vertexBytes = sizeof kVertex;
    program.fragment = kFragment, program.fragmentBytes = sizeof kFragment;
    program.inputs = {gpu::Missing::Zero, gpu::Missing::One, gpu::Missing::Zero};
    program_ = device.CreateProgram(program);
    gpu::VertexLayout layout;
    layout.stride = {sizeof(Vertex), 0};
    layout.Add(0, 0, gpu::Attribute::Float4, offsetof(Vertex, place));
    layout.Add(1, 0, gpu::Attribute::Float4, offsetof(Vertex, colour));
    layout.Add(2, 0, gpu::Attribute::Float4, offsetof(Vertex, kind));
    layout_ = device.Layout(layout);
    constexpr uint32_t kWhite = 0xffffffff;
    white_ = device.CreateTexture({}, &kWhite, "white");
}

Paint::~Paint() {
    gpu::Device& device = gpu::Get();
    for (const gpu::Handle texture : pictures_) device.DestroyTexture(texture);
    device.DestroyTexture(white_);
}

Picture Paint::load(const Image& image, const std::string& name) {
    gpu::TextureInfo info;
    info.width = static_cast<int>(image.width()), info.height = static_cast<int>(image.height()), info.levels = 0;
    std::vector<uint8_t> all;
    for (const ImageLevel& level : image.levels) all.insert(all.end(), level.rgba.begin(), level.rgba.end()), info.levels++;
    // Smaller ones of it, if it brings none: each pixel the middle of four, weighted by how much they cover
    std::vector<uint8_t> last = image.levels.back().rgba;
    int w = info.width, h = info.height;
    while (image.levels.size() == 1 && (w > 1 || h > 1)) {
        const int nw = std::max(1, w / 2), nh = std::max(1, h / 2);
        std::vector<uint8_t> next(static_cast<size_t>(nw) * static_cast<size_t>(nh) * 4);
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++) {
                int sum[3]{}, alpha = 0;
                for (int k = 0; k < 4; k++) {
                    const uint8_t* const p = &last[static_cast<size_t>(std::min(y * 2 + k / 2, h - 1) * w + std::min(x * 2 + k % 2, w - 1)) * 4];
                    for (int c = 0; c < 3; c++) sum[c] += p[c] * p[3];
                    alpha += p[3];
                }
                uint8_t* const to = &next[static_cast<size_t>(y * nw + x) * 4];
                for (int c = 0; c < 3; c++) to[c] = static_cast<uint8_t>(alpha ? sum[c] / alpha : 0);
                to[3] = static_cast<uint8_t>((alpha + 2) / 4);
            }
        all.insert(all.end(), next.begin(), next.end());
        last = std::move(next), w = nw, h = nh, info.levels++;
    }
    const gpu::Handle texture = gpu::Get().CreateTexture(info, all.data(), name);
    pictures_.push_back(texture);
    return {texture, static_cast<float>(image.width()), static_cast<float>(image.height())};
}

void Paint::begin(int width, int height) {
    width_ = width, height_ = height;
    now_ = {};
    texture_ = white_, mask_ = Mask::Off, maskNumber_ = 0, masks_.clear();
    vertices_.clear();
}

void Paint::end() { flush(); }

void Paint::use(gpu::Handle texture, Mask mask) {
    if (texture == texture_ && mask == mask_) return;
    flush();
    texture_ = texture, mask_ = mask;
}

void Paint::flush() {
    if (vertices_.empty()) return;
    gpu::Device& device = gpu::Get();
    gpu::Draw draw;
    uint32_t offset = 0;
    std::memcpy(device.Vertices(vertices_.size() * sizeof(Vertex), sizeof(Vertex), offset), vertices_.data(), vertices_.size() * sizeof(Vertex));
    const std::array<float, 4> target{2.0f / static_cast<float>(width_), -2.0f / static_cast<float>(height_), -1, 1};
    draw.program = program_, draw.layout = layout_;
    draw.vertices[0] = gpu::kStream, draw.vertexOffset[0] = offset;
    draw.count = static_cast<uint32_t>(vertices_.size());
    draw.uniform[0] = device.Uniform(&target, sizeof target);
    draw.texture[0] = texture_;
    gpu::Sampler sampler;
    sampler.u = sampler.v = gpu::Address::Clamp;
    draw.sampler[0] = sampler.Key();
    draw.state.blend = 1, draw.state.source = gpu::Factor::SrcAlpha, draw.state.destination = gpu::Factor::InvSrcAlpha;
    draw.state.depthTest = draw.state.depthWrite = 0;
    draw.state.cull = gpu::Cull::None;
    if (mask_ != Mask::Off) {
        draw.state.stencil = 1, draw.stencilReference = static_cast<uint8_t>(maskNumber_ + (masks_.empty() ? 0 : masks_.size() - 1));
        if (mask_ != Mask::Write) draw.state.stencilFunc = gpu::Compare::Equal;
        if (mask_ != Mask::Within) draw.state.writeMask = 0;
        if (mask_ != Mask::Within) draw.state.stencilPass = mask_ == Mask::Write ? gpu::StencilOp::Replace : mask_ == Mask::More ? gpu::StencilOp::IncrementClamp : gpu::StencilOp::DecrementClamp;
    }
    device.Add(draw);
    vertices_.clear();
}

// A shape in another one: where the stencil has the outer one's number it counts one up, and down again at the end
void Paint::beginMask(std::span<const Vec> shape) {
    flush();
    if (masks_.empty()) {
        if (maskNumber_ + 2 * kDeep > 255) gpu::Get().Clear(4, 0, 1, 0), maskNumber_ = 0;
        maskNumber_ = static_cast<uint8_t>(maskNumber_ + kDeep);
    }
    mask_ = masks_.empty() ? Mask::Write : Mask::More;
    fill(shape, {});
    flush();
    masks_.emplace_back(now_, Shape(shape.begin(), shape.end()));
    mask_ = Mask::Within;
}

void Paint::endMask() {
    flush();
    if (masks_.size() > 1) {
        const Transform before = std::exchange(now_, masks_.back().first);
        mask_ = Mask::Less;
        fill(masks_.back().second, {});
        flush();
        now_ = before;
    }
    masks_.pop_back();
    mask_ = masks_.empty() ? Mask::Off : Mask::Within;
}

void Paint::clip(Vec corner, float width, float height) {
    flush();
    const Vec a = now_(corner), b = now_(corner + Vec{width, height});
    gpu::Rect part;
    part.x = std::clamp(static_cast<int>(std::floor(std::min(a.x, b.x))), 0, width_ - 1), part.y = std::clamp(static_cast<int>(std::floor(std::min(a.y, b.y))), 0, height_ - 1);
    part.w = std::clamp(static_cast<int>(std::ceil(std::max(a.x, b.x))) - part.x, 1, width_ - part.x), part.h = std::clamp(static_cast<int>(std::ceil(std::max(a.y, b.y))) - part.y, 1, height_ - part.y);
    gpu::Get().SetViewport({0, 0, width_, height_}, part);
}

void Paint::unclip() {
    flush();
    gpu::Get().SetViewport({0, 0, width_, height_});
}

void Paint::triangle(Vec a, Vec b, Vec c, Colour colour) {
    for (const Vec p : {a, b, c}) {
        const Vec at = now_(p);
        vertices_.push_back({{at.x, at.y, 0, 0}, {colour.r, colour.g, colour.b, colour.a}, {0, 0, 0, 0}});
    }
}

void Paint::quad(Vec a, Vec b, Vec c, Vec d, Colour colour) {
    triangle(a, b, c, colour);
    triangle(a, c, d, colour);
}

// Cuts off one corner after the other. Lines that cross themselves come out as they may
void Paint::fill(std::span<const Vec> shape, Colour colour) {
    if (shape.size() < 3) return;
    float area = 0;
    for (size_t i = 0; i < shape.size(); i++) area += cross(shape[i], shape[(i + 1) % shape.size()]);
    std::vector<Vec> left(shape.begin(), shape.end());
    if (area < 0) std::reverse(left.begin(), left.end());
    size_t i = 0, tried = 0;
    while (left.size() > 3 && tried < left.size()) {
        const size_t n = left.size(), before = (i + n - 1) % n, after = (i + 1) % n;
        const Vec a = left[before], b = left[i % n], c = left[after];
        bool ear = cross(b - a, c - b) >= 0;
        for (size_t k = 0; ear && k < n; k++) {
            if (k == before || k == i || k == after) continue;
            const Vec p = left[k];
            ear = !(cross(b - a, p - a) > 1e-5f && cross(c - b, p - b) > 1e-5f && cross(a - c, p - c) > 1e-5f);
        }
        if (!ear) {
            i = after, tried++;
            continue;
        }
        triangle(a, b, c, colour);
        left.erase(left.begin() + static_cast<std::ptrdiff_t>(i));
        tried = 0;
        if (i >= left.size()) i = 0;
    }
    if (left.size() >= 3) triangle(left[0], left[1], left[2], colour);
}

void Paint::fillCircle(Vec middle, float radius, Colour colour) {
    const float pixels = radius * std::hypot(now_.a, now_.b);
    const int corners = std::clamp(static_cast<int>(6 + pixels * 0.9f), 8, 72);
    Vec last{middle.x + radius, middle.y};
    for (int i = 1; i <= corners; i++) {
        const float angle = kTurn * static_cast<float>(i) / static_cast<float>(corners);
        const Vec next{middle.x + radius * std::cos(angle), middle.y + radius * std::sin(angle)};
        triangle(middle, last, next, colour);
        last = next;
    }
}

void Paint::line(std::span<const Vec> points, float width, Colour colour, bool closed, bool taper) {
    const size_t n = points.size();
    if (n < 2) return;
    const size_t parts = closed ? n : n - 1;
    const auto half = [&](size_t i) {
        if (!taper) return width / 2;
        const float at = static_cast<float>(i) / static_cast<float>(n - 1);
        return width / 2 * std::max(0.12f, std::sin(at * kTurn / 2));
    };
    for (size_t i = 0; i < parts; i++) {
        const Vec a = points[i], b = points[(i + 1) % n], way = b - a;
        const float far = length(way);
        if (far < 1e-4f) continue;
        const Vec side{-way.y / far, way.x / far};
        const float ha = half(i), hb = half((i + 1) % n);
        quad(a + side * ha, b + side * hb, b - side * hb, a - side * ha, colour);
    }
    // Corners: a wedge does where it hardly turns
    for (size_t i = 0; i < n; i++) {
        if (closed || (i > 0 && i + 1 < n)) {
            const Vec in = points[i] - points[(i + n - 1) % n], out = points[(i + 1) % n] - points[i];
            const float a = length(in), b = length(out);
            if (a > 0 && b > 0 && in.x * out.x + in.y * out.y > 0.97f * a * b) {
                const Vec p = points[i], from = Vec{-in.y, in.x} * (half(i) / a), to = Vec{-out.y, out.x} * (half(i) / b);
                triangle(p, p + from, p + to, colour), triangle(p, p - from, p - to, colour);
                continue;
            }
        }
        fillCircle(points[i], half(i), colour);
    }
}

void Paint::box(const Picture& picture, float u, float v, float du, float dv, Vec corner, float width, float height, Colour colour, float kind) {
    use(picture.texture, mask_);
    const auto add = [&](float right, float down) {
        const Vec at = now_(corner + Vec{right * width, down * height});
        vertices_.push_back({{at.x, at.y, u + right * du, v + down * dv}, {colour.r, colour.g, colour.b, colour.a}, {kind, 0, 0, 0}});
    };
    add(0, 0), add(1, 0), add(1, 1), add(0, 0), add(1, 1), add(0, 1);
}

void Paint::picture(const Picture& picture, Vec corner, float width, float height, Colour colour) { box(picture, 0, 0, 1, 1, corner, width, height, colour, 2); }
void Paint::pictureShape(const Picture& picture, Vec corner, float width, float height, Colour colour) { box(picture, 0, 0, 1, 1, corner, width, height, colour, 3); }
void Paint::picturePart(const Picture& picture, float u, float v, float du, float dv, Vec corner, float width, float height, Colour colour) {
    box(picture, u, v, du, dv, corner, width, height, colour, 2);
}

float Paint::capHeight(const Lettering& style) const { return letters_->capHeight(style.face) * style.size; }

float Paint::width(std::string_view text, const Lettering& style) {
    float most = 0, x = 0;
    uint32_t before = 0;
    while (!text.empty()) {
        const uint32_t code = nextLetter(text);
        if (code == '\n') {
            most = std::max(most, x), x = 0, before = 0;
            continue;
        }
        if (before) x += letters_->between(style.face, before, code);
        x += letters_->letter(style.face, code).advance;
        before = code;
    }
    return std::max(most, x) * style.size * style.squeeze;
}

Lettering Paint::fitted(std::string_view text, float width, Lettering style) {
    const float is = this->width(text, style);
    if (is <= width || is <= 0) return style;
    const float over = width / is;
    style.squeeze *= std::max(over, 0.8f);  // first narrower, then smaller
    if (over < 0.8f) style.size *= over / 0.8f;
    return style;
}

std::string Paint::wrapped(std::string_view text, float width, const Lettering& style) {
    std::string out, line;
    const auto end = [&] { out += line, out += '\n', line.clear(); };
    size_t at = 0;
    while (at <= text.size()) {
        const size_t stop = std::min(text.find_first_of(" \n", at), text.size());
        std::string_view word = text.substr(at, stop - at);
        const std::string longer = line.empty() ? std::string(word) : line + ' ' + std::string(word);
        if (this->width(longer, style) <= width) line = longer;
        else {
            if (!line.empty()) end();
            while (!word.empty()) {
                std::string_view rest = word;
                nextLetter(rest);
                const std::string more = line + std::string(word.substr(0, word.size() - rest.size()));
                if (!line.empty() && this->width(more, style) > width) end();
                line += word.substr(0, word.size() - rest.size());
                word = rest;
            }
        }
        if (stop < text.size() && text[stop] == '\n') end();
        at = stop + 1;
    }
    return out + line;
}

void Paint::text(std::string_view text, Vec at, const Lettering& style) {
    struct Placed {
        Letters::Letter letter;
        Transform where;  // from the letter's own units to the paint's
    };
    std::vector<Placed> all;
    float line = 0;
    uint32_t number = 0;
    std::string_view rest = text;
    while (!rest.empty()) {
        const size_t stop = std::min(rest.find('\n'), rest.size());
        std::string_view now = rest.substr(0, stop);
        const float wide = style.align == Align::Left ? 0 : width(now, style);
        float x = style.align == Align::Middle ? -wide / 2 : style.align == Align::Right ? -wide : 0;
        uint32_t before = 0;
        while (!now.empty()) {
            const uint32_t code = nextLetter(now);
            if (before) x += letters_->between(style.face, before, code) * style.size * style.squeeze;
            before = code;
            const Letters::Letter& letter = letters_->letter(style.face, code);
            const float advance = letter.advance * style.size * style.squeeze;
            if (letter.channel >= 0) {
                Transform where = Transform::move(at.x + x, at.y + line);
                if (style.crooked > 0) {
                    const float turned = (chance(number, 1) - 0.5f) * 11 * style.crooked, larger = 1 + (chance(number, 2) - 0.4f) * 0.16f * style.crooked;
                    const float up = (chance(number, 3) - 0.5f) * 0.1f * style.size * style.crooked, middle = letters_->capHeight(style.face) * style.size / 2;
                    where = where * Transform::move(advance / 2, up - middle) * Transform::turn(turned) * Transform::scale(larger, larger) * Transform::move(-advance / 2, middle);
                }
                all.push_back({letter, where * Transform::scale(style.size * style.squeeze, style.size)});
            }
            x += advance;
            number++;
        }
        line += style.leading * style.size;
        rest.remove_prefix(std::min(stop + 1, rest.size()));
    }
    if (all.empty()) return;
    use(letters_->texture(), mask_);
    const auto draw = [&](Vec by, float beyond, Colour colour) {
        // 0.5 is the letter's edge; the distance goes down to 0 over kAround of kSize pixels
        const float edge = 0.5f - 0.5f * beyond / style.size * Letters::kSize / Letters::kAround;
        for (const Placed& p : all) {
            const Letters::Letter& l = p.letter;
            const auto add = [&](float right, float down) {
                const Vec to = now_(p.where({l.left + right * l.width, l.top + down * l.height}) + by);
                vertices_.push_back({{to.x, to.y, l.u + right * l.du, l.v + down * l.dv},
                                     {colour.r, colour.g, colour.b, colour.a},
                                     {1, static_cast<float>(l.channel), std::max(edge, 0.03f), 0}});
            };
            add(0, 0), add(1, 0), add(1, 1), add(0, 0), add(1, 1), add(0, 1);
        }
    };
    if (style.drop.x != 0 || style.drop.y != 0) draw(style.drop, style.edgeWidth, style.edge);
    if (style.edgeWidth > 0) draw({}, style.edgeWidth, style.edge);
    draw({}, 0, style.fill);
}

// ---------------------------------------------------------------- shapes

float chance(uint32_t seed, uint32_t number) {
    uint32_t h = seed * 0x9e3779b1u ^ number * 0x85ebca77u ^ 0x27d4eb2fu;
    h ^= h >> 15, h *= 0x2c1b3c6du, h ^= h >> 12, h *= 0x297a2d39u, h ^= h >> 15;
    return static_cast<float>(h >> 8) / 16777216.0f;
}

Shape box(float x, float y, float width, float height) { return {{x, y}, {x + width, y}, {x + width, y + height}, {x, y + height}}; }

Shape roundBox(float x, float y, float width, float height, float radius) {
    radius = std::min({radius, width / 2, height / 2});
    Shape out;
    constexpr int kSteps = 14;
    const Vec middles[] = {{x + width - radius, y + radius}, {x + width - radius, y + height - radius}, {x + radius, y + height - radius}, {x + radius, y + radius}};
    for (int corner = 0; corner < 4; corner++)
        for (int i = 0; i <= kSteps; i++) {
            const float angle = kTurn * (static_cast<float>(corner - 1) + static_cast<float>(i) / kSteps) / 4;
            out.push_back(middles[corner] + Vec{std::cos(angle), std::sin(angle)} * radius);
        }
    return out;
}

Shape ellipse(Vec middle, float rx, float ry, int corners) {
    Shape out;
    for (int i = 0; i < corners; i++) {
        const float angle = kTurn * static_cast<float>(i) / static_cast<float>(corners);
        out.push_back(middle + Vec{rx * std::cos(angle), ry * std::sin(angle)});
    }
    return out;
}

Shape star(Vec middle, float outer, float inner, int points, float turn, float uneven, uint32_t seed) {
    Shape out;
    for (int i = 0; i < points * 2; i++) {
        const auto number = static_cast<uint32_t>(i);
        const float angle = turn / 360 * kTurn + kTurn * (static_cast<float>(i) + (chance(seed, number) - 0.5f) * uneven * 0.8f) / static_cast<float>(points * 2);
        const float radius = (i % 2 ? inner : outer) * (1 + (chance(seed, number + 100) - 0.5f) * uneven);
        out.push_back(middle + Vec{std::sin(angle), -std::cos(angle)} * radius);
    }
    return out;
}

namespace {
Vec along(Vec a, Vec b, Vec c, Vec d, float t) {
    return b * (1 - t * t * (2.5f - 1.5f * t)) + c * (t * (0.5f + t * (2 - 1.5f * t))) + a * (t * (-0.5f + t * (1 - 0.5f * t))) + d * (t * t * (0.5f * t - 0.5f));
}
}  // namespace

Shape smooth(std::span<const Vec> points, int steps) {
    Shape out;
    const size_t n = points.size();
    for (size_t i = 0; i < n; i++)
        for (int k = 0; k < steps; k++)
            out.push_back(along(points[(i + n - 1) % n], points[i], points[(i + 1) % n], points[(i + 2) % n], static_cast<float>(k) / static_cast<float>(steps)));
    return out;
}

Shape curve(std::span<const Vec> points, int steps) {
    Shape out;
    const size_t n = points.size();
    for (size_t i = 0; i + 1 < n; i++)
        for (int k = 0; k < steps; k++)
            out.push_back(along(points[i ? i - 1 : 0], points[i], points[i + 1], points[std::min(i + 2, n - 1)], static_cast<float>(k) / static_cast<float>(steps)));
    out.push_back(points.back());
    return out;
}

Shape rough(Shape shape, float by, uint32_t seed) {
    for (size_t i = 0; i < shape.size(); i++) {
        const auto number = static_cast<uint32_t>(i) * 2;
        shape[i].x += (chance(seed, number) - 0.5f) * 2 * by, shape[i].y += (chance(seed, number + 1) - 0.5f) * 2 * by;
    }
    return shape;
}

}  // namespace rerun::ui

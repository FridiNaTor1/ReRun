#include "view/effects.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <utility>
#include <variant>

#include "pita/parts.h"
#include "sim_rate.h"
#include "view/scene.h"
#include "view/things.h"
#include "world/random.h"

namespace rerun::view {
namespace {

constexpr uint32_t kAirVertex[] = {
#include "air.vert.inc"
};
constexpr uint32_t kAirFragment[] = {
#include "air.frag.inc"
};
constexpr uint32_t kPencilFragment[] = {
#include "air_pencil.frag.inc"
};

enum Kind : uint64_t { kLines = 1, kFog, kRain, kSplash, kFumes, kRings, kSprites, kBeams, kGlows };
constexpr uint64_t keyOf(Kind kind, size_t player, uint32_t which) { return kind << 48 | uint64_t{player} << 32 | which; }

struct ShieldTime {
    float now, sample;  // drift times for subdivision and for this vertex stream
    float left;         // fraction of light remaining
};

ShieldTime shieldTime(uint32_t step, uint32_t born, float life, uint32_t ago, bool hd) {
    constexpr float dt = 1.f / kStepsPerSecond;
    const uint32_t age = step - born;
    if (!hd) {
        const float seconds = static_cast<float>(age) / kStepsPerSecond;
        const float before = static_cast<float>(std::max(age, ago) - ago) / kStepsPerSecond;
        return {seconds + dt, ago ? seconds : seconds + dt, 1 - before / life};
    }
    // HD 0x1b10a0, 0x1addc4, 0x1adf50. Light uses the clock itself.
    // Drift adds one step before subtracting the start.
    const float end = timeAtStep(born) + life;
    const float start = end - life;
    const float now = (timeAtStep(step) + dt) - start;
    if (age < ago) return {now, 0, 1};
    const float sample = timeAtStep(step - ago);
    return {now, (sample + dt) - start, (end - sample) / life};
}

// HD 0x1b0e08, 0x1adcc8. The three points lie on a quadratic at
// 0, 1/2 and 1. Choose the same subdivision for both samples so each
// vertex has a partner even as the camera crosses a distance threshold.
size_t shieldEdges(std::array<Edge, 12>& edges, const world::SeenShield& arc, const Camera& camera, float aspect, ShieldTime time) {
    const Vec3 a = arc.points[0], b = arc.points[1], c = arc.points[2];
    const auto drift = [&](float t) { return Vec3(arc.speed) * t + Vec3(arc.pull) * (0.5f * t * t); };
    const auto& eye = camera.place.position;
    const Vec3 middle = b + drift(time.now) - eye;
    const float depth = dot(middle, camera.place.axis[2]);
    if (!(depth > 1 && depth < 64)) return 0;
    const float height = depth / camera.upwards();
    if (std::abs(dot(middle, camera.place.axis[0])) >= height * aspect + 4 ||
        std::abs(dot(middle, camera.place.axis[1])) >= height + 4) return 0;
    const float curve = length(b - (a + c) * 0.5f) * 256;
    const size_t count = static_cast<size_t>(std::clamp(curve / depth, 3.f, 12.f));
    const Vec3 moved = drift(time.sample);
    std::array<Vec3, 12> points;
    for (size_t i = 0; i < count; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(count - 1);
        points[i] = b + moved + (a - b) * (2 * (t - 0.5f) * (t - 1)) + (c - b) * (2 * t * (t - 0.5f));
    }
    for (size_t i = 0; i < count; ++i) {
        const Vec3 along = points[std::min(i + 1, count - 1)] - points[i ? i - 1 : 0];
        Vec3 side = cross(along, points[i] - eye);
        side = side * (0.046875f / std::sqrt(dot(side, side) + 0.0009765625f));
        const float u = static_cast<float>(i) / static_cast<float>(count - 1);
        edges[i] = {AirCorner{points[i] + side, u, 0}, AirCorner{points[i] - side, u, 1}};
    }
    return count;
}

// Each half the size of the one before
Image withSmaller(Image picture) {
    while (picture.levels.back().width > 1) {
        const ImageLevel& big = picture.levels.back();
        ImageLevel small;
        small.width = big.width / 2, small.height = big.height / 2;
        const size_t line = big.width * 4;
        for (size_t y = 0; y < small.height; y++)
            for (size_t x = 0; x < small.width * 4; x++) {
                const uint8_t* p = big.rgba.data() + 2 * y * line + x / 4 * 8 + x % 4;
                small.rgba.push_back(static_cast<uint8_t>((p[0] + p[4] + p[line] + p[line + 4] + 2) / 4));
            }
        picture.levels.push_back(std::move(small));
    }
    return picture;
}

}  // namespace

Effects::Effects() {
    gpu::Device& device = gpu::Get();
    gpu::ProgramInfo program;
    program.name = "air";
    program.vertex = kAirVertex, program.vertexBytes = sizeof kAirVertex;
    program.fragment = kAirFragment, program.fragmentBytes = sizeof kAirFragment;
    program.inputs = {gpu::Missing::Zero, gpu::Missing::Zero, gpu::Missing::One};
    program_ = device.CreateProgram(program);
    program.name = "air in pencil", program.fragment = kPencilFragment, program.fragmentBytes = sizeof kPencilFragment;
    pencil_ = device.CreateProgram(program);
    gpu::VertexLayout layout;
    layout.stride = {sizeof(Corner), 0};
    layout.Add(0, 0, gpu::Attribute::Float3, offsetof(AirCorner, place));
    layout.Add(1, 0, gpu::Attribute::Float2, offsetof(AirCorner, u));
    layout.Add(2, 0, gpu::Attribute::Unorm8x4, offsetof(Corner, colour));
    layout_ = device.Layout(layout);

    // "fog quad" (0x2bc830) is white, and in the middle the thickest. "light" (0x2bc824) has no alpha and gets darker from its middle on
    const auto made = [](bool light, bool grey) {
        Image picture;
        ImageLevel& level = picture.levels.emplace_back();
        level.width = level.height = 32;
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 32; x++) {
                const auto away = [](int at) { return (static_cast<float>(at - 16) + 0.5f) * 0.06451613f; };
                const float square = away(x) * away(x) + away(y) * away(y);
                const float value = (1 - (light ? std::sqrt(square) : square)) * 255;
                // HD 0x1d191c: truncate the glow's RGB before clamping.
                const auto v = static_cast<uint8_t>(std::clamp(grey && !light ? value : std::nearbyint(value), 0.0f, 255.0f));
                if (grey) level.rgba.insert(level.rgba.end(), {v, v, v, 255});
                else level.rgba.insert(level.rgba.end(), {255, 255, 255, v});
            }
        return picture;
    };
    // HD 0x1d20b4. The sampler mirrors this quadrant at u=0 and v=0.
    Image tread;
    ImageLevel& mask = tread.levels.emplace_back();
    mask.width = mask.height = 32;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) {
            const auto away = [](int i) { return std::max(0.f, std::fma(static_cast<float>(i), 2.f / 31, -1.f)); };
            const float u = away(x), v = away(y);
            const float alpha = std::max(0.f, 1 - std::fma(v, v, u * u));
            mask.rgba.insert(mask.rgba.end(), {255, 255, 255, static_cast<uint8_t>(alpha * 255)});
        }
    tread_.look.flags = 0xa0 | static_cast<uint32_t>(pita::TextureLook::Blend::Mix) << 24;
    tread_.picture = uploadPicture(tread, "fogLin"), tread_.sampler = samplerOf(tread_.look).Key();
    line_.look.flags = 4 | static_cast<uint32_t>(pita::TextureLook::Blend::Mix) << 24;
    line_.picture = uploadPicture(made(false, false), "fog quad"), line_.sampler = samplerOf(line_.look).Key();
    rod_.picture = uploadPicture(withSmaller(made(true, true)), "light"), rod_.sampler = samplerOf(rod_.look).Key();
    glow_.look.flags = 4 | static_cast<uint32_t>(pita::TextureLook::Blend::Add) << 24;
    glow_.picture = uploadPicture(made(false, true), "glow"), glow_.sampler = samplerOf(glow_.look).Key();
}

Effects::~Effects() {
    for (const auto& [name, picture] : pictures_)
        if (picture) gpu::Get().DestroyTexture(picture);
    gpu::Get().DestroyTexture(tread_.picture);
    gpu::Get().DestroyTexture(line_.picture);
    gpu::Get().DestroyTexture(rod_.picture);
    gpu::Get().DestroyTexture(glow_.picture);
}

void Effects::use(const LevelData& data) {
    data_ = &data;
    for (const auto& [name, picture] : pictures_)
        if (picture) gpu::Get().DestroyTexture(picture);
    pictures_.clear();
}

Effects::Texture Effects::texture(const pita::Object& object) {
    const pita::TextureLook look = pita::textureLook(object);
    auto [at, fresh] = pictures_.try_emplace(look.file);
    if (fresh)
        if (const std::optional<Image> image = data_->texture(look.file)) at->second = uploadPicture(*image, look.file);
    return {at->second, samplerOf(look).Key(), look};
}

uint32_t Effects::colourOf(const Texture& texture, uint32_t colour, float bright, float cover, const Vec3& surroundings) {
    using Blend = pita::TextureLook::Blend;
    uint32_t out = 0;
    for (uint32_t i = 0; i < 4; i++) {
        const float own = static_cast<float>(colour >> (8 * i) & 0xff) / 255;
        float v = i == 3 ? own * cover : (own + surroundings[i]) * bright;
        if (i == 3 && texture.look.blend() == Blend::None) v = kShadowDepth;  // 0x1223a0
        if (i == 3 && texture.look.blend() == Blend::Add && !texture.look.hasOwnAlpha()) v = 0;
        out |= static_cast<uint32_t>(std::nearbyint(std::clamp(v, 0.0f, 1.0f) * 255)) << (8 * i);
    }
    return out;
}

uint32_t Effects::colourOf(const Texture& texture, uint32_t colour, const Scene::Look& look) {
    return colourOf(texture, colour, worldValue(texture.look.brightness, look), worldValue(texture.look.cover, look), look.surroundings);
}

gpu::Draw Effects::airDraw(const Texture& texture, bool light) const {
    gpu::Draw draw;
    uint32_t offset = 0;
    const size_t bytes = corners_.size() * sizeof(Corner);
    std::memcpy(gpu::Get().Vertices(bytes, sizeof(Corner), offset), corners_.data(), bytes);
    draw.program = program_, draw.layout = layout_;
    draw.vertices[0] = gpu::kStream, draw.vertexOffset[0] = offset;
    draw.count = static_cast<uint32_t>(corners_.size());
    draw.texture[0] = texture.picture, draw.sampler[0] = texture.sampler;
    // 0x1127f0, 0x1308a0
    using Blend = pita::TextureLook::Blend;
    draw.state.blend = texture.look.blend() != Blend::None;
    if (draw.state.blend) draw.state.source = texture.look.blend() == Blend::Add ? gpu::Factor::One : gpu::Factor::SrcAlpha, draw.state.destination = gpu::Factor::InvSrcAlpha;
    if (light) draw.state.destination = gpu::Factor::One;
    if (draw.state.blend) draw.state.writeMask = 7;
    draw.state.depthFunc = gpu::Compare::Less, draw.state.depthWrite = texture.look.blend() == Blend::CutOut || !draw.state.blend;
    draw.alphaReference = texture.look.blend() == Blend::Mix ? kMixReference : texture.look.blend() == Blend::CutOut ? kCutOutReference : 0;
    draw.state.cull = gpu::Cull::None;
    if (drawing_ == Drawing::Pencil && &texture != &line_) {  // 0x1107b0; the lines (0x112180) keep their colours
        draw.program = pencil_;
        pencilInAir(draw, texture.look.blend() == Blend::Add);
    }
    return draw;
}

void Effects::triangles(const Texture& texture, uint32_t viewAt, uint64_t key, uint8_t group, const std::vector<Corner>* before, bool light) {
    if (corners_.empty() || !texture.picture) return;
    gpu::Device& device = gpu::Get();
    gpu::Draw draw = airDraw(texture, light);
    draw.uniform[0] = viewAt;
    const size_t bytes = corners_.size() * sizeof(Corner);
    gpu::Moving moving;
    moving.key = key, moving.kind = gpu::Moving::Vertices, moving.layout = layout_, moving.stride = sizeof(Corner);
    moving.inputs = 1 | 1 << 2;  // places and colours
    moving.at = draw.vertexOffset[0], moving.bytes = static_cast<uint32_t>(bytes);
    if (before) moving.key = 0, moving.inputs |= 1 << 1, std::memcpy(device.Vertices(bytes, sizeof(Corner), moving.before), before->data(), bytes);
    if (!ids_.empty()) moving.ids = device.FollowIds(ids_.data(), ids_.size()), moving.group = group;
    device.Follow(moving);
    device.Add(draw);
}

Scene::Others Effects::of(const View& view) {
    Scene::Others out;
    drawing_ = view.look.drawing;
    using Blend = pita::TextureLook::Blend;
    out.solid = [this, view](uint32_t viewAt) {
        rods(view, viewAt);
        for (const Blend blend : {Blend::None, Blend::CutOut}) sprites(view, blend, viewAt);
    };
    // After the packs' own parts (the list 0x2a2968)
    out.mixed = [this, view](uint32_t viewAt) {
        sprites(view, Blend::Mix, viewAt);
        lines(view, viewAt);
        rings(view, viewAt);
        whirls(view, viewAt);
        ghosts(view, viewAt);
        beams(view, viewAt);
        flashes(view, viewAt);
        bolts(view, viewAt);
        stunts(view, viewAt);
        suctions(view, viewAt);
        saws(view, viewAt);
        fumes(view, viewAt);
        if (view.look.drawing != Drawing::Pencil)  // 0x5c470
            for (const world::SeenFog& seen : view.picture.fog) fog(view, seen, viewAt);
        if (view.look.hdLighting) skids(view, viewAt);  // HD 0x1af0ac, after mixed and before added
    };
    out.added = [this, view](uint32_t viewAt) {
        sprites(view, Blend::Add, viewAt);
        glows(view, viewAt);
    };
    // 0x2bb6e0
    out.last = [this, view](uint32_t viewAt) {
        for (const world::SeenRain& seen : view.picture.rain) rain(view, seen, viewAt);
    };
    return out;
}

// Two triangles between each two edges
void Effects::strip(std::span<const Edge> edges, uint32_t colour) {
    for (size_t i = 0; i + 1 < edges.size(); i++)
        for (const AirCorner& c : {edges[i][0], edges[i][1], edges[i + 1][0], edges[i + 1][0], edges[i][1], edges[i + 1][1]}) corners_.push_back({c, colour});
}

void Effects::rods(const View& view, uint32_t viewAt) {
    const Vec3& eye = view.camera.place.position;
    std::vector<Corner> before;
    corners_.clear();
    for (const world::SeenRod& rod : view.picture.rods) {
        const auto edges = rodEdges(rod.now[0], rod.now[1], eye, rod.width);
        if (!edges) continue;
        const uint32_t colour = (rod.colour >> 16 & 0xff) | (rod.colour & 0xff00) | (rod.colour & 0xff) << 16 | static_cast<uint32_t>(std::lround(kShadowDepth * 255)) << 24;
        const std::vector<Corner> others = std::move(corners_);
        corners_.clear();
        strip(rodEdges(rod.before[0], rod.before[1], eye, rod.width).value_or(*edges), colour);
        before.insert(before.end(), corners_.begin(), corners_.end());
        corners_ = others;
        strip(*edges, colour);
    }
    if (corners_.empty()) return;
    gpu::Device& device = gpu::Get();
    const size_t bytes = corners_.size() * sizeof(Corner);
    gpu::Draw draw;
    gpu::Moving moving;
    std::memcpy(device.Vertices(bytes, sizeof(Corner), moving.before), before.data(), bytes);
    std::memcpy(device.Vertices(bytes, sizeof(Corner), moving.at), corners_.data(), bytes);
    moving.kind = gpu::Moving::Vertices, moving.layout = layout_, moving.stride = sizeof(Corner), moving.inputs = 1;
    moving.bytes = static_cast<uint32_t>(bytes);
    device.Follow(moving);
    draw.program = program_, draw.layout = layout_;
    draw.vertices[0] = gpu::kStream, draw.vertexOffset[0] = moving.at;
    draw.count = static_cast<uint32_t>(corners_.size());
    draw.uniform[0] = viewAt;
    draw.texture[0] = rod_.picture, draw.sampler[0] = rod_.sampler;
    draw.state.cull = gpu::Cull::None;
    device.Add(draw);
}

// HD 0x1ac5b0. The colour word is 0x20000307 in ARGB, with
// surroundings temporarily zero. Both sides use the same mirrored mask.
void Effects::skids(const View& view, uint32_t viewAt) {
    const auto& rows = view.picture.skids;
    if (rows.empty() || !tread_.picture) return;
    auto& device = gpu::Get();
    gpu::Draw own;
    auto& draw = view.skids ? *view.skids : own;
    if (!draw.count) {
        const auto edge = [](const world::SeenSkid::Edge& e) {
            return Edge{AirCorner{e.a, -1, 1 - e.strength}, AirCorner{e.b, 1, 1 - e.strength}};
        };
        constexpr uint32_t colour = 0x20070300;
        corners_.clear();
        corners_.reserve(rows.size() * 6);
        Edge last{};
        for (const auto& row : rows) {
            const auto now = edge(row.now);
            if (!row.first) strip(std::array{last, now}, colour);
            last = now;
        }
        if (corners_.empty()) return;
        draw = airDraw(tread_, false);

        // Only the correcting contact, the prediction or a taper can move.
        // Leave the settled triangles in place at every display fraction.
        gpu::Moving moving;
        moving.kind = gpu::Moving::Vertices, moving.layout = layout_, moving.stride = sizeof(Corner);
        moving.inputs = 1 | 1 << 1;  // position and UV
        moving.at = draw.vertexOffset[0], moving.bytes = 6 * sizeof(Corner);
        const auto changes = [](const world::SeenSkid& row) {
            return std::memcmp(&row.before, &row.now, sizeof(row.now)) != 0;
        };
        bool changed = changes(rows.front());
        for (size_t i = 1; i < rows.size(); ++i) {
            const auto& row = rows[i];
            const bool previousChanged = changed;
            changed = changes(row);
            if (row.first) continue;
            if (previousChanged || changed) {
                corners_.clear();
                strip(std::array{edge(rows[i - 1].before), edge(row.before)}, colour);
                std::memcpy(device.Vertices(moving.bytes, sizeof(Corner), moving.before), corners_.data(), moving.bytes);
                device.Follow(moving);
            }
            moving.at += moving.bytes;
        }
    }
    draw.uniform[0] = viewAt;
    device.Add(draw);
}

void Effects::lines(const View& view, uint32_t viewAt) {
    const Vec3& eye = view.camera.place.position;
    corners_.clear(), ids_.clear();
    for (const world::SeenSpeedLine& line : view.picture.speedLines) {
        if (!lineShows(line, eye)) continue;
        strip(lineEdges(linePoints(line), eye, 0.03125f), lineColour(line));
        ids_.push_back(uint64_t{line.pack} << 32 | line.number);
    }
    triangles(line_, viewAt, keyOf(kLines, view.player, 0), 6 * (kLinePoints - 1));
}

// Between two steps a flash moves with its car and keeps its shape
void Effects::flashes(const View& view, uint32_t viewAt) {
    for (const world::SeenFlash& flash : view.picture.flashes) {
        const Texture ray = texture(*flash.texture);
        const uint32_t colour = colourOf(ray, 0xc0ffffff, view.look);
        corners_.clear(), ids_.clear();
        for (const std::vector<Edge>& edges : flashStrips(flash, view.camera.place.position, flash.pack * 40503 * view.picture.step)) strip(edges, colour);
        const Vec3 back = Vec3(flash.before) - Vec3(flash.from);
        std::vector<Corner> before = corners_;
        for (Corner& c : before) c.at.place = c.at.place + back;
        triangles(ray, viewAt, 0, 0, &before);
    }
}

// The glow and coloured arcs add their light through RGB. Alpha stays zero.
static uint32_t glowColour(uint32_t rgb, float light) {
    const auto channel = [&](uint32_t c) { return static_cast<uint32_t>(static_cast<float>(c & 255) * std::clamp(light, 0.0f, 1.0f)); };
    return channel(rgb) | (channel(rgb >> 8) << 8) | (channel(rgb >> 16) << 16);
}

// They lie a little before what they belong to: HD 0x1ad560, PS2 0x22cc60
void Effects::glows(const View& view, uint32_t viewAt) {
    const Transform& camera = view.camera.place;
    const Vec3& eye = camera.position;
    corners_.clear(), ids_.clear();
    const auto ahead = [&](const world::SeenGlow& glow) { return dot(Vec3(glow.at) - eye, camera.axis[2]); };
    for (const world::SeenGlow& glow : view.picture.glows) {
        if (const float far = ahead(glow); glow.ways || !(far > 1 && far < 64)) continue;
        const Vec3 middle = eye + (Vec3(glow.at) - eye) * 0.75f, x = camera.axis[0] * glow.size, y = camera.axis[1] * glow.size;
        const AirCorner a{middle - x, 0, 0}, b{middle - y, 0, 1}, c{middle + x, 1, 1}, d{middle + y, 1, 0};
        for (const AirCorner& corner : {a, b, c, d, a, c}) corners_.push_back({corner, glowColour(glow.colour, glow.bright)});
        ids_.push_back(glow.number);
    }
    triangles(glow_, viewAt, keyOf(kGlows, view.player, 0), 6);
    corners_.clear(), ids_.clear();
    constexpr size_t kPoints = 16;
    for (const world::SeenGlow& glow : view.picture.glows) {
        if (const float far = ahead(glow); !glow.ways || !(far > 1 && far < 96)) continue;
        const Vec3 middle = eye + (Vec3(glow.at) - eye) * 0.875f;
        std::array<Vec3, kPoints> points;
        for (size_t i = 0; i < 4; i++) {
            const Vec3 way = (*glow.ways)[i], next = i < 3 ? Vec3((*glow.ways)[i + 1]) : Vec3((*glow.ways)[0]) * -1.0f;
            points[2 * i] = way, points[2 * i + 1] = (way + next) * 0.25f;
            points[2 * i + 8] = way * -1.0f, points[2 * i + 9] = points[2 * i + 1] * -1.0f;
        }
        const uint32_t colour = glowColour(glow.colour, glow.bright);
        for (size_t i = 0; i < kPoints; i++) {
            const Vec3 &p = points[i], &q = points[(i + 1) % kPoints];
            const auto inner = [&](const Vec3& v) { return AirCorner{middle + v * 0.625f, 0.5f, 0.5f}; };
            const auto from = [&](const Vec3& v) { return AirCorner{middle + v * (glow.size * 0.5f), 0.25f, 0.125f}; };
            const auto to = [&](const Vec3& v) { return AirCorner{middle + v * glow.size, 0.75f, 0.125f}; };
            for (const AirCorner& corner : {AirCorner{middle, 0.5f, 0.5f}, inner(p), inner(q), from(p), to(p), from(q), from(q), to(p), to(q)}) corners_.push_back({corner, colour});
        }
        ids_.push_back(glow.number);
    }
    triangles(glow_, viewAt, keyOf(kGlows, view.player, 1), 9 * kPoints);
}

void Effects::bolts(const View& view, uint32_t viewAt) {
    for (const world::SeenBolts& seen : view.picture.bolts) {
        const Texture ray = texture(*seen.texture);
        const uint32_t colour = colourOf(ray, 0xc0ffffff, view.look);
        corners_.clear(), ids_.clear();
        for (const std::vector<Edge>& edges : boltStrips(seen, view.camera.place.position, static_cast<float>(view.picture.step) / kStepsPerSecond)) strip(edges, colour);
        const Vec3 back = Vec3(seen.before) - Vec3(seen.from);
        std::vector<Corner> before = corners_;
        for (Corner& c : before) c.at.place = c.at.place + back;
        triangles(ray, viewAt, 0, 0, &before);
    }
}

// PS2 0x22dbd0, 0x22f380 and 0x22eab0. Reconstruct both samples from the same
// directions, including when the first picture we draw has already missed takeoff.
void Effects::stunts(const View& view, uint32_t viewAt) {
    const auto& picture = view.picture;
    if (picture.stunts.empty() && picture.shields.empty()) return;
    const Vec3 eye = view.camera.place.position;
    corners_.clear(), ids_.clear();
    std::vector<Corner> before;
    enum class Part { Bursts, Lines, Shields };
    const auto draw = [&](uint32_t ago, Part part) {
        const auto age = [&](uint32_t born) { return static_cast<float>(std::max(picture.step - born, ago) - ago) / kStepsPerSecond; };
        const auto tint = [](uint32_t rgb, float left) { return rgb | static_cast<uint32_t>(std::clamp(left, 0.f, 1.f) * 255) << 24; };
        const auto add = [&](Vec3 point, uint32_t colour) { corners_.push_back({{point, 0.5f, 0.5f}, colour}); };
        const auto ring = [&](Vec3 centre, Vec3 a, Vec3 b, float inner, uint32_t colour) {
            const Vec3 x = centre + a * inner, y = centre + b * inner;
            add(x, colour), add(y, colour), add(centre + a, colour & 0xffffff);
            add(y, colour), add(centre + a, colour & 0xffffff), add(centre + b, colour & 0xffffff);
        };
        if (part == Part::Bursts) {
            for (const auto& burst : picture.stunts) {
                const Vec3 at = burst.place.position;
                const float distance = length(at - eye);
                if (distance < 1 || distance > 96) continue;
                const auto axes = physics::axesOf(burst.place.turn);
                const Vec3 x = axes[0], y = axes[1];
                const float seconds = age(burst.born), left = 1 - seconds / 0.11666667f;
                const uint32_t colour = tint(burst.boost ? 0x00ff00 : 0xffffff, left);
                world::Random random(burst.seed);
                const auto roll = [&] { return static_cast<float>(random.next()) / 32767.f; };
                for (int side = burst.boost ? -1 : 0; side <= 1; side += 2) {
                    const Vec3 centre = at + y * static_cast<float>(side);
                    std::array<Vec3, 16> tips;
                    float phase = roll() - 1.1780972f;
                    for (size_t i = 0; i < 8; i += 2) {
                        const float a = phase + (2 * roll() - 1) * 0.375f;
                        phase += 0.78539816f;
                        const float radius = 1.5f * (2.5f - 1.75f * left);
                        tips[i] = (x * std::cos(a) + y * std::sin(a)) * radius;
                        tips[i + 8] = tips[i] * -1.f;
                    }
                    for (size_t i = 1; i < tips.size(); i += 2) tips[i] = (tips[i - 1] + tips[(i + 1) % 16]) * 0.25f;
                    for (size_t i = 0; i < tips.size(); i++) {
                        const Vec3 a = tips[i], b = tips[(i + 1) % 16];
                        add(centre, colour), add(centre + a * 0.625f, colour & 0xffffff), add(centre + b * 0.625f, colour & 0xffffff);
                        ring(centre, a, b, 0.5f, colour);
                    }
                }
                if (burst.boost) {
                    const float air = 1 - seconds / 0.075f;
                    const auto rim = [&](int i) {
                        const float a = static_cast<float>(i) * 0.19634954f;
                        return (x * std::cos(a) + y * std::sin(a)) * (5 * (1.5f - air));
                    };
                    for (int i = 0; i < 32; i++) ring(at, rim(i), rim(i + 1), 0.875f, tint(0xffffff, air));
                }
            }
        } else {
            // HD 0x28e2a0 sets RGB 00 80 ff. 0x1ade50 scales each
            // channel and 0x1ae278 selects the glow at 0x6c3bdc.
            const float strength = (50 + 24 * picture.pulseStrength[ago]) / 128;
            std::array<Edge, 12> edges;
            for (const auto& arc : picture.shields) {
                if (arc.white != (part == Part::Lines)) continue;
                const auto time = shieldTime(picture.step, arc.born, arc.seconds, ago, view.look.hdLighting);
                const size_t count = shieldEdges(edges, arc, view.camera, view.aspect, time);
                strip({edges.data(), count}, arc.white ? tint(0xffffff, strength * time.left) : glowColour(0xff8000, strength * time.left));  // PS2 0x22deb0
            }
        }
    };
    for (Part part : {Part::Bursts, Part::Lines, Part::Shields}) {
        corners_.clear(), before.clear();
        draw(1, part);
        corners_.swap(before);
        draw(0, part);
        triangles(part == Part::Shields ? glow_ : line_, viewAt, 0, 0, &before, true);
    }
}

void Effects::suctions(const View& view, uint32_t viewAt) {
    if (view.picture.suctions.empty()) return;
    const Vec3& eye = view.camera.place.position;
    std::vector<Corner> before;
    corners_.clear(), ids_.clear();
    for (const world::SeenSuction& seen : view.picture.suctions) {
        const auto lines = suctionLines(seen, static_cast<float>(view.picture.step) / kStepsPerSecond, 1.0f / kStepsPerSecond);
        for (const SuctionLine& line : lines) strip(lineEdges(line.now, eye, 0.03125f), line.colour);
        corners_.swap(before);
        for (const SuctionLine& line : lines) strip(lineEdges(line.before, eye, 0.03125f), line.colour);
        corners_.swap(before);
    }
    triangles(line_, viewAt, 0, 0, &before);
}

void Effects::saws(const View& view, uint32_t viewAt) {
    if (view.picture.saws.empty()) return;
    const Vec3& eye = view.camera.place.position;
    std::vector<Corner> before;
    corners_.clear(), ids_.clear();
    for (const world::SeenSaw& seen : view.picture.saws) {
        const auto lines = sawLines(seen, eye, static_cast<float>(view.picture.step) / kStepsPerSecond, 1.0f / kStepsPerSecond);
        for (const SawLine& line : lines) strip(lineEdges(line.now, eye, 0.03125f), line.colour);
        corners_.swap(before);
        for (const SawLine& line : lines) strip(lineEdges(line.before, eye, 0.03125f), line.colour);
        corners_.swap(before);
    }
    triangles(line_, viewAt, 0, 0, &before);
}

// Those of one ray are one draw
void Effects::rings(const View& view, uint32_t viewAt) {
    const std::vector<world::SeenRing>& all = view.picture.rings;
    for (size_t i = 0; i < all.size();) {
        const Texture ray = texture(*all[i].texture);
        const uint32_t colour = colourOf(ray, 0xffffffff, view.look), pack = all[i].pack;
        corners_.clear(), ids_.clear();
        for (; i < all.size() && all[i].pack == pack; i++) {
            strip(ringEdges(all[i]), colour);
            ids_.push_back(all[i].number);
        }
        triangles(ray, viewAt, keyOf(kRings, view.player, pack), 6 * (std::tuple_size_v<RingEdges> - 1));
    }
}

void Effects::whirls(const View& view, uint32_t viewAt) {
    for (const world::SeenWhirl& whirl : view.picture.whirls) {
        const auto on = std::ranges::find(view.things, whirl.pack, &Posed::number);
        if (on == view.things.end()) continue;
        const auto bent = std::ranges::find(on->bends, whirl.frame, &Bent::frame);
        if (bent == on->bends.end()) continue;
        const Texture wind = texture(*whirl.texture);
        const uint32_t colour = colourOf(wind, 0xffffffff, view.look);
        const auto bands = [&](const Bend& bend, float time) {
            corners_.clear(), ids_.clear();
            for (const auto& edges : whirlBands(bend, time, whirl.time)) strip(edges, colour);
            return corners_;
        };
        const std::vector<Corner> before = bands(bent->before, whirl.time - 1.0f / kStepsPerSecond);
        bands(bent->now, whirl.time);
        triangles(wind, viewAt, 0, 0, &before);
    }
}

void Effects::ghosts(const View& view, uint32_t viewAt) {
    for (const world::SeenGhost& ghost : view.picture.ghosts) {
        if (std::ranges::find(ghost.cameras, view.player) == ghost.cameras.end()) continue;
        const auto on = std::ranges::find(view.things, ghost.pack, &Posed::number);
        if (on == view.things.end()) continue;
        const std::vector<GhostPoint> path = ghostPath(*ghost.path);
        if (path.size() < 2) continue;
        const Texture picture = texture(*ghost.texture);
        const Vec3& place = on->frames.at(ghost.frame).position;
        const auto at = [&](float life, const Camera& camera) {
            const uint32_t own = ghostShade(life);
            corners_.clear(), ids_.clear();
            strip(ghostStrip(path, place, life, camera), colourOf(picture, 0xff000000 | own << 16 | own << 8 | own, view.look));
            return corners_;
        };
        // It hangs before the camera: with where that was, else it would shake in the pictures between two steps
        Camera then = view.camera;
        if (view.player < view.picture.cameras.size()) {
            world::SeenCamera seen = view.picture.cameras[view.player];
            seen.place = seen.before;
            then.place = cameraOf(seen, view.camera.view).place;
        }
        const std::vector<Corner> before = at(ghost.before, then);
        at(ghost.life, view.camera);
        triangles(picture, viewAt, 0, 0, &before);
    }
}

void Effects::beams(const View& view, uint32_t viewAt) {
    for (const world::SeenBeam& beam : view.picture.beams) {
        const Texture ray = texture(*beam.texture);
        const uint32_t colour = colourOf(ray, 0xffffffff, view.look);
        corners_.clear(), ids_.clear();
        for (const world::SeenBeam::Ring& ring : beam.rings) {
            strip(beamEdges(beam, ring), colour);
            ids_.push_back(static_cast<uint64_t>(std::lround(ring.since * kStepsPerSecond)));
        }
        triangles(ray, viewAt, keyOf(kBeams, view.player, beam.maker), 6 * (std::tuple_size_v<RingEdges> - 1));
    }
}

void Effects::fumes(const View& view, uint32_t viewAt) {
    corners_.clear(), ids_.clear();
    for (const world::SeenFume& fume : view.picture.fumes) {
        const std::optional<FumeLines> seen = fumeLines(fume, view.camera);
        if (!seen) continue;
        for (const auto& line : seen->lines) strip(lineEdges(line, view.camera.place.position, seen->width), seen->colour);
        ids_.push_back(uint64_t{fume.pack} << 32 | fume.until);
    }
    triangles(line_, viewAt, keyOf(kFumes, view.player, 0), 4 * 6 * 2);
}

// 0x113300. The original leaves out a sprite whose own place is farther beside the picture than its +48, whatever its particles do; here none is
void Effects::sprites(const View& view, pita::TextureLook::Blend blend, uint32_t viewAt) {
    if (view.picture.sprites.empty()) return;
    const auto word = [](const std::array<float, 4>& colour) {
        uint32_t out = 0;
        for (uint32_t i = 0; i < 4; i++) out |= static_cast<uint32_t>(std::nearbyint(std::clamp(colour[i] * 255, 0.0f, 255.0f))) << (8 * i);
        return out;
    };
    // One draw for each picture, in the order in which they come (0x1131a0)
    struct Group {
        Texture texture;
        std::vector<Corner> corners;
        std::vector<uint64_t> ids;
    };
    std::vector<Group> groups;
    std::vector<AirCorner> shape;
    std::vector<SpriteSpot> spots;
    for (const world::SeenSprite& seen : view.picture.sprites) {
        const auto on = std::ranges::find(view.things, seen.pack, &Posed::number);
        if (on == view.things.end() || seen.frame >= on->frames.size()) continue;
        const pita::Object* own = pita::spriteTexture(*on->pack, *seen.sprite);
        if (!own) continue;
        const pita::Object& object = *own;
        if (pita::textureLook(object).blend() != blend) continue;
        const pita::SpriteLook sprite = pita::spriteLook(*seen.sprite);
        const auto kind = static_cast<SpriteKind>(sprite.kind);
        if (kind == SpriteKind::OnScreen) continue;  // of the films
        // 0x129df0: the pack ends at this distance
        if (dot(on->middle - view.camera.place.position, view.camera.place.axis[2]) - sprite.nearer >= on->pack->distances.end) continue;
        const Texture picture = texture(object);
        if (!picture.picture) continue;
        shape.clear(), spots.clear();
        for (const auto& particle : seen.particles) spots.push_back({particle.now, particle.speed});
        const SpriteForm form{kind, valueOf(sprite.width, *on, view.look), valueOf(sprite.height, *on, view.look), seen.pack * 0x9e3779b1u + seen.frame};
        spriteCorners(shape, form, on->frames[seen.frame], spots, view.camera);
        if (shape.empty()) continue;
        // Brightness and cover count twice: for the colour of the corners (0x1136c8), then again when that is drawn
        const pita::TextureLook& look = picture.look;
        const float bright = valueOf(look.brightness, *on, view.look), cover = valueOf(look.cover, *on, view.look);
        const uint32_t colour = colourOf(picture, word({look.light[0] * bright, look.light[1] * bright, look.light[2] * bright, cover}), bright, cover, {});
        auto group = std::ranges::find_if(groups, [&](const Group& g) { return g.texture.picture == picture.picture && g.texture.look.flags == look.flags; });
        if (group == groups.end()) group = groups.insert(groups.end(), Group{picture, {}, {}});
        // Two sprites can share a frame and texture (dwSplashSprite). Follow each by
        // its object number in the pack until it gets new particles or the pack jumps.
        const auto spriteAt = static_cast<uint32_t>(seen.sprite - on->pack->objects.data());
        const uint64_t set = (uint64_t{seen.pack} << 32 | spriteAt) * 0x9e3779b97f4a7c15u + (uint64_t{on->jumps} << 32 | seen.filled);
        for (size_t i = 0; i < shape.size(); i++) {
            group->corners.push_back({shape[i], colour});
            if (i % 3 == 0) group->ids.push_back((set ^ set >> 29) * 0xbf58476d1ce4e5b9u + i / 3);
        }
    }
    for (Group& group : groups) {
        corners_.swap(group.corners), ids_.swap(group.ids);
        triangles(group.texture, viewAt, keyOf(kSprites, view.player, static_cast<uint32_t>(group.texture.picture) << 8 | group.texture.look.flags >> 24), 3);
    }
}

void Effects::fog(const View& view, const world::SeenFog& seen, uint32_t viewAt) {
    if (view.player >= seen.views.size()) return;
    const Texture mist = texture(*seen.texture);
    for (const FogRing& ring : fogRings(seen.views[view.player], view.camera.place.position, static_cast<float>(view.picture.step) / kStepsPerSecond)) {
        corners_.clear(), ids_.clear();
        strip(ring.edges, colourOf(mist, ring.alpha << 24 | 0xffffff, view.look));
        triangles(mist, viewAt, keyOf(kFog, view.player, static_cast<uint32_t>(ring.speed)));
    }
}

void Effects::rain(const View& view, const world::SeenRain& seen, uint32_t viewAt) {
    const Texture wet = texture(*seen.texture);
    const uint32_t colour = colourOf(wet, 0xff808080, view.look);
    const world::SeenRain::View own = view.player < seen.views.size() ? seen.views[view.player] : world::SeenRain::View{};
    corners_.clear(), ids_.clear(), drops_.clear();
    rainDrops(drops_, own.level, view.picture.ticks, view.camera, view.aspect);
    for (const RainDrop& drop : drops_) {
        for (const AirCorner& c : drop.corners) corners_.push_back({c, colour});
        ids_.push_back(drop.number);
    }
    triangles(wet, viewAt, keyOf(kRain, view.player, 0), 3);
    if (!own.splashes) return;
    corners_.clear(), ids_.clear();
    for (const AirCorner& c : rainSplash(own)) corners_.push_back({c, colour});
    triangles(wet, viewAt, keyOf(kSplash, view.player, own.number));
}

}  // namespace rerun::view

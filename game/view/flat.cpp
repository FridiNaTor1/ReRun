#include "view/flat.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "art/drawing.h"
#include "io/text.h"
#include "view/scene.h"

namespace rerun::view {
namespace {

constexpr uint32_t kFlatVertex[] = {
#include "flat.vert.inc"
};
constexpr uint32_t kFlatFragment[] = {
#include "flat.frag.inc"
};

constexpr uint32_t kBadgeFragment[] = {
#include "badge.frag.inc"
};

}  // namespace

Flat::Flat(const Disc& disc) : disc_(disc) {
    gpu::ProgramInfo program;
    program.name = "flat";
    program.vertex = kFlatVertex, program.vertexBytes = sizeof kFlatVertex;
    program.fragment = kFlatFragment, program.fragmentBytes = sizeof kFlatFragment;
    program.inputs = {gpu::Missing::Zero, gpu::Missing::Zero};
    program_ = gpu::Get().CreateProgram(program);
    program.name = "badge";
    program.fragment = kBadgeFragment, program.fragmentBytes = sizeof kBadgeFragment;
    badge_ = gpu::Get().CreateProgram(program);
    layout_ = gpu::Get().Layout(cornerLayout());
    Image white;
    white.levels.push_back({1, 1, {255, 255, 255, 255}});
    white_ = keep("", white);
}

Flat::~Flat() {
    for (const auto& [name, picture] : drawings_) gpu::Get().DestroyTexture(picture.texture);
    for (const auto& [name, picture] : pictures_) gpu::Get().DestroyTexture(picture.texture);
}

const Picture& Flat::keep(const std::string& key, const Image& image) {
    Picture& out = pictures_[key];
    out = {uploadPicture(image, key), static_cast<float>(image.width()), static_cast<float>(image.height())};
    return out;
}

// Reuse the mip chain across small resizes. Keep one resolution per drawing.
void Flat::pictureHeight(int pixels) {
    constexpr int sizes[] = {480, 720, 960, 1080, 1440, 2160};
    const int height = *std::lower_bound(std::begin(sizes), std::end(sizes) - 1, pixels);
    if (height == height_) return;
    for (const auto& [name, picture] : drawings_) gpu::Get().DestroyTexture(picture.texture);
    drawings_.clear();
    height_ = height;
}

const Picture* Flat::drawing(std::string_view name) {
    if (name.empty()) return nullptr;
    struct Source {
        std::string_view name;
        int width, height;
        std::string_view svg;
    };
    static constexpr Source sources[] = {
#include "drawings.inc"
    };
    const std::string key = lowerText(name);
    if (const auto found = drawings_.find(key); found != drawings_.end()) return &found->second;
    for (const Source& source : sources) {
        if (source.name != key) continue;
        const auto pixels = [this](int size) { return static_cast<uint32_t>((size * height_ + 479) / 480); };
        const auto svg = art::readDrawing(source.svg);
        const auto image = art::render(svg, pixels(source.width), pixels(source.height));
        // Layout and cropping still use the source dimensions.
        return &drawings_.emplace(key, Picture{uploadPicture(image, key), svg.width, svg.height}).first->second;
    }
    return nullptr;
}

const Picture& Flat::picture(const std::string& path) {
    if (const auto* art = drawing(baseName(path))) return *art;
    const auto found = pictures_.find(path);
    if (found != pictures_.end()) return found->second;
    // The profile and film lists share this placeholder, also used before
    // the player has picked an icon for the save.
    if (path == "piLaunch\\SaveGameLogo.tga" && disc_.layout() != pita::Layout::Xbox) {
        const char* file = disc_.layout() == pita::Layout::HD ? "pilaunch/savegamelogo.gtf" : "PILAUNCH/SAVEGA~1.DDS";
        return keep(path, readImage(file, disc_.read(file)));
    }
    if (disc_.later() && disc_.path(path).empty()) {  // what only the later version has: the pictures of Boss Bash
        const Disc& later = *disc_.later();
        return keep(path, path.ends_with(".psm") ? readPsmp(later.read(path)) : readImage(path, later.read(path)));
    }
    // PS2 loading screens are loose files. Its font sheets live in the small archive.
    if (disc_.layout() == pita::Layout::Overdrive && path.ends_with(".psm") && disc_.path(path).empty())
        return keep(path, readPsmp(disc_.setting(path)));
    return keep(path, readImage(path, disc_.read(path)));
}

const Picture* Flat::texture(const LevelData& data, const std::string& name) {
    // The arenas' icons stay the disc's; the drawing of Boss Bash's is for the Xbox version, which has none
    const bool icon = name.starts_with("shelllvlsel-icon-");
    if (const auto* art = icon ? nullptr : drawing(name)) return art;
    if (const auto found = pictures_.find(name); found != pictures_.end()) return &found->second;
    const std::optional<Image> image = data.flatTexture(name);
    if (!image) return icon ? drawing(name) : nullptr;
    return &keep(name, *image);
}

void Flat::triangles(const Corner* corners, size_t count, gpu::Handle texture, const Colour& colour, bool add, int width, int height,
                     bool repeat, uint64_t key, bool solid) {
    if (!count) return;
    gpu::Device& device = gpu::Get();
    gpu::Draw draw;
    uint32_t offset = 0;
    std::memcpy(device.Vertices(count * sizeof(Corner), sizeof(Corner), offset), corners, count * sizeof(Corner));
    if (key) {
        gpu::Moving moving;
        moving.key = key, moving.kind = gpu::Moving::Vertices, moving.layout = layout_, moving.stride = sizeof(Corner);
        moving.at = offset, moving.bytes = static_cast<uint32_t>(count * sizeof(Corner));
        moving.inputs = 1;
        // Ours: farther than a tenth of the picture in one step, all at once, is another place (a car that starts again), not a way
        moving.leap = static_cast<float>(height) * 0.1f;
        device.Follow(moving);
    }
    const std::array<float, 4> target{2.0f / static_cast<float>(width), -2.0f / static_cast<float>(height), -1, 1};
    draw.program = program_, draw.layout = layout_;
    draw.vertices[0] = gpu::kStream, draw.vertexOffset[0] = offset;
    draw.count = static_cast<uint32_t>(count);
    draw.uniform[0] = device.Uniform(&target, sizeof target);
    draw.uniform[2] = device.Uniform(&colour, sizeof colour);
    draw.texture[0] = texture;
    gpu::Sampler sampler;
    if (!repeat) sampler.u = sampler.v = gpu::Address::Clamp;
    draw.sampler[0] = sampler.Key();
    draw.state.blend = !solid;
    draw.state.source = gpu::Factor::SrcAlpha, draw.state.destination = add ? gpu::Factor::One : gpu::Factor::InvSrcAlpha;
    draw.state.depthTest = draw.state.depthWrite = 0;
    draw.state.cull = gpu::Cull::None;
    device.Add(draw);
}

void Flat::draw(const Picture& picture, const Box& box, const Style& style, int width, int height) {
    const float c = std::cos(style.turn), s = std::sin(style.turn);
    const auto corner = [&](float right, float down) {
        const float x = (right - 0.5f) * box.width, y = (down - 0.5f) * box.height;
        return Corner{box.x + box.width / 2 + x * c - y * s, box.y + box.height / 2 + x * s + y * c,
                      style.part.x + right * style.part.width, style.part.y + down * style.part.height};
    };
    const Corner a = corner(0, 0), b = corner(1, 0), d = corner(0, 1), e = corner(1, 1);
    const Corner corners[] = {a, b, e, a, e, d};
    triangles(corners, std::size(corners), picture.texture, style.colour, style.add, width, height, style.repeat, style.key, style.solid);
}

void Flat::badge(const Box& box, float border, const Colour& tint, Symbol symbol, int width, int height) {
    // An extra pixel around the control keeps the outermost antialias samples inside the quad.
    const float x = box.width / 2, y = box.height / 2;
    const auto point = [&](float dx, float dy) { return Corner{box.x + x + dx, box.y + y + dy, dx, dy}; };
    const Corner a = point(-x-1, -y-1), b = point(x+1, -y-1), c = point(x+1, y+1), d = point(-x-1, y+1);
    const Corner corners[]{a, b, c, a, c, d};
    const std::array<float, 4> target{2.0f / static_cast<float>(width), -2.0f / static_cast<float>(height), -1, 1};
    const std::array<Colour, 2> params{tint, Colour{x, y, border, static_cast<float>(symbol)}};
    gpu::Device& device = gpu::Get();
    gpu::Draw draw;
    draw.program = badge_, draw.layout = layout_, draw.vertices[0] = gpu::kStream;
    std::memcpy(device.Vertices(sizeof corners, sizeof(Corner), draw.vertexOffset[0]), corners, sizeof corners);
    draw.count = std::size(corners);
    draw.uniform[0] = device.Uniform(&target, sizeof target);
    draw.uniform[2] = device.Uniform(&params, sizeof params);
    draw.state.blend = true;
    draw.state.source = gpu::Factor::SrcAlpha, draw.state.destination = gpu::Factor::InvSrcAlpha;
    draw.state.depthTest = draw.state.depthWrite = 0;
    draw.state.cull = gpu::Cull::None;
    device.Add(draw);
}

void Flat::fill(const Box& box, const Colour& colour, int width, int height, float turn, uint64_t key) {
    Style style;
    style.colour = colour, style.turn = turn, style.key = key;
    draw(white_, box, style, width, height);
}

}  // namespace rerun::view

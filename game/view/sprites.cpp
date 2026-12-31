#include "view/sprites.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>

#include "pita/parts.h"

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

struct Corner {
    Vec3 place;
    std::array<float, 2> uv;
    std::array<uint8_t, 4> colour;
};
static_assert(sizeof(Corner) == 24);

constexpr uint8_t kLastInWorld = 5;  // of the kinds

// A number of a file that may be a signal: of the pack's own 1 to 4, 5 its life, or of the world
float value(uint32_t bits, const world::SeenPack& pack, const Scene::Look& look) {
    const uint32_t signal = pita::signalNumber(bits);
    if (signal && signal <= pack.signals.size()) return pack.signals[signal - 1];
    return signal == pack.signals.size() + 1 ? pack.life : worldValue(bits, look);
}

uint8_t byteOf(float v) { return static_cast<uint8_t>(std::nearbyint(std::clamp(v, 0.0f, 1.0f) * 255)); }

}  // namespace

Sprites::Sprites() {
    gpu::Device& device = gpu::Get();
    gpu::ProgramInfo program;
    program.name = "sprites";
    program.vertex = kAirVertex, program.vertexBytes = sizeof kAirVertex;
    program.fragment = kAirFragment, program.fragmentBytes = sizeof kAirFragment;
    program.inputs = {gpu::Missing::Zero, gpu::Missing::Zero, gpu::Missing::One};
    program_ = device.CreateProgram(program);
    program.name = "sprites in pencil", program.fragment = kPencilFragment, program.fragmentBytes = sizeof kPencilFragment;
    pencil_ = device.CreateProgram(program);
    gpu::VertexLayout layout;
    layout.stride = {sizeof(Corner), 0};
    layout.Add(0, 0, gpu::Attribute::Float3, offsetof(Corner, place));
    layout.Add(1, 0, gpu::Attribute::Float2, offsetof(Corner, uv));
    layout.Add(2, 0, gpu::Attribute::Unorm8x4, offsetof(Corner, colour));
    layout_ = device.Layout(layout);
}

Sprites::~Sprites() {
    for (const auto& [sprite, texture] : textures_)
        if (texture.picture) gpu::Get().DestroyTexture(texture.picture);
}

void Sprites::use(const LevelData& data) {
    data_ = &data, missing_ = 0;
    for (const auto& [sprite, texture] : textures_)
        if (texture.picture) gpu::Get().DestroyTexture(texture.picture);
    textures_.clear();
}

const Sprites::Texture& Sprites::texture(const pita::Object& sprite, const pita::Pack& pack) {
    const auto [at, fresh] = textures_.try_emplace(&sprite);
    if (!fresh) return at->second;
    const pita::Object* own = pita::spriteTexture(pack, sprite);
    if (!own) return at->second;
    at->second.look = pita::textureLook(*own);
    if (const std::optional<Image> image = data_->texture(at->second.look.file)) at->second.picture = uploadPicture(*image, at->second.look.file);
    else missing_++;
    return at->second;
}

void Sprites::onScreen(const world::Picture& picture, const Scene::Look& look, int width, int height) {
    using Blend = pita::TextureLook::Blend;
    gpu::Device& device = gpu::Get();
    for (const world::SeenSprite& seen : picture.sprites) {
        const pita::Object& sprite = *seen.sprite;
        const pita::SpriteLook form = pita::spriteLook(sprite);
        if (form.kind <= kLastInWorld || seen.particles.empty()) continue;
        const auto holder = std::ranges::find(picture.packs, seen.pack, &world::SeenPack::number);
        if (holder == picture.packs.end() || holder->hidden) continue;
        const world::SeenPack& pack = *holder;
        const Texture& texture = this->texture(sprite, *pack.pack);
        const float wide = value(form.width, pack, look), high = value(form.height, pack, look);
        if (!texture.picture || wide <= 0 || high <= 0) continue;

        // From -1 to 1 over the picture: the function's own place goes to the left and up
        const Vec3 place(seen.particles.front().now);
        const float narrower = 4.0f * static_cast<float>(height) / (3.0f * static_cast<float>(width));
        const float strength = value(texture.look.brightness, pack, look);
        const std::array<uint8_t, 4> colour{byteOf(texture.look.light[0] * strength), byteOf(texture.look.light[1] * strength), byteOf(texture.look.light[2] * strength),
                                            byteOf(value(texture.look.cover, pack, look))};
        const auto corner = [&](float right, float up) {
            return Corner{{(right * wide - place[1]) * narrower, up * high + place[2], 0.5f}, {(right + 1) / 2, (1 - up) / 2}, colour};
        };
        const Corner a = corner(-1, 1), b = corner(1, 1), c = corner(1, -1), d = corner(-1, -1);
        const Corner corners[] = {a, b, c, a, c, d};
        constexpr std::array<float, 16> kAsItIs{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        gpu::Draw draw;
        uint32_t offset = 0;
        std::memcpy(device.Vertices(sizeof corners, sizeof(Corner), offset), corners, sizeof corners);
        draw.program = program_, draw.layout = layout_;
        draw.vertices[0] = gpu::kStream, draw.vertexOffset[0] = offset;
        draw.count = static_cast<uint32_t>(std::size(corners));
        draw.uniform[0] = device.Uniform(kAsItIs.data(), sizeof kAsItIs);
        draw.texture[0] = texture.picture, draw.sampler[0] = samplerOf(texture.look).Key();
        const Blend blend = texture.look.blend();
        draw.state.blend = blend != Blend::None;
        if (draw.state.blend) {
            draw.state.source = blend == Blend::Add ? gpu::Factor::One : gpu::Factor::SrcAlpha;
            draw.state.destination = blend == Blend::Add && !texture.look.hasOwnAlpha() ? gpu::Factor::One : gpu::Factor::InvSrcAlpha;
        }
        draw.state.writeMask = 7;
        draw.state.depthTest = draw.state.depthWrite = 0;
        draw.state.cull = gpu::Cull::None;
        if (look.drawing == Drawing::Pencil) draw.program = pencil_, pencilInAir(draw, blend == Blend::Add);
        device.Add(draw);
    }
}

}  // namespace rerun::view

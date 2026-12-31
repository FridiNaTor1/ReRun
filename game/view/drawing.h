#pragma once
// The three looks that the game's menu has (0x160d0, 0x160f0, 0x160e0), and what Pencil needs to draw: white paper, grey strokes
#include <array>
#include <cstdint>

#include "render/gpu.h"

namespace rerun::view {

enum class Drawing : uint8_t { Cartoon, Plastic, Pencil };

// 0x2aa338: how much of a colour's red, green and blue the pencil takes
constexpr std::array<float, 3> kPencilTakes{0.15f, 0.29f, 0.08f};
constexpr uint32_t kPaper = 0xffffffff;       // 0x15fc10: behind everything
constexpr int8_t kPencilSharper = -16;        // 0x2aa334: strokes come from the next larger size of a picture (sixteenths)
constexpr float kPencilStrong = 0.7f, kPencilWeak = 0.3f;  // 0x125fe0: what is mixed or added without a picture stays between them, or below

// 0x16c750: a cube map with the direction itself in each place. The alpha goes by the size that is taken: the farther away a thing is or the more
// it bends, the more of its shape is drawn
gpu::Handle makePencilDirections();

// What has no light and is mixed with or added to the picture (PS_BWTex): grey, `gain` times and `lift` more. Added means that it makes the paper darker (0x123750)
struct PencilGrey {
    float gain = 1, lift = 0.25f;
};
PencilGrey pencilGrey(bool added);
void pencilBlend(gpu::State& state, bool added);
// The same for a draw with shaders/air_pencil.frag, whose blending, texture and sampler are set already
void pencilInAir(gpu::Draw& draw, bool added);

}  // namespace rerun::view

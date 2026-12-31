#include "view/drawing.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace rerun::view {

gpu::Handle makePencilDirections() {
    constexpr int kWide = 64;
    constexpr std::array<float, 6> kCover{0, 0, 0.2f, 0.4f, 0.6f, 0.6f};  // of each size (0x124ab0)
    gpu::TextureInfo info;
    info.width = info.height = kWide, info.levels = static_cast<int>(kCover.size());
    info.shape = gpu::Shape::Cube;
    std::vector<uint8_t> pixels;
    for (int face = 0; face < 6; face++) {
        std::vector<std::array<float, 3>> now;
        for (int y = 0; y < kWide; y++)
            for (int x = 0; x < kWide; x++) {
                const float u = 2 * static_cast<float>(x) / (kWide - 1) - 1, v = 2 * static_cast<float>(y) / (kWide - 1) - 1;
                const std::array<std::array<float, 3>, 6> ways{{{1, -v, -u}, {-1, -v, u}, {u, 1, v}, {u, -1, -v}, {u, -v, 1}, {-u, -v, -1}}};
                const auto& way = ways[static_cast<size_t>(face)];
                const float size = std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
                now.push_back({std::nearbyint((way[0] / size + 1) * 127), std::nearbyint((way[1] / size + 1) * 127), std::nearbyint((way[2] / size + 1) * 127)});
            }
        size_t wide = kWide;
        for (const float cover : kCover) {
            for (const auto& c : now) {
                for (const float v : c) pixels.push_back(static_cast<uint8_t>(std::nearbyint(v)));
                pixels.push_back(static_cast<uint8_t>(std::nearbyint(cover * 255)));
            }
            wide /= 2;
            std::vector<std::array<float, 3>> next;
            for (size_t y = 0; y < wide; y++)
                for (size_t x = 0; x < wide; x++) {
                    const size_t at = y * 2 * wide * 2 + x * 2;
                    auto& c = next.emplace_back();
                    for (size_t i = 0; i < 3; i++) c[i] = (now[at][i] + now[at + 1][i] + now[at + 2 * wide][i] + now[at + 2 * wide + 1][i]) / 4;
                }
            now = std::move(next);
        }
    }
    return gpu::Get().CreateTexture(info, pixels.data(), "pencil's directions");
}

PencilGrey pencilGrey(bool added) { return added ? PencilGrey{0.75f, 0} : PencilGrey{}; }

void pencilBlend(gpu::State& state, bool added) {
    if (!added) return;
    state.blendOp = gpu::BlendOp::ReverseSubtract;
    state.source = gpu::Factor::SrcAlpha, state.destination = gpu::Factor::One;
}

void pencilInAir(gpu::Draw& draw, bool added) {
    const PencilGrey grey = pencilGrey(added);
    const std::array<float, 4> block{grey.gain, grey.lift, draw.state.blend ? 0.0f : 1.0f, 0};
    draw.uniform[2] = gpu::Get().Uniform(&block, sizeof block);
    pencilBlend(draw.state, added);
    gpu::Sampler sampler = gpu::Sampler::FromKey(draw.sampler[0]);
    sampler.lodBias = kPencilSharper;
    draw.sampler[0] = sampler.Key();
}

}  // namespace rerun::view

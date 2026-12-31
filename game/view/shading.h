#pragma once

#include <algorithm>
#include <initializer_list>

#include "formats/image.h"

namespace rerun::view {

// PS2 0x23b580. Texture modulation has unity at 128. A flat colour
// uses twice the range, with a higher ceiling only on unlit parts.
// Only a signal at +30 changes the base before saturation.
inline float overdriveLight(float own, float signal, bool lit, bool textured) {
    const float scale = textured ? 128.0f : 256.0f;
    const float ceiling = lit || textured ? 168.0f : 252.0f;
    return std::clamp((own * 0.625f + 0.625f) * scale * signal, 0.0f, ceiling);
}

// HD Europe 0x1d8018–0x1d8068. Only Toon gets the brightness and
// contrast controls. Both programs multiply by the texel afterwards.
inline constexpr float kHDContrast = 1.5f, kHDFilmContrast = 0.8f;  // 0x4b9360; 0x315e88 while a film plays
inline float hdLight(float own, float strength, bool lit, float contrast = kHDContrast) {
    return (lit ? 0.7f + contrast * own : own) * strength;
}

// PS2 has no global ramps. Fit the Xbox USA channel gains in runs
// of constant slope, retaining the integer rounding in each run.
// PICTURE.md describes the measurements and the HD transfer.
inline Image shadingRamp(bool plastic, bool hd) {
    struct Run {
        int start, base, rise, span = 1, bias = 0;
    };
    const auto intensity = [](int i, std::initializer_list<Run> runs) {
        auto run = *runs.begin();
        for (const auto& next : runs) {
            if (next.start > i) break;
            run = next;
        }
        return run.base + (run.rise * (i - run.start) + run.bias) / run.span;
    };
    const auto channel = [&](int value) -> uint8_t {
        if (!hd) return static_cast<uint8_t>(value);
        if (plastic) return static_cast<uint8_t>((198 * value + 127) / 255);
        // Transfer by input intensity, independently for R, G and B.
        return static_cast<uint8_t>(intensity(value, {
            {39, 107, 0}, {110, 166, 1, 2, 1}, {113, 170, 1, 2}, {119, 175, 0},
            {150, 199, 1, 2}, {155, 203, 1, 2}, {159, 207, 1}}));
    };
    Image image;
    image.hasAlpha = true;
    image.levels.push_back({64, 1, {}});
    auto& pixels = image.levels.front().rgba;
    pixels.reserve(64 * 4);
    for (int i = 0; i < 64; ++i) {
        if (plastic) {
            const uint8_t grey = channel(intensity(i, {
                {0, 25, 1, 3, 1}, {5, 28, 0}, {8, 28, 1, 2}, {14, 32, 0}, {16, 33, 3, 2}, {19, 37, 1, 3, 2},
                {24, 43, 1}, {27, 45, 3, 2, 1}, {30, 49, 6}, {32, 60, 15}, {34, 94, 16}, {36, 125, 5},
                {38, 136, 4}, {40, 147, 7, 2, 1}, {44, 164, 5}, {47, 176, 7}, {49, 186, 4}, {52, 198, 6},
                {54, 206, 9}, {56, 215, 5}, {59, 229, 7, 2, 1}}));
            const int shadow = intensity(i, {{0, 0, 0}, {14, 35, 0}, {15, 0, 0}, {32, 6, 21}, {34, 62, 29},
                                             {36, 108, 10}, {38, 125, 3}, {39, 128, 0}});
            pixels.insert(pixels.end(), {grey, grey, grey, static_cast<uint8_t>(shadow)});
        } else {
            const int red = intensity(i, {{0, 39, 0}, {38, 110, 0}, {41, 112, 1, 2}, {44, 113, 2},
                                          {46, 114, 1}, {51, 117, 1}, {55, 120, 0}, {56, 150, 0}, {57, 150, 9, 5}});
            const int green = intensity(i, {{0, 39, 0}, {38, 110, 1}, {40, 110, 0}, {41, 112, 0},
                                            {44, 114, 2, 3}, {48, 116, 3, 4}, {55, 120, 0}, {56, 150, 0}, {57, 150, 9, 5}});
            const int blue = intensity(i, {{0, 39, 0}, {38, 110, 1, 2}, {42, 112, 4, 7, 6}, {52, 118, 2},
                                           {54, 119, 0}, {55, 120, 0}, {56, 150, 0}, {57, 150, 7, 4, 1}});
            pixels.insert(pixels.end(), {channel(red), channel(green), channel(blue), static_cast<uint8_t>(i < 38 ? 0 : 128)});
        }
    }
    return image;
}

}  // namespace rerun::view

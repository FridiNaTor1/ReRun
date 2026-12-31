#pragma once
// The fonts, and a texture with the distance to every letter's edge: sharp at any size, turned or bent, and with an edge of any width around it. Each of its
// four channels holds letters of its own. Letters come in when they are first used.
#include <cstdint>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "paint.h"

struct stbtt_fontinfo;

namespace rerun::ui {

uint32_t nextLetter(std::string_view& text);  // takes one of UTF-8 away; U+FFFD for what is none

class Letters {
public:
    Letters();
    ~Letters();

    static constexpr int kSize = 64;      // pixels a letter's unit has in the texture
    static constexpr int kAround = 12;    // pixels around it, where the distance goes to 0
    struct Letter {
        float left = 0, top = 0, width = 0, height = 0;  // times the size, from the base line; with what is around it
        float advance = 0;
        float u = 0, v = 0, du = 0, dv = 0;
        int channel = -1;  // -1: nothing to see
    };
    const Letter& letter(Face face, uint32_t code);
    float between(Face face, uint32_t left, uint32_t right);  // pushed together, times the size
    float capHeight(Face face) const { return caps_[static_cast<size_t>(face)]; }
    gpu::Handle texture();  // with everything that has come in until now

private:
    struct Font {
        std::unique_ptr<stbtt_fontinfo> info;
        float scale = 0;
    };
    const Font* find(Face face, uint32_t code, int& glyph) const;
    static constexpr int kWidth = 2048, kHeight = 1024;

    std::vector<Font> fonts_;
    std::vector<size_t> order_[2];  // of each face: where a letter is looked for
    float caps_[2]{};
    std::unordered_map<uint64_t, Letter> letters_;
    std::vector<uint8_t> pixels_;
    gpu::Handle texture_ = 0;
    int x_ = 1, y_ = 1, row_ = 0, channel_ = 0;
    bool changed_ = true;
};

}  // namespace rerun::ui

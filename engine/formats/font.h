#pragma once
// .abc: where the letters are in a font's picture (.dds or .tga of the same name). Reader in the original: 0x131470.
#include <cstdint>
#include <vector>

#include "io/byte_reader.h"

namespace rerun {

struct Font {
    struct Glyph {
        float left = 0, top = 0, right = 0, bottom = 0;  // in the picture, 0 to 1
        int16_t offset = 0, width = 0, advance = 0;      // pixels: space before the letter, the letter, way to the next one
        int16_t down = 0, height = 0;  // BMFont gives each glyph its own top and height
    };
    uint32_t height = 0;  // of a line, pixels
    uint32_t pictureWidth = 0, pictureHeight = 0;
    uint16_t first = 0, last = 0;
    std::vector<Glyph> glyphs;

    bool bitmap = false;

    const Glyph* glyph(uint32_t letter) const {
        if (letter < first || letter - first >= glyphs.size()) return nullptr;
        const auto& g = glyphs[letter - first];
        return bitmap && !g.height ? nullptr : &g;
    }
};

Font readFont(Bytes file);
Font readBitmapFont(Bytes file);

}  // namespace rerun

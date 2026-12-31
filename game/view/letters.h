#pragma once
// The same choice of face and the same advances for measuring and drawing.
#include <memory>
#include <string>

#include "formats/font.h"
#include "render/gpu.h"

namespace rerun {
class Disc;
}

namespace rerun::view {

struct MenuFont {
    Font font;
    std::string picture;
    bool narrow;
};

MenuFont readMenuFont(const Disc& disc, const std::string& name);

class LetterSheet {
public:
    LetterSheet(Font disc, bool narrow);
    ~LetterSheet();

    struct Glyph {
        const Font::Glyph* picture = nullptr;
        int face = 0, index = 0;
        float advance = 0;  // in the menu's coordinates
    };
    Glyph find(uint32_t code, bool original) const;  // `original`: from the disc, and one of ours only where it has none
    float line() const { return disc_.bitmap ? 39.0f : static_cast<float>(disc_.height); }

    struct Bitmap {
        int left = 0, top = 0, width = 0, height = 0;
        std::vector<uint8_t> ink;
    };
    Bitmap raster(const Glyph& glyph, float across, float down) const;

    struct Place {
        int page = -1;  // -1 for the disc
        float x = 0, y = 0, width = 0, height = 0;
        float u = 0, v = 0, right = 0, bottom = 0;
    };
    Place place(const Glyph& glyph, float across, float down);
    gpu::Handle texture(int page);

private:
    float unit() const { return line() / static_cast<float>(disc_.height); }
    struct Data;
    Font disc_;
    std::unique_ptr<Data> data_;
};

}  // namespace rerun::view

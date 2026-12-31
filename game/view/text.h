#pragma once
// Writes lines with outline fonts and two faces from the disc: piLaunch\CelDamage_16 and CelDamageS_16 (.abc and picture). Drawing in the
// original: 0x131600, size of a text: 0x131290.
#include <array>
#include <string>
#include <string_view>

#include "data/disc.h"
#include "view/letters.h"
#include "view/flat.h"

namespace rerun::view {

class Text {
public:
    Text(const Disc& disc, Flat& flat, const std::string& name);  // CelDamage_16; `flat` has to stay

    struct Style {
        float scale = 1;  // pixels of the target for each of the font
        float wide = 1;   // of the width once more
        std::array<float, 4> colour{1, 1, 1, 1};
        bool shadow = false;
        uint64_t key = 0;  // as Flat::Style::key
    };
    // UTF-8; missing letters end with the disc's box or question mark. x and y: the top left corner
    void draw(std::string_view line, float x, float y, const Style& style, int width, int height);
    // Of the longest line and of all of them, pixels of the font; as in the original each line counts one more than from line to line (0x131290)
    std::array<float, 2> size(std::string_view line) const;
    float line() const { return sheet_.line(); }  // from one to the next

private:
    Text(Flat& flat, MenuFont source);
    Flat& flat_;
    LetterSheet sheet_;
    Picture picture_;
};

}  // namespace rerun::view

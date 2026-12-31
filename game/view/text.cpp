#include "view/text.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "io/utf8.h"

namespace rerun::view {
namespace {

constexpr float kShadowAway = 2.5f;  // 0x131600: the text once more in black, so far to the right and down

}  // namespace

Text::Text(const Disc& disc, Flat& flat, const std::string& name)
    : Text(flat, readMenuFont(disc, name)) {}

Text::Text(Flat& flat, MenuFont source)
    : flat_(flat), sheet_(std::move(source.font), source.narrow), picture_(flat.picture(source.picture)) {}

std::array<float, 2> Text::size(std::string_view text) const {
    float x = 0;
    std::array<float, 2> out{0, line() + 1};
    while (!text.empty()) {
        const uint32_t letter = takeUtf8(text);
        if (letter == '\n') {
            x = 0;
            out[1] += line() + 1;
            continue;
        }
        x += sheet_.find(letter, flat_.originalLetters()).advance;
        out[0] = std::max(out[0], x);
    }
    return out;
}

void Text::draw(std::string_view line, float x, float y, const Style& style, int width, int height) {
    if (style.shadow) {
        Style shadow = style;
        shadow.shadow = false;
        if (shadow.key) shadow.key = ~shadow.key;
        shadow.colour = {0, 0, 0, 96 / 255.0f};  // 0x60000000
        draw(line, x + kShadowAway * style.scale, y + kShadowAway * style.scale, shadow, width, height);
    }
    const float wide = style.scale * style.wide;
    std::vector<Flat::Corner> corners;
    int page = -1;
    uint64_t key = style.key;
    const auto flush = [&] {
        if (corners.empty()) return;
        const auto texture = page < 0 ? picture_.texture : sheet_.texture(page);
        flat_.triangles(corners.data(), corners.size(), texture, style.colour, false, width, height, false, key);
        corners.clear();
        if (key) key += 0x9e3779b97f4a7c15ULL;  // separate motion keys for runs on different sheets
    };
    float at = x;
    while (!line.empty()) {
        const uint32_t letter = takeUtf8(line);
        if (letter == '\n') {
            at = x;
            y += this->line() * style.scale;
            continue;
        }
        const auto glyph = sheet_.find(letter, flat_.originalLetters());
        const auto ink = sheet_.place(glyph, wide, style.scale);
        const float origin = at;
        at += glyph.advance * wide;
        if (!ink.width) continue;
        if (ink.page != page) flush();
        page = ink.page;
        const float left = (page < 0 ? origin : std::round(origin)) + ink.x;
        const float top = (page < 0 ? y : std::round(y)) + ink.y;
        const float right = left + ink.width, bottom = top + ink.height;
        const Flat::Corner a{left, top, ink.u, ink.v}, b{right, top, ink.right, ink.v}, c{right, bottom, ink.right, ink.bottom}, d{left, bottom, ink.u, ink.bottom};
        corners.insert(corners.end(), {a, b, c, a, c, d});
    }
    flush();
}

}  // namespace rerun::view

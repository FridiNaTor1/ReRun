#include "letters.h"

#include <algorithm>
#include <cmath>

#include "assets.h"
#include "io/utf8.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wshadow"
#endif
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace rerun::ui {

uint32_t nextLetter(std::string_view& text) { return takeUtf8(text); }

Letters::Letters() : pixels_(static_cast<size_t>(kWidth) * kHeight * 4) {
    const auto add = [&](std::string_view name) {
        Font font;
        font.info = std::make_unique<stbtt_fontinfo>();
        const auto bytes = asset(name);
        if (stbtt_InitFont(font.info.get(), bytes.data(), 0)) font.scale = stbtt_ScaleForMappingEmToPixels(font.info.get(), kSize);
        fonts_.push_back(std::move(font));
        return fonts_.size() - 1;
    };
    // The first one that has a letter gives it
    const size_t loud = add("fonts/loud.ttf"), plain = add("fonts/plain.ttf"), east = add("fonts/east.ttf"), korean = add("fonts/korean.ttf");
    order_[static_cast<size_t>(Face::Loud)] = {loud, east, korean, plain};
    order_[static_cast<size_t>(Face::Plain)] = {plain, east, korean, loud};
    for (size_t face = 0; face < std::size(order_); face++) {
        const Font& font = fonts_[order_[face].front()];
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        if (font.scale > 0) stbtt_GetCodepointBox(font.info.get(), 'H', &x0, &y0, &x1, &y1);
        caps_[face] = static_cast<float>(y1) * font.scale / kSize;
    }
}

Letters::~Letters() {
    if (texture_) gpu::Get().DestroyTexture(texture_);
}

const Letters::Font* Letters::find(Face face, uint32_t code, int& glyph) const {
    for (const size_t number : order_[static_cast<size_t>(face)]) {
        const Font& font = fonts_[number];
        if (font.scale > 0 && (glyph = stbtt_FindGlyphIndex(font.info.get(), static_cast<int>(code)))) return &font;
    }
    glyph = 0;
    return fonts_[order_[static_cast<size_t>(face)].front()].scale > 0 ? &fonts_[order_[static_cast<size_t>(face)].front()] : nullptr;
}

const Letters::Letter& Letters::letter(Face face, uint32_t code) {
    int glyph = 0;
    const Font* font = find(face, code, glyph);
    // Both styles use the same fallback faces. Store a Japanese or Korean glyph only once.
    const auto index = font ? static_cast<uint64_t>(font - fonts_.data()) : fonts_.size();
    const uint64_t key = (index << 32) | static_cast<uint32_t>(glyph);
    if (const auto found = letters_.find(key); found != letters_.end()) return found->second;
    Letter out;
    if (font) {
        int advance = 0, bearing = 0;
        stbtt_GetGlyphHMetrics(font->info.get(), glyph, &advance, &bearing);
        out.advance = static_cast<float>(advance) * font->scale / kSize;
        int width = 0, height = 0, left = 0, top = 0;
        uint8_t* const seen = stbtt_GetGlyphSDF(font->info.get(), font->scale, glyph, kAround, 128, 128.0f / kAround, &width, &height, &left, &top);
        if (seen) {
            if (x_ + width + 1 > kWidth) x_ = 1, y_ += row_ + 1, row_ = 0;
            if (y_ + height + 1 > kHeight) x_ = y_ = 1, row_ = 0, channel_++;
            if (channel_ < 4) {  // else there is no room at all: some thousand letters
                for (int y = 0; y < height; y++)
                    for (int x = 0; x < width; x++) pixels_[static_cast<size_t>(((y_ + y) * kWidth + x_ + x) * 4 + channel_)] = seen[y * width + x];
                out.left = static_cast<float>(left) / kSize, out.top = static_cast<float>(top) / kSize;
                out.width = static_cast<float>(width) / kSize, out.height = static_cast<float>(height) / kSize;
                out.u = static_cast<float>(x_) / kWidth, out.v = static_cast<float>(y_) / kHeight;
                out.du = static_cast<float>(width) / kWidth, out.dv = static_cast<float>(height) / kHeight;
                out.channel = channel_;
                x_ += width + 1, row_ = std::max(row_, height);
                changed_ = true;
            }
            stbtt_FreeSDF(seen, nullptr);
        }
    }
    return letters_.emplace(key, out).first->second;
}

float Letters::between(Face face, uint32_t left, uint32_t right) {
    int a = 0, b = 0;
    const Font *first = find(face, left, a), *second = find(face, right, b);
    if (!first || first != second || !a || !b) return 0;
    return static_cast<float>(stbtt_GetGlyphKernAdvance(first->info.get(), a, b)) * first->scale / kSize;
}

gpu::Handle Letters::texture() {
    if (!std::exchange(changed_, false)) return texture_;
    if (texture_) gpu::Get().UpdateTexture(texture_, pixels_.data());
    else {
        gpu::TextureInfo info;
        info.width = kWidth, info.height = kHeight;
        texture_ = gpu::Get().CreateTexture(info, pixels_.data(), "letters");
    }
    return texture_;
}

}  // namespace rerun::ui

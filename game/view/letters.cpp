#include "view/letters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "data/disc.h"
#include "io/text.h"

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

namespace rerun::view {
namespace {

#include "fonts.inc"

struct Face {
    stbtt_fontinfo info{};
    float x = 0, y = 0, baseline = 0;

    Face(const unsigned char* bytes, float line, float em, float wide, float base) {
        if (!bytes) return;
        if (!stbtt_InitFont(&info, bytes, 0)) throw std::runtime_error("unreadable menu font");
        if (em) {
            y = stbtt_ScaleForMappingEmToPixels(&info, em);
            baseline = base;
        } else {
            int ascent, descent, gap;
            stbtt_GetFontVMetrics(&info, &ascent, &descent, &gap);
            y = line / static_cast<float>(ascent - descent);
            baseline = ascent * y;
        }
        x = y * wide;
    }
};

constexpr int kSide = 512;
constexpr size_t kKeep = 8;
// The light stroke of the S face has a grey edge one design pixel wide.
// Expand the mask on each axis independently so a squeezed line keeps its width.
struct Rim {
    int dx = 0, dy = 0;
    std::vector<uint8_t> alpha;

    Rim(const LetterSheet::Bitmap& b, float sx, float sy) {
        if (!sx || !sy) return;
        dx = static_cast<int>(std::ceil(sx));
        dy = static_cast<int>(std::ceil(sy));
        const int width = b.width + 2 * dx;
        std::vector<uint8_t> rows(width * b.height);
        alpha.resize(width * (b.height + 2 * dy));
        const auto spread = [](uint8_t* out, int step, int pad, float reach, uint8_t a) {
            if (!a) return;
            for (int i = 1 - pad; i < pad; i++) out[i * step] = std::max(out[i * step], a);
            const auto edge = static_cast<uint8_t>(std::lround(a * (reach - pad + 1)));
            out[-pad * step] = std::max(out[-pad * step], edge);
            out[pad * step] = std::max(out[pad * step], edge);
        };
        for (int j = 0; j < b.height; j++) {
            for (int i = 0; i < b.width; i++)
                spread(&rows[j * width + i + dx], 1, dx, sx, b.ink[j * b.width + i]);
            for (int i = 0; i < width; i++)
                spread(&alpha[(j + dy) * width + i], width, dy, sy, rows[j * width + i]);
        }
    }
};

// One transparent pixel between glyphs. Recycle cold pages after resizes or animations.
struct Page {
    gpu::Handle texture = 0;
    uint64_t used = 0;
    std::vector<uint32_t> pixels = std::vector<uint32_t>(kSide * kSide, 0x00ffffff);
    std::unordered_map<uint64_t, LetterSheet::Place> places;
    int x = 1, y = 1, high = 0;
    bool changed = false;

    ~Page() {
        if (texture) gpu::Get().DestroyTexture(texture);
    }

    bool room(int w, int h) const { return y + (x + w >= kSide ? high + 1 : 0) + h < kSide; }

    LetterSheet::Place put(const LetterSheet::Bitmap& b, const Rim& rim, int page) {
        const int width = b.width + 2 * rim.dx, height = b.height + 2 * rim.dy;
        if (x + width >= kSide) x = 1, y += high + 1, high = 0;
        for (int j = 0; j < height; j++) {
            for (int i = 0; i < width; i++) {
                const int l = i - rim.dx, t = j - rim.dy;
                const uint32_t ink = l < 0 || l >= b.width || t < 0 || t >= b.height ? 0 : b.ink[t * b.width + l];
                const uint32_t a = rim.alpha.empty() ? ink : rim.alpha[j * width + i];
                const uint32_t grey = a ? 128 + 127 * ink / a : 255;
                pixels[(y + j) * kSide + x + i] = 0x010101 * grey | (a << 24);
            }
        }
        const float u = static_cast<float>(x) / kSide, v = static_cast<float>(y) / kSide;
        const float w = static_cast<float>(width), h = static_cast<float>(height);
        x += width + 1;
        high = std::max(high, height);
        changed = true;
        return {page, static_cast<float>(b.left - rim.dx), static_cast<float>(b.top - rim.dy), w, h, u, v, u + w / kSide, v + h / kSide};
    }
};

}  // namespace

MenuFont readMenuFont(const Disc& disc, const std::string& name) {
    const bool small = sameText(name, "CelDamageS_16");
    const bool standard = small || sameText(name, "CelDamage_16");
    if (standard && disc.layout() == pita::Layout::HD) {
        auto file = small ? "pilaunch/silo.fnt" : "pilaunch/default.fnt";
        return {readBitmapFont(disc.read(file)), "pilaunch/dimbo_0.gtf", small};
    }
    if (standard && disc.layout() == pita::Layout::Overdrive) {
        const std::string stem = small ? "piLaunch\\cdes16" : "piLaunch\\cde16";
        return {readFont(disc.setting(stem + ".abc")), stem + ".psm", small};
    }
    const auto stem = "piLaunch\\" + name;
    return {readFont(disc.read(stem + ".abc")), stem + ".dds", small};
}

struct LetterSheet::Data {
    bool edge;
    std::array<Face, 5> faces;
    std::vector<std::unique_ptr<Page>> pages;

    Data(bool narrow, float line)
        : edge(narrow), faces{Face(narrow ? hand_narrow : hand, line, 0, 1, 0), Face(letters, line, 26, narrow ? .8f : .86f, 32),
                Face(japanese, line, 23, .95f, 30), Face(korean, line, 23, .95f, 30), Face(letters, line, 21, narrow ? .94f : 1.f, 32)} {}

    size_t space(int width, int height, uint64_t frame) {
        for (size_t i = 0; i < pages.size(); i++)
            if (pages[i]->room(width, height)) return i;
        if (pages.size() >= kKeep) {
            auto oldest = std::min_element(pages.begin(), pages.end(), [](const auto& a, const auto& b) { return a->used < b->used; });
            if ((*oldest)->used + 3 < frame) {
                *oldest = std::make_unique<Page>();
                return static_cast<size_t>(oldest - pages.begin());
            }
        }
        pages.push_back(std::make_unique<Page>());
        return pages.size() - 1;
    }
};

LetterSheet::LetterSheet(Font disc, bool narrow) : disc_(std::move(disc)), data_(std::make_unique<Data>(narrow, line())) {
    if (disc_.glyphs.empty() || !disc_.height || !disc_.pictureWidth || !disc_.pictureHeight)
        throw FormatError("empty menu font");
    // 0x131600 samples the .abc image one pixel short in all. BMFont uses exact rectangles.
    if (disc_.bitmap) return;
    const float u = static_cast<float>(disc_.pictureWidth - 1) / disc_.pictureWidth;
    const float v = static_cast<float>(disc_.pictureHeight - 1) / disc_.pictureHeight;
    for (auto& g : disc_.glyphs) {
        g.left *= u;
        g.right *= u;
        g.top *= v;
        g.bottom *= v;
    }
}
LetterSheet::~LetterSheet() = default;

LetterSheet::Glyph LetterSheet::find(uint32_t code, bool original) const {
    const Font::Glyph* picture = disc_.glyph(code);
    // The disc has a low x-height. Match it until these letters are in the pen face.
    constexpr std::u32string_view lower = U"ąćęłńśźżœ";
    const bool small = (code >= U'à' && code <= U'ÿ' && code != U'÷') || lower.find(code) != lower.npos;
    for (int i : {0, small ? 4 : 1, 2, 3}) {
        if (original && picture) break;
        if (i && picture && !data_->faces[0].y) break;  // in the absence of the hand face the disc's own letters stay
        const Face& face = data_->faces[i];
        if (!face.y) continue;
        const int glyph = stbtt_FindGlyphIndex(&face.info, static_cast<int>(code));
        if (!glyph) continue;
        int advance, bearing;
        stbtt_GetGlyphHMetrics(&face.info, glyph, &advance, &bearing);
        return {nullptr, i, glyph, static_cast<float>(advance) * face.x};
    }
    if (!picture && disc_.bitmap) picture = disc_.glyph('?');
    if (!picture) picture = &disc_.glyphs.back();
    return {picture, 0, 0, static_cast<float>(picture->offset + picture->advance) * unit()};
}

LetterSheet::Bitmap LetterSheet::raster(const Glyph& glyph, float across, float down) const {
    Bitmap b;
    const Face& face = data_->faces[glyph.face];
    int right, bottom;
    const float sx = face.x * across, sy = face.y * down;
    stbtt_GetGlyphBitmapBox(&face.info, glyph.index, sx, sy, &b.left, &b.top, &right, &bottom);
    b.width = right - b.left, b.height = bottom - b.top;
    if (b.width <= 0 || b.height <= 0 || b.width >= kSide - 1 || b.height >= kSide - 1) return {};
    b.ink.resize(b.width * b.height);
    stbtt_MakeGlyphBitmap(&face.info, b.ink.data(), b.width, b.height, b.width, sx, sy, glyph.index);
    b.top += static_cast<int>(std::lround(face.baseline * down));
    return b;
}

LetterSheet::Place LetterSheet::place(const Glyph& glyph, float across, float down) {
    if (const auto* g = glyph.picture) {
        if (disc_.bitmap) {
            across *= unit();
            down *= unit();
            return {-1, g->offset * across, g->down * down, g->width * across, g->height * down, g->left, g->top, g->right, g->bottom};
        }
        // 0x131600: one extra pixel on both axes.
        return {-1, g->offset * across, 0, (g->width + 1) * across, (line() + 1) * down, g->left, g->top, g->right, g->bottom};
    }
    // One cache entry per physical line size. The pen's advance stays fractional.
    const auto pixels = [this](float scale) { return static_cast<uint64_t>(std::clamp(std::lround(scale * line()), 1L, 384L)); };
    const auto w = pixels(across), h = pixels(down);
    const uint64_t key = (w << 40) | (h << 24) | (static_cast<uint64_t>(glyph.face) << 16) | static_cast<uint64_t>(glyph.index);
    const uint64_t frame = gpu::Get().FrameNumber();
    for (auto& page : data_->pages) {
        const auto found = page->places.find(key);
        if (found == page->places.end()) continue;
        page->used = frame;
        return found->second;
    }
    const Bitmap b = raster(glyph, static_cast<float>(w) / line(), static_cast<float>(h) / line());
    if (b.ink.empty()) return {};
    const bool edge = data_->edge && glyph.face == 0;
    const Rim rim(b, edge ? static_cast<float>(w) / line() : 0, edge ? static_cast<float>(h) / line() : 0);
    const int width = b.width + 2 * rim.dx, height = b.height + 2 * rim.dy;
    if (width >= kSide - 1 || height >= kSide - 1) return {};
    const size_t index = data_->space(width, height, frame);
    Page& page = *data_->pages[index];
    page.used = frame;
    return page.places.emplace(key, page.put(b, rim, static_cast<int>(index))).first->second;
}

gpu::Handle LetterSheet::texture(int index) {
    Page& page = *data_->pages.at(static_cast<size_t>(index));
    if (std::exchange(page.changed, false)) {
        if (page.texture) gpu::Get().UpdateTexture(page.texture, page.pixels.data());
        else {
            gpu::TextureInfo info;
            info.width = info.height = kSide;
            page.texture = gpu::Get().CreateTexture(info, page.pixels.data(), "menu letters");
        }
    }
    return page.texture;
}

}  // namespace rerun::view

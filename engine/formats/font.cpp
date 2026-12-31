#include "formats/font.h"

#include <charconv>
#include <string_view>

namespace rerun {

Font readFont(Bytes file) {
    ByteReader in(file);
    Font out;
    if (in.u32() != 4) throw FormatError("font of another version");
    out.height = in.u32();
    out.pictureWidth = in.u32();
    out.pictureHeight = in.u32();
    in.u32();  // 16: the point size of the file's name
    out.first = in.u16();
    out.last = in.u16();
    const uint32_t count = in.count(24);
    if (out.last < out.first || count != out.last - out.first + 1u) throw FormatError("font with a wrong number of letters");
    for (uint32_t i = 0; i < count; i++) {
        Font::Glyph g;
        g.left = in.f32();
        g.top = in.f32();
        g.right = in.f32();
        g.bottom = in.f32();
        g.offset = in.i16();
        g.width = in.i16();
        g.advance = in.i16();
        in.u16();
        out.glyphs.push_back(g);
    }
    if (in.left()) throw FormatError("font has bytes left");
    return out;
}

// Single-page text BMFont used by HD. The glyph IDs include punctuation
// above U+00FF, with holes in the Latin-1 range.
Font readBitmapFont(Bytes file) {
    std::string_view input(reinterpret_cast<const char*>(file.data()), file.size());
    Font out;
    int count = 0, previous = -1;
    while (!input.empty()) {
        const auto end = input.find('\n');
        auto row = input.substr(0, end);
        input.remove_prefix(end == input.npos ? input.size() : end + 1);
        const auto field = [&](std::string_view key, int low, int high) {
            const size_t pos = row.find(key);
            if (pos == row.npos) throw FormatError("missing BMFont field");
            int value = 0;
            const auto last = row.data() + row.size();
            const auto [next, error] = std::from_chars(row.data() + pos + key.size(), last, value);
            if (error != std::errc{} || value < low || value > high || (next != last && *next != ' ' && *next != '\r'))
                throw FormatError("bad BMFont field");
            return value;
        };
        if (row.starts_with("common ")) {
            out.height = field(" lineHeight=", 1, 4096);
            out.pictureWidth = field(" scaleW=", 1, 4096);
            out.pictureHeight = field(" scaleH=", 1, 4096);
            field(" pages=", 1, 1);
        } else if (row.starts_with("chars ")) {
            count = field(" count=", 1, 65536);
        } else if (row.starts_with("char ")) {
            const int id = field(" id=", 0, 65535);
            if (!out.height || id <= previous || count <= 0) throw FormatError("invalid BMFont glyph list");
            if (previous < 0) out.first = static_cast<uint16_t>(id);
            out.last = static_cast<uint16_t>(id);
            previous = id;
            --count;
            field(" page=", 0, 0);
            const int w = static_cast<int>(out.pictureWidth), h = static_cast<int>(out.pictureHeight);
            const auto x = field(" x=", 0, w), y = field(" y=", 0, h);
            const int width = field(" width=", 1, w - x), height = field(" height=", 1, h - y);
            Font::Glyph g;
            g.left = static_cast<float>(x) / w;
            g.right = static_cast<float>(x + width) / w;
            g.top = static_cast<float>(y) / h;
            g.bottom = static_cast<float>(y + height) / h;
            g.offset = static_cast<int16_t>(field(" xoffset=", -4096, 4096));
            g.advance = static_cast<int16_t>(field(" xadvance=", -4096, 4096) - g.offset);
            g.width = static_cast<int16_t>(width);
            g.height = static_cast<int16_t>(height);
            g.down = static_cast<int16_t>(field(" yoffset=", -4096, 4096));
            out.glyphs.resize(id - out.first + 1);
            out.glyphs.back() = g;
        }
    }
    if (count || out.glyphs.empty()) throw FormatError("incomplete BMFont");
    out.bitmap = true;
    return out;
}

}  // namespace rerun

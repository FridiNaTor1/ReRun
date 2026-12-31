#include "formats/image.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>

#include "io/inflate.h"
#include "io/text.h"

namespace rerun {
namespace {

constexpr uint32_t kLargestSide = 4096;

using Colour = std::array<uint8_t, 4>;

Colour from565(uint16_t c) {
    const int r = c >> 11, g = c >> 5 & 63, b = c & 31;
    return {static_cast<uint8_t>(r << 3 | r >> 2), static_cast<uint8_t>(g << 2 | g >> 4), static_cast<uint8_t>(b << 3 | b >> 2), 255};
}

Colour blend(const Colour& a, const Colour& b, int wa, int wb) {
    Colour out{};
    for (size_t i = 0; i < 3; i++) out[i] = static_cast<uint8_t>((a[i] * wa + b[i] * wb) / (wa + wb));
    out[3] = 255;
    return out;
}

// The colour half of a DXT block; only DXT1 knows the mode with a clear fourth colour
void colourBlock(const uint8_t* in, bool dxt1, std::array<Colour, 16>& out) {
    const uint16_t c0 = le16(in), c1 = le16(in + 2);
    std::array<Colour, 4> table{from565(c0), from565(c1)};
    if (c0 > c1 || !dxt1) {
        table[2] = blend(table[0], table[1], 2, 1);
        table[3] = blend(table[0], table[1], 1, 2);
    } else {
        table[2] = blend(table[0], table[1], 1, 1);
        table[3] = {0, 0, 0, 0};
    }
    const uint32_t bits = le32(in + 4);
    for (size_t i = 0; i < 16; i++) out[i] = table[bits >> (2 * i) & 3];
}

void alphaBlock(const uint8_t* in, std::array<Colour, 16>& out) {
    std::array<int, 8> table{in[0], in[1]};
    if (in[0] > in[1]) {
        for (size_t i = 2; i < 8; i++) table[i] = (static_cast<int>(8 - i) * in[0] + static_cast<int>(i - 1) * in[1]) / 7;
    } else {
        for (size_t i = 2; i < 6; i++) table[i] = (static_cast<int>(6 - i) * in[0] + static_cast<int>(i - 1) * in[1]) / 5;
        table[6] = 0;
        table[7] = 255;
    }
    uint64_t bits = 0;
    for (size_t i = 0; i < 6; i++) bits |= static_cast<uint64_t>(in[2 + i]) << (8 * i);
    for (size_t i = 0; i < 16; i++) out[i][3] = static_cast<uint8_t>(table[bits >> (3 * i) & 7]);
}

ImageLevel level(uint32_t width, uint32_t height) {
    if (!width || !height || width > kLargestSide || height > kLargestSide) throw FormatError("picture has a wrong size");
    return {width, height, std::vector<uint8_t>(size_t{4} * width * height)};
}

ImageLevel readDxt(ByteReader& in, uint32_t width, uint32_t height, bool dxt1, uint32_t pitch = 0) {
    ImageLevel out = level(width, height);
    std::array<Colour, 16> texels{};
    const uint32_t row = ((width + 3) / 4) * (dxt1 ? 8 : 16);
    if (pitch && pitch < row) throw FormatError("invalid DXT row pitch");
    for (uint32_t by = 0; by < height; by += 4) {
        for (uint32_t bx = 0; bx < width; bx += 4) {
            const Bytes block = in.bytes(dxt1 ? 8 : 16);
            colourBlock(block.data() + (dxt1 ? 0 : 8), dxt1, texels);
            if (!dxt1) alphaBlock(block.data(), texels);
            for (uint32_t y = by; y < std::min(by + 4, height); y++)
                for (uint32_t x = bx; x < std::min(bx + 4, width); x++)
                    std::memcpy(&out.rgba[size_t{4} * (y * width + x)], texels[(y - by) * 4 + (x - bx)].data(), 4);
        }
        if (pitch) in.bytes(pitch - row);
    }
    return out;
}

// Rows of B G R (A), the last row first when `upsideDown`
ImageLevel readRaw(ByteReader& in, uint32_t width, uint32_t height, uint32_t bits, bool upsideDown, size_t rowAlign) {
    if (bits != 24 && bits != 32) throw FormatError("picture with " + std::to_string(bits) + " bits");
    ImageLevel out = level(width, height);
    const size_t step = bits / 8, row = (width * step + rowAlign - 1) / rowAlign * rowAlign;
    for (uint32_t i = 0; i < height; i++) {
        const Bytes line = in.bytes(row);
        uint8_t* to = &out.rgba[size_t{4} * width * (upsideDown ? height - 1 - i : i)];
        for (uint32_t x = 0; x < width; x++, to += 4) {
            const uint8_t* from = &line[x * step];
            to[0] = from[2];
            to[1] = from[1];
            to[2] = from[0];
            to[3] = step == 4 ? from[3] : 255;
        }
    }
    return out;
}

bool anyAlpha(const Image& image) {
    for (const ImageLevel& l : image.levels)
        for (size_t i = 3; i < l.rgba.size(); i += 4)
            if (l.rgba[i] != 255) return true;
    return false;
}

}  // namespace

Image readDds(Bytes file) {
    ByteReader in(file);
    if (in.u32() != 0x20534444 || in.u32() != 124) throw FormatError("not a dds picture");
    in.u32();
    const uint32_t height = in.u32(), width = in.u32(), pitch = in.u32();
    in.seek(28);
    const uint32_t mips = std::clamp(in.u32(), 1u, 13u);
    in.seek(76);
    const uint32_t size = in.u32(), flags = in.u32(), kind = in.u32();
    constexpr uint32_t kDxt1 = 0x31545844, kDxt5 = 0x35545844;
    // Single uncompressed BGRA8 surface, as in the PS2 profile and films icon.
    const bool raw = !kind && size == 32 && flags == 0x41 && mips == 1 && pitch == 4 * width &&
                     in.u32() == 32 && in.u32() == 0xff0000 && in.u32() == 0xff00 && in.u32() == 0xff && in.u32() == 0xff000000;
    if (!raw && kind != kDxt1 && kind != kDxt5) throw FormatError("unsupported dds pixel format");
    in.seek(128);
    Image out;
    if (raw) out.levels.push_back(readRaw(in, width, height, 32, false, 1));
    else for (uint32_t i = 0; i < mips; i++) out.levels.push_back(readDxt(in, std::max(width >> i, 1u), std::max(height >> i, 1u), kind == kDxt1));
    if (in.left()) throw FormatError("dds picture has bytes left");
    out.hasAlpha = anyAlpha(out);
    return out;
}

// One 2D DXT texture per HD GTF. The directory is big endian, but
// each compressed block has the same byte order as the DDS reader.
Image readGtf(Bytes file) {
    ByteReader header(file);
    const auto big16 = [&]() {
        const uint32_t high = header.u8();
        return (high << 8) | header.u8();
    };
    const auto big32 = [&]() {
        const auto high = big16();
        return (high << 16) | big16();
    };
    if (big32() != 0x020200ff) throw FormatError("unknown GTF version");
    const auto total = big32();
    if (big32() != 1) throw FormatError("expected a single GTF texture");
    big32();  // id
    const auto start = big32(), size = big32();
    const auto format = header.u8(), count = header.u8();
    const auto kind = format & ~0x20;
    if (kind != 0x85 && kind != 0x86 && kind != 0x88) throw FormatError("unsupported GTF compression");
    if (!count || count > 13 || header.u8() != 2 || header.u8() != 0) throw FormatError("unsupported GTF shape");
    big32();  // channel mapping
    const auto width = big16(), height = big16();
    if (big16() != 1 || !width || !height || start < 48 || size > total || total - size >= 128)
        throw FormatError("invalid GTF header");
    big16();  // location and padding
    const auto pitch = big32();
    // Linear textures keep the base level pitch even in the smaller mips.
    if (!(format & 0x20) && pitch) throw FormatError("unexpected GTF pitch");
    header.seek(start);
    ByteReader data(header.bytes(total).first(size));
    Image out;
    for (unsigned i = 0; i < count; ++i) {
        const auto w = std::max(width >> i, 1u), h = std::max(height >> i, 1u);
        if (kind != 0x85) out.levels.push_back(readDxt(data, w, h, kind == 0x86, pitch));
        else {
            // The only uncompressed member on the disc is a one-column ARGB ramp.
            if (w != 1) throw FormatError("unsupported GTF ARGB layout");
            auto ramp = level(w, h);
            for (size_t j = 0; j < ramp.rgba.size(); j += 4) {
                ramp.rgba[j + 3] = data.u8();
                for (size_t channel = 0; channel < 3; ++channel) ramp.rgba[j + channel] = data.u8();
            }
            out.levels.push_back(std::move(ramp));
        }
    }
    if (data.left()) throw FormatError("GTF mip sizes do not match its directory");
    out.hasAlpha = anyAlpha(out);
    return out;
}

Image readPsmp(Bytes file) {
    ByteReader in(file);
    if (in.u32() != 0x504d5350) throw FormatError("not a PSMP picture");
    const uint32_t width = in.u16(), height = in.u16();
    const auto last = in.u8();
    if (in.u8() != 3 || last > 12) throw FormatError("unsupported PSMP layout");
    in.u16();
    const auto size = in.u32();
    if (in.left() != size) throw FormatError("wrong PSMP payload size");
    std::array<Colour, 16> palette;
    for (auto& c : palette) {
        for (auto& channel : c) channel = in.u8();
        c[3] = static_cast<uint8_t>(std::min(255, 2 * c[3]));
    }
    Image out;
    for (unsigned i = 0; i <= last; ++i) {
        auto picture = level(width >> i, height >> i);
        const size_t pixels = picture.rgba.size() / 4;
        const auto indices = in.bytes((pixels + 1) / 2);
        for (size_t j = 0; j < pixels; ++j) {
            const auto index = (indices[j / 2] >> (4 * (j % 2))) & 15;
            std::memcpy(picture.rgba.data() + 4 * j, palette[index].data(), 4);
        }
        out.levels.push_back(std::move(picture));
    }
    if (in.left()) throw FormatError("PSMP picture has bytes left");
    out.hasAlpha = anyAlpha(out);
    return out;
}

// GameCube: 16 bytes in little endian, then the chip's own big-endian texels in tiles of 32 bytes. A size smaller than a tile takes a whole one
Image readGkm(Bytes file) {
    ByteReader in(file);
    if (in.u32() != 0x504d4b47) throw FormatError("not a GKMP picture");
    const uint32_t width = in.u16(), height = in.u16();
    const uint8_t mips = in.u8(), kind = in.u8();
    in.u16();
    if (mips > 1 || kind > 1) throw FormatError("unsupported GKMP layout");
    if (in.u32() != in.left()) throw FormatError("wrong GKMP payload size");
    Image out;
    for (uint32_t w = width, h = height;; w = std::max(w / 2, 1u), h = std::max(h / 2, 1u)) {
        ImageLevel picture = level(w, h);
        const auto put = [&](uint32_t x, uint32_t y, const Colour& c) {
            if (x < w && y < h) std::memcpy(&picture.rgba[size_t{4} * (y * w + x)], c.data(), 4);
        };
        const uint32_t side = kind ? 4 : 8;
        for (uint32_t ty = 0; ty < h; ty += side)
            for (uint32_t tx = 0; tx < w; tx += side) {
                const Bytes tile = in.bytes(32);
                if (kind) {
                    for (uint32_t i = 0; i < 16; i++) {
                        const uint32_t c = static_cast<uint32_t>(tile[2 * i] << 8 | tile[2 * i + 1]);
                        const auto wide = [&](uint32_t at, uint32_t bits) {
                            const uint32_t v = c >> at & ((1u << bits) - 1);
                            return static_cast<uint8_t>(bits == 5 ? v << 3 | v >> 2 : bits == 4 ? v * 17 : v << 5 | v << 2 | v >> 1);
                        };
                        const Colour texel = c & 0x8000 ? Colour{wide(10, 5), wide(5, 5), wide(0, 5), 255} : Colour{wide(8, 4), wide(4, 4), wide(0, 4), wide(12, 3)};
                        put(tx + i % 4, ty + i / 4, texel);
                    }
                    continue;
                }
                for (uint32_t b = 0; b < 4; b++) {
                    const uint8_t* block = &tile[8 * b];
                    const uint16_t c0 = static_cast<uint16_t>(block[0] << 8 | block[1]), c1 = static_cast<uint16_t>(block[2] << 8 | block[3]);
                    std::array<Colour, 4> table{from565(c0), from565(c1)};
                    if (c0 > c1) {
                        table[2] = blend(table[0], table[1], 5, 3);  // the chip's thirds are eighths
                        table[3] = blend(table[0], table[1], 3, 5);
                    } else {
                        table[2] = table[3] = blend(table[0], table[1], 1, 1);
                        table[3][3] = 0;
                    }
                    for (uint32_t i = 0; i < 16; i++) put(tx + b % 2 * 4 + i % 4, ty + b / 2 * 4 + i / 4, table[block[4 + i / 4] >> (6 - 2 * (i % 4)) & 3]);
                }
            }
        out.levels.push_back(std::move(picture));
        if (!mips || (w == 1 && h == 1)) break;
    }
    if (in.left()) throw FormatError("GKMP picture has bytes left");
    out.hasAlpha = anyAlpha(out);
    return out;
}

Image readTga(Bytes file) {
    ByteReader in(file);
    const uint8_t idLength = in.u8(), hasPalette = in.u8(), kind = in.u8();
    if (hasPalette || (kind != 2 && kind != 3 && kind != 10)) throw FormatError("unsupported TGA layout");
    in.seek(12);
    const uint32_t width = in.u16(), height = in.u16(), bits = in.u8();
    const bool topFirst = in.u8() & 0x20;
    in.bytes(idLength);
    Image out;
    if (kind == 2) out.levels.push_back(readRaw(in, width, height, bits, !topFirst, 1));
    else {
        if (kind == 3 ? bits != 8 : (bits != 24 && bits != 32)) throw FormatError("unsupported TGA depth");
        auto picture = level(width, height);
        const auto colour = [&]() -> Colour {
            if (kind == 3) {
                const auto grey = in.u8();
                return {grey, grey, grey, 255};
            }
            const auto b = in.u8(), g = in.u8(), r = in.u8();
            return {r, g, b, bits == 32 ? in.u8() : uint8_t{255}};
        };
        size_t at = 0;
        const size_t pixels = picture.rgba.size() / 4;
        while (at < pixels) {
            const auto packet = kind == 10 ? in.u8() : 0;
            const size_t count = (packet & 127) + 1;
            if (count > pixels - at) throw FormatError("TGA packet past final pixel");
            Colour c = colour();
            for (size_t i = 0; i < count; ++i, ++at) {
                if (i && !(packet & 128)) c = colour();
                const size_t dest = topFirst ? at : (height - 1 - at / width) * width + at % width;
                std::memcpy(picture.rgba.data() + dest * 4, c.data(), 4);
            }
        }
        out.levels.push_back(std::move(picture));
    }
    out.hasAlpha = anyAlpha(out);
    return out;
}

Image readBmp(Bytes file) {
    ByteReader in(file);
    if (in.u16() != 0x4d42) throw FormatError("not a bmp picture");
    in.seek(10);
    const uint32_t start = in.u32();
    in.u32();
    const uint32_t width = in.u32(), height = in.u32();
    in.u16();
    const uint32_t bits = in.u16();
    if (in.u32()) throw FormatError("packed bmp picture");
    in.seek(start);
    Image out;
    out.levels.push_back(readRaw(in, width, height, bits, true, 4));
    out.hasAlpha = anyAlpha(out);
    return out;
}

Image readPng(Bytes file) {
    constexpr std::array<uint8_t, 8> kStart{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    ByteReader in(file);
    if (!std::ranges::equal(in.bytes(kStart.size()), kStart)) throw FormatError("not a PNG");
    const auto big = [&] {
        const Bytes b = in.bytes(4);
        return static_cast<uint32_t>(b[0]) << 24 | static_cast<uint32_t>(b[1]) << 16 | static_cast<uint32_t>(b[2]) << 8 | b[3];
    };
    Image out;
    std::vector<uint8_t> packed;
    for (;;) {
        const uint32_t size = big();
        const Bytes name = in.bytes(4), body = in.bytes(size);
        in.bytes(4);  // its checksum
        const std::string_view kind(reinterpret_cast<const char*>(name.data()), name.size());
        if (kind == "IHDR") {
            if (size != 13 || body[8] != 8 || body[9] != 6 || body[12]) throw FormatError("a PNG of a kind that is not read");
            const auto side = [&](size_t at) { return static_cast<uint32_t>(body[at]) << 24 | static_cast<uint32_t>(body[at + 1]) << 16 | static_cast<uint32_t>(body[at + 2]) << 8 | body[at + 3]; };
            out.levels.push_back(level(side(0), side(4)));
        } else if (kind == "IDAT") packed.insert(packed.end(), body.begin(), body.end());
        else if (kind == "IEND") break;
    }
    if (out.levels.empty()) throw FormatError("a PNG without a size");
    ImageLevel& to = out.levels[0];
    const size_t line = size_t{4} * to.width;
    const std::vector<uint8_t> raw = inflate(packed, static_cast<uint32_t>((line + 1) * to.height));
    for (size_t y = 0; y < to.height; y++) {
        const uint8_t filter = raw[y * (line + 1)];
        if (filter > 4) throw FormatError("a PNG with an unknown filter");
        const uint8_t* from = &raw[y * (line + 1) + 1];
        uint8_t* row = &to.rgba[y * line];
        for (size_t x = 0; x < line; x++) {
            const int left = x < 4 ? 0 : row[x - 4], up = y ? row[x - line] : 0, corner = x < 4 || !y ? 0 : row[x - line - 4];
            int guess = 0;
            if (filter == 1) guess = left;
            else if (filter == 2) guess = up;
            else if (filter == 3) guess = (left + up) / 2;
            else if (filter == 4) {
                const int a = std::abs(up - corner), b = std::abs(left - corner), c = std::abs(left + up - 2 * corner);
                guess = a <= b && a <= c ? left : b <= c ? up : corner;
            }
            row[x] = static_cast<uint8_t>(from[x] + guess);
        }
    }
    out.hasAlpha = true;
    return out;
}

Image readImage(std::string_view name, Bytes file) {
    const std::string kind = lowerText(extension(name));
    if (kind == ".psm") return readPsmp(file);
    if (kind == ".gtf") return readGtf(file);
    if (kind == ".gkm") return readGkm(file);
    if (kind == ".dds") return readDds(file);
    if (kind == ".tga") {
        // Textures have no smaller sizes in the file. Shading ramps use readTga directly.
        Image out = readTga(file);
        addLevels(out, std::bit_width(kLargestSide) - 1);
        return out;
    }
    if (kind == ".bmp") return readBmp(file);
    if (kind == ".png") return readPng(file);
    throw FormatError("not a picture: " + std::string(name));
}

void addLevels(Image& image, int count) {
    for (int i = 0; i < count && !image.levels.empty(); i++) {
        const ImageLevel& large = image.levels.back();
        if (large.width <= 1 && large.height <= 1) break;
        ImageLevel half = level(std::max(1u, large.width / 2), std::max(1u, large.height / 2));
        for (size_t y = 0; y < half.height; y++)
            for (size_t x = 0; x < half.width; x++) {
                // A colour counts as much as it is seen, so that nothing shines through from behind the edges
                std::array<uint32_t, 4> sum{};
                // A narrow strip stays one pixel wide. At an odd edge include the
                // last pixel, too, so that even a 3 by 1 has all three colours.
                const size_t right = x + 1 == half.width ? large.width : 2 * x + 2;
                const size_t bottom = y + 1 == half.height ? large.height : 2 * y + 2;
                const size_t pixels = (right - 2 * x) * (bottom - 2 * y);
                for (size_t row = 2 * y; row < bottom; row++)
                    for (size_t col = 2 * x; col < right; col++) {
                        const uint8_t* const p = &large.rgba[4 * (row * large.width + col)];
                        for (size_t c = 0; c < 3; c++) sum[c] += uint32_t{p[c]} * p[3];
                        sum[3] += p[3];
                    }
                uint8_t* const to = &half.rgba[4 * (y * half.width + x)];
                for (size_t c = 0; c < 3 && sum[3]; c++) to[c] = static_cast<uint8_t>((sum[c] + sum[3] / 2) / sum[3]);
                to[3] = static_cast<uint8_t>((sum[3] + pixels / 2) / pixels);
            }
        image.levels.push_back(std::move(half));
    }
}

Image withCleanRim(Image image) {
    constexpr int kReach = 8;  // points; what is farther from anything solid keeps its colour
    constexpr uint8_t kSolid = 250;
    for (ImageLevel& level : image.levels) {
        const int width = static_cast<int>(level.width), height = static_cast<int>(level.height);
        const auto at = [&](int x, int y) { return static_cast<size_t>(y) * level.width + static_cast<size_t>(x); };
        std::vector<uint8_t> known(level.rgba.size() / 4);
        for (size_t i = 0; i < known.size(); i++) known[i] = level.rgba[4 * i + 3] >= kSolid;
        for (int ring = 0; ring < kReach; ring++) {
            std::vector<size_t> found;
            for (int y = 0; y < height; y++)
                for (int x = 0; x < width; x++) {
                    if (known[at(x, y)]) continue;
                    std::array<uint32_t, 3> sum{};
                    uint32_t count = 0;
                    for (int v = std::max(0, y - 1); v <= std::min(height - 1, y + 1); v++)
                        for (int u = std::max(0, x - 1); u <= std::min(width - 1, x + 1); u++) {
                            if (!known[at(u, v)]) continue;
                            for (size_t c = 0; c < 3; c++) sum[c] += level.rgba[4 * at(u, v) + c];
                            count++;
                        }
                    if (!count) continue;
                    for (size_t c = 0; c < 3; c++) level.rgba[4 * at(x, y) + c] = static_cast<uint8_t>((sum[c] + count / 2) / count);
                    found.push_back(at(x, y));
                }
            if (found.empty()) break;
            for (const size_t i : found) known[i] = 1;  // only now, so that a ring doesn't run along the lines
        }
    }
    return image;
}

Image withoutFaintFrame(Image image) {
    constexpr uint8_t kFaint = 48;  // where Violet almost reaches it
    for (ImageLevel& level : image.levels) {
        const auto edge = [&](auto&& each) {
            for (uint32_t y = 0; y < level.height; y++)
                for (uint32_t x = 0; x < level.width; x += y == 0 || y + 1 == level.height ? 1 : std::max(1u, level.width - 1))
                    each(level.rgba[4 * (static_cast<size_t>(y) * level.width + x) + 3]);
        };
        bool faint = true;
        edge([&](uint8_t alpha) { faint = faint && alpha <= kFaint; });
        if (faint) edge([](uint8_t& alpha) { alpha = 0; });
    }
    return image;
}

}  // namespace rerun

#include "platform/png.h"

#include <zlib.h>

#include <fstream>
#include <vector>

namespace rerun {
bool writePng(const std::filesystem::path& file, const uint8_t* rgba, int width, int height, bool alpha) {
    const size_t step = alpha ? 4 : 3;
    std::vector<uint8_t> raw;
    raw.reserve((size_t(width) * step + 1) * size_t(height));
    for (int y = 0; y < height; ++y) {
        raw.push_back(0);  // no filter
        for (int x = 0; x < width; ++x, rgba += 4) raw.insert(raw.end(), rgba, rgba + step);
    }
    uLongf packed = compressBound(uLong(raw.size()));
    std::vector<uint8_t> data(packed);
    if (compress2(data.data(), &packed, raw.data(), uLong(raw.size()), 6) != Z_OK) return false;
    data.resize(packed);
    std::ofstream out(file, std::ios::binary);
    const auto big = [](std::vector<uint8_t>& to, uint32_t v) {
        for (int shift = 24; shift >= 0; shift -= 8) to.push_back(uint8_t(v >> shift));
    };
    const auto chunk = [&](const char* name, const std::vector<uint8_t>& body) {
        std::vector<uint8_t> bytes;
        big(bytes, uint32_t(body.size()));
        bytes.insert(bytes.end(), name, name + 4);
        bytes.insert(bytes.end(), body.begin(), body.end());
        big(bytes, uint32_t(crc32(0, bytes.data() + 4, uInt(bytes.size() - 4))));
        out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    };
    out.write("\x89PNG\r\n\x1a\n", 8);
    std::vector<uint8_t> head;
    big(head, uint32_t(width)), big(head, uint32_t(height));
    head.insert(head.end(), {8, uint8_t(alpha ? 6 : 2), 0, 0, 0});
    chunk("IHDR", head), chunk("IDAT", data), chunk("IEND", {});
    return bool(out.flush());
}
}  // namespace rerun

#include "io/inflate.h"

#include <zlib.h>

#include <stdexcept>

namespace rerun {

std::vector<uint8_t> inflate(Bytes packed, uint32_t size) {
    constexpr uint32_t kLargest = 64u << 20;  // the console had 64 MB in all
    if (size > kLargest) throw FormatError("packed block of " + std::to_string(size) + " bytes");
    std::vector<uint8_t> out(size);
    uLongf done = size;
    if (uncompress(out.data(), &done, packed.data(), static_cast<uLong>(packed.size())) != Z_OK || done != size)
        throw FormatError("packed block does not unpack");
    return out;
}

std::vector<uint8_t> deflate(Bytes plain) {
    uLongf size = compressBound(static_cast<uLong>(plain.size()));
    std::vector<uint8_t> out(size);
    if (compress2(out.data(), &size, plain.data(), static_cast<uLong>(plain.size()), Z_DEFAULT_COMPRESSION) != Z_OK) throw std::runtime_error("cannot pack");
    out.resize(size);
    return out;
}

}  // namespace rerun

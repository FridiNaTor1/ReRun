#pragma once
#include <cstdint>
#include <vector>

#include "io/byte_reader.h"

namespace rerun {
// A zlib stream that is known to give `size` bytes; throws FormatError when it does not
std::vector<uint8_t> inflate(Bytes packed, uint32_t size);
std::vector<uint8_t> deflate(Bytes plain);
}  // namespace rerun

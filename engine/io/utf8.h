#pragma once
#include <cstdint>
#include <string_view>

namespace rerun {

// Consume one character of a nonempty line, leaving the next one intact on bad input.
inline uint32_t takeUtf8(std::string_view& text) {
    const auto first = static_cast<uint8_t>(text.front());
    text.remove_prefix(1);
    if (first < 0x80) return first;
    if (first < 0xc2 || first > 0xf4) return 0xfffd;
    const int more = first >= 0xf0 ? 3 : first >= 0xe0 ? 2 : 1;
    uint32_t code = first & (0x3f >> more);
    for (int i = 0; i < more; i++) {
        if (text.empty() || (text.front() & 0xc0) != 0x80) return 0xfffd;
        code = (code << 6) | (text.front() & 63);
        text.remove_prefix(1);
    }
    if ((more == 2 && code < 0x800) || (more == 3 && code < 0x10000) ||
        (code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff) return 0xfffd;
    return code;
}

}  // namespace rerun

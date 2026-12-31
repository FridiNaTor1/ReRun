#pragma once
// A float from text by the rules of std::from_chars: the nearest one, whatever language the system speaks.
// Apple's C++ library has from_chars for floats from macOS 26 on only.
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <string>
#ifdef __APPLE__
#include <xlocale.h>
#endif

namespace rerun {

// With the C library, for where from_chars is missing. Everywhere here so that the tests can compare the two
inline std::from_chars_result readFloatByC(const char* first, const char* last, float& out) {
    const auto digits = [last](const char* p) {
        while (p < last && *p >= '0' && *p <= '9') p++;
        return p;
    };
    const char* const whole = first < last && *first == '-' ? first + 1 : first;
    const char* end = digits(whole);
    size_t many = static_cast<size_t>(end - whole);
    if (end < last && *end == '.') {
        const char* const rest = digits(end + 1);
        many += static_cast<size_t>(rest - end - 1);
        if (many) end = rest;
    }
    if (!many) return {first, std::errc::invalid_argument};
    if (end < last && (*end == 'e' || *end == 'E')) {
        const char* const power = end + 1 < last && (end[1] == '-' || end[1] == '+') ? end + 2 : end + 1;
        if (const char* const rest = digits(power); rest > power) end = rest;
    }
    const std::string text(first, end);
    errno = 0;
#ifdef __APPLE__
    const float value = strtof_l(text.c_str(), nullptr, LC_C_LOCALE);
#else
    const float value = std::strtof(text.c_str(), nullptr);
#endif
    if (errno == ERANGE && (std::isinf(value) || value == 0)) return {end, std::errc::result_out_of_range};
    out = value;
    return {end, std::errc()};
}

inline std::from_chars_result readFloat(const char* first, const char* last, float& out) {
#ifdef __APPLE__
    return readFloatByC(first, last, out);
#else
    return std::from_chars(first, last, out);
#endif
}

}  // namespace rerun

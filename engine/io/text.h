#pragma once
// File and object names of the game: plain ASCII, compared without regard to capitals.
#include <string>
#include <string_view>

namespace rerun {

inline char lowerChar(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

inline std::string lowerText(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = lowerChar(c);
    return out;
}

inline bool sameText(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (lowerChar(a[i]) != lowerChar(b[i])) return false;
    return true;
}

// The last part of a disc path without its extension: rtd\texture\x.dds -> x
inline std::string_view baseName(std::string_view path) {
    const size_t slash = path.find_last_of("\\/");
    if (slash != std::string_view::npos) path.remove_prefix(slash + 1);
    const size_t dot = path.rfind('.');
    return dot == std::string_view::npos ? path : path.substr(0, dot);
}

inline std::string_view extension(std::string_view path) {
    const size_t dot = path.rfind('.');
    return dot == std::string_view::npos ? std::string_view{} : path.substr(dot);
}

}  // namespace rerun

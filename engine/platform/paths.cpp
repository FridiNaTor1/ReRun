#include "platform/paths.h"

namespace fs = std::filesystem;

namespace rerun::paths {

fs::path fromUtf8(std::string_view text) {
#ifdef _WIN32
    if (text.empty()) return {};
    const fs::path input(std::u8string(text.begin(), text.end()));
    const auto& name = input.native();
    if (name.starts_with(L"\\\\?\\") || name.starts_with(L"\\\\.\\")) return input;
    // Extended-length paths require an absolute name without forward slashes or dot components.
    const auto absolute = fs::absolute(input).lexically_normal().make_preferred().native();
    if (absolute.starts_with(L"\\\\")) return L"\\\\?\\UNC\\" + absolute.substr(2);
    return L"\\\\?\\" + absolute;
#else
    return fs::path(text);
#endif
}

std::FILE* openTextOutput(const fs::path& file) {
#ifdef _WIN32
    return _wfopen(file.c_str(), L"w");
#else
    return std::fopen(file.c_str(), "w");
#endif
}

}  // namespace rerun::paths

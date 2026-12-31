#include "io/file.h"

#include <algorithm>
#include <fstream>

#include "io/byte_reader.h"
#include "io/text.h"

namespace fs = std::filesystem;

namespace rerun {

std::vector<uint8_t> readFile(const fs::path& path) {
    std::error_code ignored;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in || fs::is_directory(path, ignored)) throw FormatError("cannot open " + path.string());  // Linux opens a folder, too
    const std::streamoff size = in.tellg();
    std::vector<uint8_t> out(static_cast<size_t>(std::max<std::streamoff>(size, 0)));
    in.seekg(0);
    if (!out.empty() && !in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size())))
        throw FormatError("cannot read " + path.string());
    return out;
}

std::vector<uint8_t> readStart(const fs::path& path, size_t size) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw FormatError("cannot open " + path.string());
    std::vector<uint8_t> out(size);
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size));
    out.resize(static_cast<size_t>(in.gcount()));
    return out;
}

bool writeFile(const fs::path& path, const void* data, size_t size) {
    std::error_code ignored;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ignored);
    std::ofstream out(path, std::ios::binary);
    out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    // Small saves can still be entirely buffered. Check the close before replacing the previous file.
    out.close();
    return out.good();
}

fs::path findOnDisc(const fs::path& root, std::string_view name) {
    fs::path at = root;
    while (!name.empty()) {
        const size_t end = name.find_first_of("\\/");
        const std::string_view part = name.substr(0, end);
        name = end == std::string_view::npos ? std::string_view{} : name.substr(end + 1);
        if (part.empty()) continue;
        fs::path next;
        std::error_code error;
        for (const fs::directory_entry& entry : fs::directory_iterator(at, error))
            if (sameText(entry.path().filename().string(), part)) next = entry.path();
        if (next.empty()) return {};
        at = next;
    }
    return at;
}

std::vector<fs::path> listFiles(const fs::path& root) {
    std::vector<fs::path> out;
    std::error_code error;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(root, error))
        if (entry.is_regular_file()) out.push_back(entry.path());
    std::sort(out.begin(), out.end());
    return out;
}

std::filesystem::path insidePath(const std::filesystem::path& folder, std::string_view name) {
    std::filesystem::path out = folder;
    size_t parts = 0;
    while (!name.empty()) {
        const size_t end = std::min(name.find_first_of("/\\"), name.size());
        const std::string_view part = name.substr(0, end);
        if (part.empty() || part == "." || part == ".." || part.find_first_of(std::string_view(":\0", 2)) != part.npos) throw FormatError("no name for a file: " + std::string(name));
        out /= part, parts++;
        if (end == name.size()) return out;
        name.remove_prefix(end + 1);
    }
    throw FormatError(parts ? "a file's name ends with a folder" : "a file without a name");
}

}  // namespace rerun

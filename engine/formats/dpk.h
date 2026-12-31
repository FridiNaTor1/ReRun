#pragma once

#include <filesystem>
#include <map>
#include <string_view>
#include <vector>

#include "io/byte_reader.h"

namespace rerun {

// The HD archive has its index before the payload. Keep only that index in memory.
struct DpkFile {
    uint64_t offset, size;
};

using DpkIndex = std::map<std::string, DpkFile>;  // lower-case paths separated by /
DpkIndex readDpkIndex(Bytes headerAndIndex, uint64_t fileSize);

class DpkArchive {
public:
    explicit DpkArchive(const std::filesystem::path& path);
    const std::filesystem::path& path() const { return path_; }
    const DpkIndex& files() const { return files_; }
    std::vector<uint8_t> read(std::string_view name) const;

private:
    std::filesystem::path path_;
    DpkIndex files_;
};

}  // namespace rerun

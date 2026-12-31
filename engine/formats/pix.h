#pragma once
// .pix: a level's (or a cutscene's) files packed into compressed blocks. Loader in the original: 0x18afc0 and 0x18d460's callers.
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "io/byte_reader.h"

namespace rerun {

struct PixFile {
    std::string name;  // as on the disc: rtd\texture\greyrock0.dds
    uint32_t block = 0;
    uint32_t offset = 0;
    uint32_t size = 0;
};

class PixArchive {
public:
    static PixArchive open(const std::filesystem::path& path);
    static PixArchive parse(Bytes file);

    // Of files that were made here
    static PixArchive of(std::vector<std::pair<std::string, std::vector<uint8_t>>> files);

    const std::vector<PixFile>& files() const { return files_; }
    Bytes data(const PixFile& file) const { return Bytes(blocks_[file.block]).subspan(file.offset, file.size); }
    size_t blockCount() const { return blocks_.size(); }

private:
    std::vector<std::vector<uint8_t>> blocks_;
    std::vector<PixFile> files_;
};

}  // namespace rerun

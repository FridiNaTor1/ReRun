#pragma once
// Images of the GameCube's discs: as they are (ISO, GCM), with blocks left out (CISO), or compressed (GCZ, RVZ).
// After the documentation of the formats: https://wiibrew.org/wiki/Gamecube_disc, docs/WiaAndRvz.md of Dolphin
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <vector>

#include "source_internal.h"

namespace rerun::install::detail {

class CubeDisc {
public:
    // `kind`: None if the file is no such image, Packed if it is compressed in a way that we do not read, Broken or Whole. Null unless Whole
    static std::shared_ptr<const CubeDisc> open(const std::filesystem::path& path, Image& kind);

    uint64_t size() const { return size_; }
    // Blocks of this size are decoded as a whole; 0: the image is the disc
    uint32_t blockSize() const { return block_; }
    bool readBlock(std::ifstream& in, uint64_t index, std::vector<char>& out) const;

private:
    enum class Kind { Plain, Ciso, Gcz, Rvz };
    struct Group {
        uint64_t offset = 0;
        uint32_t bytes = 0, unpacked = 0;  // unpacked: size before its random filling was made; 0: it has none
        bool compressed = false;
    };

    Image readHead(std::ifstream& in, uint64_t file);
    Image readCiso(std::ifstream& in, uint64_t file);
    Image readGcz(std::ifstream& in, uint64_t file);
    Image readRvz(std::ifstream& in, uint64_t file);

    Kind kind_ = Kind::Plain;
    uint64_t size_ = 0;
    uint32_t block_ = 0;
    bool zstd_ = false;
    std::vector<Group> groups_;  // one for each block
    std::vector<char> start_;    // RVZ: the first bytes of the disc are in its head
};

// The disc's files, and its program as sys/main.dol
Image cubeImage(const std::filesystem::path& source, Index& index);

}  // namespace rerun::install::detail

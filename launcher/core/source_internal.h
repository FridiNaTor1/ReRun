#pragma once

#include "source.h"

#include <fstream>
#include <map>
#include <memory>
#include <span>
#include <vector>

namespace rerun::install::detail {

struct File {
    std::string_view name;
    uint64_t size;
    std::string_view hash;
};

class CubeDisc;
struct Location {
    std::filesystem::path path;
    uint64_t offset, size;
    bool mode2 = false;  // in raw sectors of 2352 bytes
    std::shared_ptr<const CubeDisc> disc = nullptr;  // `offset` is one of this disc, which the file at `path` holds
};

using Index = std::map<std::string, Location>;  // lower-case disc names
std::vector<File> manifest(Version version);
bool validManifest(std::span<const File> files);
// What a file is as an image of one kind: not one at all, one with all its files in the index, one that is
// broken, one with something in it that no disc of ours has, or one that is compressed in a way that we do not read
enum class Image { None, Whole, Broken, Strange, Packed };
Image ps2Image(const std::filesystem::path& source, Index& index, std::string& missing);  // missing: the image that a CUE names
bool readChunk(std::ifstream& in, std::span<char> bytes, bool mode2);

// A file from wherever it is, from its beginning on
class Reader {
public:
    explicit Reader(const Location& from);
    bool read(std::span<char> bytes);
    bool failed() const { return !in_; }  // the medium, not what is on it

private:
    const Location& from_;
    std::ifstream in_;
    uint64_t at_ = 0;
    std::vector<char> block_;
    uint64_t which_ = ~uint64_t{0};
};
Source inspect(const std::filesystem::path& source, Index& index);

}  // namespace rerun::install::detail

#pragma once
// smallFiles.dat: the vertex and pixel programs, fonts, beat marks and text files that the program keeps in memory.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "io/byte_reader.h"

namespace rerun {

struct SmallFile {
    std::string name;
    uint32_t offset = 0;
    uint32_t size = 0;
};

class SmallFiles {
public:
    static SmallFiles open(const std::filesystem::path& path);
    static SmallFiles parse(std::vector<uint8_t> file);

    const std::vector<SmallFile>& files() const { return files_; }
    Bytes data(const SmallFile& file) const { return Bytes(data_).subspan(file.offset, file.size); }
    // Empty when there is no such file
    Bytes find(std::string_view name) const;

private:
    std::vector<uint8_t> data_;
    std::vector<SmallFile> files_;
};

}  // namespace rerun

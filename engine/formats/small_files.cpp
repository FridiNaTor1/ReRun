#include "formats/small_files.h"

#include "io/file.h"
#include "io/text.h"

namespace rerun {

SmallFiles SmallFiles::open(const std::filesystem::path& path) { return parse(readFile(path)); }

SmallFiles SmallFiles::parse(std::vector<uint8_t> file) {
    SmallFiles out;
    out.data_ = std::move(file);
    ByteReader in(out.data_);
    // The list ends where the first file begins
    const uint32_t listEnd = le32(in.bytes(4).data());
    in.seek(0);
    while (in.at() < listEnd) {
        SmallFile entry;
        entry.offset = in.u32();
        const uint8_t length = in.u8();
        entry.name = in.zstring();
        if (entry.name.size() != length || entry.offset > out.data_.size()) throw FormatError("small files list is broken");
        if (!out.files_.empty()) {
            if (entry.offset < out.files_.back().offset) throw FormatError("small files are out of order");
            out.files_.back().size = entry.offset - out.files_.back().offset;
        }
        out.files_.push_back(std::move(entry));
    }
    // The last entry has no name: it marks the end
    if (in.at() != listEnd || out.files_.empty()) throw FormatError("small files list has a wrong length");
    out.files_.back().size = static_cast<uint32_t>(out.data_.size()) - out.files_.back().offset;
    return out;
}

Bytes SmallFiles::find(std::string_view name) const {
    for (const SmallFile& file : files_)
        if (sameText(file.name, name)) return data(file);
    return {};
}

}  // namespace rerun

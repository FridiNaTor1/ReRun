#include "formats/dpk.h"

#include <algorithm>
#include <fstream>
#include <set>

#include "io/file.h"
#include "io/text.h"

namespace rerun {
namespace {

uint64_t big64(ByteReader& in) {
    uint64_t v = 0;
    for (const auto b : in.bytes(8)) v = (v << 8) | b;
    return v;
}

void check(bool ok) {
    if (!ok) throw FormatError("invalid DPK directory");
}

uint64_t payload(ByteReader& in) {
    check(in.u32() == 0x424b5044);  // DPKB
    in.bytes(20);
    const auto offset = big64(in);
    check(offset >= 72 && offset <= 8 * 1024 * 1024);
    return offset;
}

}  // namespace

DpkIndex readDpkIndex(Bytes bytes, uint64_t fileSize) {
    ByteReader header(bytes);
    const auto data = payload(header);
    check(data <= bytes.size() && data <= fileSize);
    const auto span = big64(header);  // includes final sector padding, even if missing from the file
    const auto section = [&]() {
        const auto offset = big64(header), length = big64(header);
        check(offset >= 72 && offset <= data && length <= data - offset);
        return bytes.subspan(static_cast<size_t>(offset), static_cast<size_t>(length));
    };
    const auto names = section();
    ByteReader table(section());
    const auto count = big64(table);
    check(count && count <= 65536 && count * 40 == table.left());

    DpkIndex files;
    std::set<std::string> paths;
    std::vector<size_t> parent(count, count);
    std::vector<std::string> folders(count);
    for (size_t i = 0; i < count; ++i) {
        const auto at = big64(table);
        big64(table);
        const auto type = big64(table), first = big64(table), length = big64(table);
        check(at < names.size() && (i == 0 ? type == 0 : parent[i] < i && (type == 1 || type == 2)));
        const auto tail = names.subspan(static_cast<size_t>(at));
        ByteReader text(tail.first(std::min<size_t>(256, tail.size())));
        auto name = lowerText(text.zstring());
        if (i) {
            check(!name.empty() && name != "." && name != ".." && name.find_first_of("/\\:") == name.npos);
            name = folders[parent[i]] + name;
            check(name.size() <= 1024 && paths.insert(name).second);
        } else check(name.empty());

        if (type == 2) {
            check(first <= span && length <= span - first && first <= fileSize - data && length <= fileSize - data - first);
            files.emplace(std::move(name), DpkFile{data + first, length});
        } else {
            check(first <= count && length <= count - first && (!length || first > i));
            folders[i] = i ? name + "/" : "";
            for (size_t child = first; child < first + length; ++child) {
                check(parent[child] == count);
                parent[child] = i;
            }
        }
    }
    return files;
}

DpkArchive::DpkArchive(const std::filesystem::path& path) : path_(path) {
    const auto start = readStart(path, 32);
    ByteReader in(start);
    files_ = readDpkIndex(readStart(path, static_cast<size_t>(payload(in))), std::filesystem::file_size(path));
}

std::vector<uint8_t> DpkArchive::read(std::string_view name) const {
    const auto it = files_.find(lowerText(name));
    if (it == files_.end()) throw FormatError("missing DPK member " + std::string(name));
    const auto [offset, length] = it->second;
    std::ifstream in(path_, std::ios::binary);
    in.seekg(static_cast<std::streamoff>(offset));
    std::vector<uint8_t> bytes(length);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(length)))
        throw FormatError("cannot read DPK member " + it->first);
    return bytes;
}

}  // namespace rerun

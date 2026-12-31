#include "gamecube.h"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstring>

#include "io/byte_reader.h"
#include "io/file.h"
#include "io/text.h"
#include "zstd.h"

namespace fs = std::filesystem;

namespace rerun::install::detail {
namespace {

constexpr uint64_t kDisc = 1459978240;  // 712,880 sectors of 2048 bytes: no disc of the console is larger
constexpr uint32_t kMagic = 0xc2339f3d, kLargestBlock = 16 << 20;

uint32_t be32(const char* p) {
    uint32_t out = 0;
    for (int i = 0; i < 4; i++) out = out << 8 | static_cast<uint8_t>(p[i]);
    return out;
}
uint64_t be64(const char* p) { return uint64_t{be32(p)} << 32 | be32(p + 4); }
uint32_t little32(const char* p) { return le32(reinterpret_cast<const uint8_t*>(p)); }
uint64_t little64(const char* p) { return uint64_t{little32(p + 4)} << 32 | little32(p); }

bool readAt(std::ifstream& in, uint64_t at, std::span<char> out) {
    in.clear();
    in.seekg(static_cast<std::streamoff>(at));
    return bool(in.read(out.data(), static_cast<std::streamsize>(out.size())));
}

bool isDisc(std::span<const char> head) { return head.size() >= 0x20 && be32(head.data() + 0x1c) == kMagic; }

// What the console's own tools fill the empty parts of a disc with: a lagged Fibonacci generator over 521 words, which begins anew with each 32 KiB
class Filling {
public:
    explicit Filling(const char* seed) {
        for (size_t i = 0; i < kSeed; i++) words_[i] = be32(seed + 4 * i);
        for (size_t i = kSeed; i < kWords; i++) words_[i] = words_[i - 17] << 23 ^ words_[i - 16] >> 9 ^ words_[i - 1];
        for (int i = 0; i < 4; i++) step();
    }
    void write(uint64_t at, std::span<char> out) {
        size_t skip = at % 0x8000;
        for (; skip >= kWords * 4; skip -= kWords * 4) step();
        for (char& byte : out) {
            if (skip == kWords * 4) step(), skip = 0;
            const uint32_t word = words_[skip / 4];
            constexpr int shift[] = {24, 18, 8, 0};
            byte = static_cast<char>(word >> shift[skip++ % 4]);
        }
    }
    static constexpr size_t kSeed = 17;

private:
    static constexpr size_t kWords = 521, kLag = 32;
    void step() {
        for (size_t i = 0; i < kLag; i++) words_[i] ^= words_[i + kWords - kLag];
        for (size_t i = kLag; i < kWords; i++) words_[i] ^= words_[i - kLag];
    }
    std::array<uint32_t, kWords> words_;
};

// Pieces of data and of filling: `at` is where the block begins on the disc
bool unpack(std::span<const char> in, uint64_t at, std::span<char> out) {
    size_t from = 0, to = 0;
    while (to < out.size()) {
        if (in.size() - from < 4) return false;
        const uint32_t word = be32(in.data() + from), size = word & 0x7fffffff;
        from += 4;
        if (size > out.size() - to) return false;
        if (word >> 31) {
            if (in.size() - from < Filling::kSeed * 4) return false;
            Filling(in.data() + from).write(at + to, out.subspan(to, size));
            from += Filling::kSeed * 4;
        } else {
            if (size > in.size() - from) return false;
            std::copy_n(in.data() + from, size, out.data() + to);
            from += size;
        }
        to += size;
    }
    return true;
}

}  // namespace

std::shared_ptr<const CubeDisc> CubeDisc::open(const fs::path& path, Image& kind) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::ios_base::failure("cannot open image");
    auto disc = std::make_shared<CubeDisc>();
    kind = disc->readHead(in, fs::file_size(path));
    if (kind == Image::Whole && disc->kind_ != Kind::Plain && disc->kind_ != Kind::Rvz) {
        std::vector<char> first;
        if (!disc->readBlock(in, 0, first)) kind = Image::Broken;
        else if (!isDisc(first)) kind = Image::Packed;  // of another console
    }
    return kind == Image::Whole ? disc : nullptr;
}

Image CubeDisc::readHead(std::ifstream& in, uint64_t file) {
    std::array<char, 0x20> head{};
    if (file < 0x440 || !readAt(in, 0, head)) return Image::None;
    const std::string_view magic(head.data(), 4);
    if (magic == "CISO") return readCiso(in, file);
    if (little32(head.data()) == 0xb10bc001) return readGcz(in, file);
    if (magic == "RVZ\1") return readRvz(in, file);
    if (magic == "WIA\1") return Image::Packed;
    if (!isDisc(head)) return Image::None;
    size_ = file;
    return Image::Whole;
}

// 32 KiB of head: the size of a block, and a byte for each that says whether it is there
Image CubeDisc::readCiso(std::ifstream& in, uint64_t file) {
    std::vector<char> head(0x8000);
    if (file < head.size() || !readAt(in, 0, head)) return Image::Packed;
    kind_ = Kind::Ciso, block_ = little32(head.data() + 4);
    if (block_ < 0x8000 || block_ > kLargestBlock || block_ % 0x8000) return Image::Packed;  // the PlayStation Portable's of the same name
    uint64_t at = head.size();
    for (size_t i = 8; i < head.size() && groups_.size() * uint64_t{block_} < kDisc; i++) {
        auto& group = groups_.emplace_back();
        if (!head[i]) continue;
        group.offset = at, group.bytes = static_cast<uint32_t>(std::min<uint64_t>(block_, file - std::min(at, file)));
        at += block_;
    }
    size_ = kDisc;
    return Image::Whole;
}

// Blocks of zlib. The highest bit of a place says that a block did not get smaller
Image CubeDisc::readGcz(std::ifstream& in, uint64_t file) {
    std::array<char, 32> head{};
    if (!readAt(in, 0, head)) return Image::Broken;
    kind_ = Kind::Gcz, size_ = little64(head.data() + 16), block_ = little32(head.data() + 24);
    const uint64_t packed = little64(head.data() + 8), blocks = little32(head.data() + 28);
    if (little32(head.data() + 4)) return Image::Packed;  // not the GameCube's
    if (!block_ || block_ > kLargestBlock || size_ > kDisc || blocks != (size_ + block_ - 1) / block_) return Image::Broken;
    const uint64_t data = head.size() + 12 * blocks;
    if (data > file || packed > file - data) return Image::Broken;
    std::vector<char> places(8 * blocks);
    if (!readAt(in, head.size(), places)) return Image::Broken;
    for (size_t i = 0; i < blocks; i++) {
        const auto place = [&](size_t of) { return of == blocks ? packed : little64(places.data() + 8 * of) & ~(uint64_t{1} << 63); };
        const uint64_t begin = place(i), end = place(i + 1);
        if (begin > end || end > packed || end - begin > 2 * uint64_t{block_}) return Image::Broken;
        groups_.push_back({data + begin, static_cast<uint32_t>(end - begin), 0, !(little64(places.data() + 8 * i) >> 63)});
    }
    return Image::Whole;
}

Image CubeDisc::readRvz(std::ifstream& in, uint64_t file) {
    std::vector<char> head(0x48 + 0xdc);
    if (file < head.size() || !readAt(in, 0, head)) return Image::Broken;
    const char* const disc = head.data() + 0x48;
    kind_ = Kind::Rvz, size_ = be64(head.data() + 0x24), block_ = be32(disc + 12);
    if (be32(head.data() + 8) > 0x01000000 || be32(head.data() + 12) < 0xd4) return Image::Packed;  // for later programs only
    const uint32_t type = be32(disc), way = be32(disc + 4);
    if (type != 1) return Image::Packed;  // the Wii's
    if (way != 0 && way != 5) return Image::Packed;  // bzip2, LZMA and LZMA2: hardly ever used here
    zstd_ = way == 5;
    if (size_ > kDisc || be64(head.data() + 0x2c) > file || block_ < 0x8000 || block_ > kLargestBlock || block_ % 0x8000) return Image::Broken;
    start_.assign(disc + 16, disc + 16 + 0x80);
    if (!isDisc(start_)) return Image::Broken;

    const auto table = [&](uint32_t count, uint64_t at, uint32_t bytes, uint32_t entry, std::vector<char>& out) {
        out.resize(uint64_t{count} * entry);
        if (at > file || bytes > file - at) return false;
        if (!zstd_) return bytes >= out.size() && readAt(in, at, out);
        std::vector<char> from(bytes);
        return readAt(in, at, from) && ZSTD_decompress(out.data(), out.size(), from.data(), from.size()) == out.size();
    };
    const uint32_t areas = be32(disc + 0xb4), groups = be32(disc + 0xc4);
    const uint64_t blocks = (size_ + block_ - 1) / block_;
    std::vector<char> area, group;
    if (areas > 64 || groups > blocks + areas || be32(disc + 0xc0) > file || be32(disc + 0xd0) > file ||
        !table(areas, be64(disc + 0xb8), be32(disc + 0xc0), 24, area) || !table(groups, be64(disc + 0xc8), be32(disc + 0xd0), 12, group)) return Image::Broken;
    groups_.resize(blocks);
    for (uint32_t i = 0; i < areas; i++) {
        const char* const p = area.data() + 24 * i;
        const uint64_t begin = be64(p) / 0x8000 * 0x8000, end = be64(p) + be64(p + 8);  // the head has what comes before, but counts from the sector
        const uint32_t first = be32(p + 16), count = be32(p + 20);
        if (begin % block_ || end < begin || end > size_ || count != (end - begin + block_ - 1) / block_ || first > groups || count > groups - first) return Image::Broken;
        for (uint32_t k = 0; k < count; k++) {
            const char* const g = group.data() + 12 * uint64_t{first + k};
            const Group one{uint64_t{be32(g)} << 2, be32(g + 4) & 0x7fffffff, be32(g + 8), be32(g + 4) >> 31 != 0};
            if (one.offset > file || one.bytes > file - one.offset || one.bytes > 2 * uint64_t{block_} || one.unpacked > 2 * uint64_t{block_}) return Image::Broken;
            groups_[begin / block_ + k] = one;
        }
    }
    return Image::Whole;
}

bool CubeDisc::readBlock(std::ifstream& in, uint64_t index, std::vector<char>& out) const {
    const Group& group = groups_.at(index);
    const uint64_t begin = index * block_;
    out.assign(std::min<uint64_t>(block_, size_ - begin), 0);
    std::vector<char> raw(group.bytes), plain;
    if (!raw.empty() && !readAt(in, group.offset, raw)) return false;
    if (kind_ == Kind::Gcz) {
        uLongf size = static_cast<uLongf>(out.size());
        if (group.compressed) return uncompress(reinterpret_cast<Bytef*>(out.data()), &size, reinterpret_cast<const Bytef*>(raw.data()), static_cast<uLong>(raw.size())) == Z_OK && size == out.size();
        if (raw.size() != out.size()) return false;
        out = std::move(raw);
    } else if (raw.empty()) {
        // Zeros
    } else if (kind_ == Kind::Ciso) {
        std::copy_n(raw.begin(), std::min(raw.size(), out.size()), out.begin());
    } else {
        if (group.compressed) {
            plain.resize(group.unpacked ? group.unpacked : out.size());
            if (ZSTD_decompress(plain.data(), plain.size(), raw.data(), raw.size()) != plain.size()) return false;
        } else plain = std::move(raw);
        if (group.unpacked) {
            if (!unpack(plain, begin, out)) return false;
        } else if (plain.size() != out.size()) {
            return false;
        } else out = std::move(plain);
    }
    if (!index) std::copy(start_.begin(), start_.end(), out.begin());
    return true;
}

Reader::Reader(const Location& from) : from_(from), in_(from.path, std::ios::binary) {
    if (!from.disc) in_.seekg(static_cast<std::streamoff>(from.offset));
}

bool Reader::read(std::span<char> bytes) {
    if (!from_.disc) return readChunk(in_, bytes, from_.mode2);
    const CubeDisc& disc = *from_.disc;
    while (!bytes.empty()) {
        const uint64_t at = from_.offset + at_;
        if (at >= disc.size()) return false;
        size_t count = bytes.size();
        if (const uint32_t size = disc.blockSize()) {
            if (which_ != at / size) {
                which_ = ~uint64_t{0};
                if (!disc.readBlock(in_, at / size, block_)) return false;
                which_ = at / size;
            }
            count = std::min(count, block_.size() - static_cast<size_t>(at % size));
            std::copy_n(block_.data() + at % size, count, bytes.data());
        } else if (!readAt(in_, at, bytes)) return false;
        at_ += count, bytes = bytes.subspan(count);
    }
    return true;
}

Image cubeImage(const fs::path& source, Index& index) {
    Image kind = Image::None;
    const auto disc = CubeDisc::open(source, kind);
    if (!disc) return kind;
    const auto part = [&](uint64_t at, std::vector<char>& out) {
        const Location place{source, at, out.size(), false, disc};
        return at <= disc->size() && out.size() <= disc->size() - at && Reader(place).read(out);
    };
    std::vector<char> head(0x440), program(0x100);
    if (!part(0, head)) return Image::Broken;
    const uint32_t code = be32(head.data() + 0x420), list = be32(head.data() + 0x424), bytes = be32(head.data() + 0x428);
    if (bytes < 12 || bytes > (4 << 20)) return Image::Broken;
    std::vector<char> table(bytes);
    if (!part(list, table) || !part(code, program)) return Image::Broken;

    // The program ends behind the last of its 18 sections
    uint64_t length = program.size();
    for (size_t i = 0; i < 18; i++)
        if (const uint32_t size = be32(program.data() + 0x90 + 4 * i)) length = std::max(length, uint64_t{be32(program.data() + 4 * i)} + size);
    if (length > disc->size() - code) return Image::Broken;
    index.emplace("sys/main.dol", Location{source, code, length, false, disc});

    // Entries of 12 bytes, then their names. A folder says where the first entry behind it is
    const uint32_t entries = be32(table.data() + 8);
    if (!entries || entries > 4096 || uint64_t{entries} * 12 > table.size() || table.back() != 0) return Image::Broken;
    std::vector<std::pair<uint32_t, std::string>> folders{{entries, ""}};
    for (uint32_t i = 1; i < entries; i++) {
        while (i >= folders.back().first) folders.pop_back();
        const char* const p = table.data() + size_t{12} * i;
        const uint64_t text = uint64_t{12} * entries + (be32(p) & 0xffffff);
        if (text >= table.size()) return Image::Broken;
        const std::string_view name(table.data() + text);
        if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:") != name.npos) return Image::Broken;
        const std::string key = folders.back().second + lowerText(name);
        if (key.size() > 1024) return Image::Broken;
        const uint32_t first = be32(p + 4), second = be32(p + 8);
        if (p[0]) {
            if (second <= i || second > folders.back().first || folders.size() > 16) return Image::Broken;
            folders.emplace_back(second, key + "/");
        } else if (first > disc->size() || second > disc->size() - first || !index.emplace(key, Location{source, first, second, false, disc}).second) {
            return Image::Broken;
        }
    }
    return Image::Whole;
}

}  // namespace rerun::install::detail

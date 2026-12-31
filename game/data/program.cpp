#include "data/program.h"

#include "io/file.h"

namespace rerun {
namespace {

// The port's text keys and credits store USA addresses. For the European link,
// match the referenced strings including their terminators. Unmatched rows
// use the translation file. Do not apply a single delta to a whole section.
std::optional<uint32_t> europeText(uint32_t address) {
    struct Range { uint32_t first, last, delta; };
    static constexpr Range ranges[] = {
        {0x2750fc, 0x2752a0, 0x6018}, {0x275320, 0x276124, 0x60a8},
        {0x276310, 0x276310, 0x60a8}, {0x276480, 0x276490, 0x60e0},
        {0x2765c8, 0x2765c8, 0x76b8}, {0x276618, 0x276618, 0x609c},
        {0x2766c4, 0x2768e0, 0x6098}, {0x276c6c, 0x276f34, 0x60b0},
        {0x277150, 0x27716c, 0x61f4}, {0x277180, 0x277180, 0x61fa},
        {0x2771fc, 0x27736c, 0x61f8}, {0x277558, 0x277788, 0x6250},
        {0x277950, 0x2779c0, 0x6258}, {0x277a28, 0x277a28, 0x62a8},
        {0x277a5c, 0x277a5c, 0x62ac}, {0x277a98, 0x277a98, 0x62a8},
        {0x277ae0, 0x277b18, 0x62ac}, {0x277f88, 0x277f88, 0x632c},
        {0x277fc8, 0x279a20, 0x6330}, {0x279b44, 0x279f9c, 0x6340},
        {0x27a1b0, 0x27a1b0, 0xf2ae}, {0x27a5b4, 0x27a854, 0x6430},
        {0x2830c0, 0x283128, 0x6568}, {0x288c00, 0x289d0c, 0x6628},
        {0x2b29fc, 0x2b29fc, 0x68d8}
    };
    for (const auto& range : ranges)
        if (address >= range.first && address <= range.last) return address + range.delta;
    return std::nullopt;
}

}  // namespace

void appendUtf8(std::string& out, uint32_t letter) {
    if (letter < 0x80) out += static_cast<char>(letter);
    else if (letter < 0x800) out += static_cast<char>(0xc0 | letter >> 6), out += static_cast<char>(0x80 | (letter & 0x3f));
    else out += static_cast<char>(0xe0 | letter >> 12), out += static_cast<char>(0x80 | (letter >> 6 & 0x3f)), out += static_cast<char>(0x80 | (letter & 0x3f));
}

uint32_t littleEndian(Bytes data, size_t at, size_t bytes) {
    uint32_t v = 0;
    for (size_t i = 0; i < bytes && at + i < data.size(); i++) v |= static_cast<uint32_t>(data[at + i]) << 8 * i;
    return v;
}

LaterProgram::LaterProgram(const Disc& disc) {
    if (disc.layout() == pita::Layout::Xbox) return;
    hd_ = disc.layout() == pita::Layout::HD;
    auto path = disc.path(hd_ ? "USRDIR/EBOOT.ELF" : "SLES_515.54");
    if (hd_ && path.empty()) path = disc.path("EBOOT.ELF");
    if (path.empty()) return;
    file_ = readFile(path);
    const Bytes file(file_);
    if (file.size() < 20 || le32(file.data()) != 0x464c457f) return;
    // Where the first credit is linked, from the low half of its address.
    // The three HD links move all 27 references by the same amount.
    // The update moves the weapon table by 56 bytes, the credit labels by 48.
    if (hd_) {
        if (file[4] != 2 || file[5] != 2) return;
        if (file.size() == 6840892 && file[0x325e22] == 0x5c && file[0x325e23] == 0xf4) {
            creditBase_ = 0x10000;
            rewards_ = 0x44c160 - 0x10000;
        } else if (file.size() == 6840892 && file[0x325e22] == 0x5d && file[0x325e23] == 0x24) {
            creditBase_ = 0x10000 - 48;
            rewards_ = 0x44c198 - 0x10000;
        } else if (file.size() == 6840612 && file[0x325e4a] == 0x56 && file[0x325e4b] == 0x14) {
            creditBase_ = 0x10000 + 1760;
            rewards_ = 0x44ba80 - 0x10000;
        }
    } else {
        if (file.size() != 2656460 || file[4] != 1 || file[5] != 1 || le16(file.data() + 0x2429c) != 0xf370) return;
        creditBase_ = 0xfff00;
        rewards_ = 0x350bb0 - 0xfff00;
    }
}

std::optional<std::string> LaterProgram::creditText(uint32_t address) const {
    if (!there() || address < creditBase_) return {};
    std::string words;
    for (size_t at = address - creditBase_; at + 2 <= file_.size() && words.size() <= 8192; at += 2) {
        const uint32_t c = hd_ ? file_[at] * 256u + file_[at + 1] : le16(file_.data() + at);
        if (!c) return words;
        if (c != '\r') appendUtf8(words, c);
    }
    return {};
}

std::optional<std::array<int, 2>> LaterProgram::arenaWeapons(size_t world, size_t place) const {
    if (!there() || world >= 4 || place >= 4) return {};
    // rh_winController, SLES 218f10 and HD Europe 37f490. Two signed words per arena.
    size_t at = rewards_ + 32 * place + 8 * world;
    if (at + 8 > file_.size()) return {};
    std::array<int, 2> pair{};
    for (int& weapon : pair) {
        const uint8_t* p = file_.data() + at;
        const uint32_t id = hd_ ? (uint32_t{p[0]} << 24 | p[1] << 16 | p[2] << 8 | p[3]) : le32(p);
        if (id >= 32 && id != UINT32_MAX) return {};
        weapon = id == UINT32_MAX ? -1 : static_cast<int>(id);
        at += 4;
    }
    return pair;
}

Program::Program(const Disc& disc) {
    if (disc.gameCube()) {
        const auto program = disc.path("sys/main.dol");
        if (program.empty()) return;
        file_ = readFile(program);
        europe_ = file_.size() == 2635360;
        if (!europe_ && file_.size() != 2706752) return;
        gameCube_ = true;
        const auto word = [&](size_t at) { return uint32_t{file_[at]} << 24 | uint32_t{file_[at + 1]} << 16 | uint32_t{file_[at + 2]} << 8 | file_[at + 3]; };
        for (size_t i = 0; i < 18; i++)
            if (const uint32_t size = word(0x90 + 4 * i)) sections_.push_back({word(0x48 + 4 * i), word(4 * i), size});
        return;
    }
    const std::filesystem::path path = disc.path("default.xbe");
    if (path.empty()) return;
    file_ = readFile(path);
    constexpr uint32_t kMagic = 0x48454258, kUsa = 0x3bb3af1f, kEur = 0x3c9f61f2, kEntrySize = 0x38;  // when it was linked, seconds since 1970
    const Bytes data(file_);
    const auto made = littleEndian(data, 0x114, 4);
    if (littleEndian(data, 0, 4) != kMagic || (made != kUsa && made != kEur)) return;
    europe_ = made == kEur;
    const uint32_t base = littleEndian(data, 0x104, 4);
    const uint32_t count = littleEndian(data, 0x11c, 4), table = littleEndian(data, 0x120, 4) - base;
    for (uint32_t i = 0; i < count && i < 64; i++) {
        const uint32_t at = table + i * kEntrySize;
        sections_.push_back({littleEndian(data, at + 4, 4), littleEndian(data, at + 12, 4), littleEndian(data, at + 16, 4)});
    }
}

std::optional<std::string> Program::text(uint32_t address, bool wide) const {
    if (gameCube_) {
        if (europe_) address -= 0x11e68;  // all of the credits
    } else if (europe_) {
        const auto translated = europeText(address);
        if (!translated) return std::nullopt;
        address = *translated;
    }
    const size_t letter = wide ? 2 : 1;
    for (const Section& s : sections_) {
        if (address < s.address || address - s.address >= s.size) continue;
        std::string out;
        for (size_t at = s.file + (address - s.address); at + letter <= file_.size() && out.size() < 1000; at += letter) {
            const uint32_t c = gameCube_ && wide ? file_[at] * 256u + file_[at + 1] : littleEndian(file_, at, letter);
            if (!c) return out;
            appendUtf8(out, c);
        }
    }
    return std::nullopt;
}

}  // namespace rerun

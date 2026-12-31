#pragma once
// Reads the game's little-endian data byte by byte, so it works the same on every processor.
// Going past the end throws: a file that does not fit its layout is an error, not zeros.
#include <bit>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>

namespace rerun {

struct FormatError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

using Bytes = std::span<const uint8_t>;

inline uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
inline uint32_t le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
                  static_cast<uint32_t>(p[3]) << 24;
}
inline float leFloat(const uint8_t* p) { return std::bit_cast<float>(le32(p)); }

class ByteReader {
public:
    explicit ByteReader(Bytes data, size_t at = 0) : data_(data), at_(at) {}

    size_t at() const { return at_; }
    size_t left() const { return at_ < data_.size() ? data_.size() - at_ : 0; }
    void seek(size_t at) { at_ = at; }

    Bytes bytes(size_t count) {
        if (count > left()) throw FormatError("data ends at " + std::to_string(data_.size()) + ", needs " + std::to_string(count) + " bytes at " + std::to_string(at_));
        Bytes out = data_.subspan(at_, count);
        at_ += count;
        return out;
    }
    uint8_t u8() { return bytes(1)[0]; }
    uint16_t u16() { return le16(bytes(2).data()); }
    int16_t i16() { return static_cast<int16_t>(u16()); }
    uint32_t u32() { return le32(bytes(4).data()); }
    float f32() { return leFloat(bytes(4).data()); }

    // Text up to and with its closing zero
    std::string zstring() {
        std::string out;
        while (const uint8_t c = u8()) out.push_back(static_cast<char>(c));
        return out;
    }

    // Single bits lie between the bytes: a byte of eight is read when the last one is used up (0x176b60 in the original)
    bool bit() {
        bits_ >>= 1;
        if (bits_ == 1) bits_ = u8() | 0x100u;
        return bits_ & 1;
    }

    // Where it stands within such a byte: for a file from which a part was taken out
    uint32_t bitPlace() const { return bits_; }
    void setBitPlace(uint32_t place) { bits_ = place; }

    // A count that says how many items of a size follow; checked before anything is reserved
    uint32_t count(size_t itemSize) {
        const uint32_t n = u32();
        if (itemSize && n > left() / itemSize) throw FormatError("count " + std::to_string(n) + " is larger than the data");
        return n;
    }

private:
    Bytes data_;
    size_t at_ = 0;
    uint32_t bits_ = 2;
};

}  // namespace rerun

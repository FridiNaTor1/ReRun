#include "formats/wave.h"

#include <algorithm>
#include <array>
#include <utility>

namespace rerun {
namespace {

// The step tables of IMA ADPCM
constexpr std::array<int, 89> kSteps{
    7,    8,    9,    10,   11,   12,   13,   14,   16,   17,   19,   21,   23,   25,   28,   31,    34,    37,
    41,   45,   50,   55,   60,   66,   73,   80,   88,   97,   107,  118,  130,  143,  157,  173,   190,   209,
    230,  253,  279,  307,  337,  371,  408,  449,  494,  544,  598,  658,  724,  796,  876,  963,   1060,  1166,
    1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,  5894,  6484,
    7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
constexpr std::array<int, 16> kIndexMove{-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

constexpr size_t kBlockBytes = XboxAdpcm::kBlockBytes;
constexpr size_t kBlockFrames = XboxAdpcm::kBlockFrames;

struct Channel {
    int sample = 0;
    int index = 0;

    int16_t next(int code) {
        const int step = kSteps[static_cast<size_t>(index)];
        int move = step >> 3;
        if (code & 1) move += step >> 2;
        if (code & 2) move += step >> 1;
        if (code & 4) move += step;
        sample = std::clamp(code & 8 ? sample - move : sample + move, -32768, 32767);
        index = std::clamp(index + kIndexMove[static_cast<size_t>(code)], 0, 88);
        return static_cast<int16_t>(sample);
    }
};

constexpr uint32_t tag(const char (&text)[5]) {
    return static_cast<uint32_t>(text[0]) | static_cast<uint32_t>(text[1]) << 8 | static_cast<uint32_t>(text[2]) << 16 |
           static_cast<uint32_t>(text[3]) << 24;
}

void put32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; i++) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
void put16(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v));
    out.push_back(static_cast<uint8_t>(v >> 8));
}

// Loose HD WAVs use mono Microsoft ADPCM. The header carries the predictor pairs,
// the fact chunk gives the exact length before the last block was padded.
Wave readMsAdpcm(Bytes format, Bytes data, uint32_t frames) {
    ByteReader fmt(format);
    fmt.u16();
    if (fmt.u16() != 1) throw FormatError("expected mono Microsoft ADPCM");
    Wave out{1, fmt.u32(), {}};
    fmt.u32();
    const auto blockSize = fmt.u16();
    if (!out.rate || blockSize < 7 || data.size() % blockSize || fmt.u16() != 4)
        throw FormatError("invalid Microsoft ADPCM format");
    ByteReader extra(fmt.bytes(fmt.u16()));
    const auto perBlock = extra.u16(), count = extra.u16();
    if (perBlock != 2 + 2 * (blockSize - 7) || !frames || frames > data.size() / blockSize * perBlock)
        throw FormatError("invalid Microsoft ADPCM length");
    const auto pairs = extra.bytes(4 * count);
    constexpr int adapt[] = {230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230};
    ByteReader in(data);
    while (in.left()) {
        ByteReader block(in.bytes(blockSize));
        const auto predictor = block.u8();
        if (predictor >= count) throw FormatError("unknown Microsoft ADPCM predictor");
        ByteReader pair(pairs, 4 * predictor);
        const int64_t a = pair.i16(), b = pair.i16();
        int64_t delta = block.u16();
        int last = block.i16(), older = block.i16();
        out.samples.push_back(static_cast<int16_t>(older));
        out.samples.push_back(static_cast<int16_t>(last));
        while (block.left()) {
            const auto byte = block.u8();
            for (const int code : {byte >> 4, byte & 15}) {
                const auto sample = (last * a + older * b) / 256 + delta * (code < 8 ? code : code - 16);
                older = last;
                last = static_cast<int>(std::clamp<int64_t>(sample, -32768, 32767));
                out.samples.push_back(static_cast<int16_t>(last));
                delta = std::clamp<int64_t>(delta * adapt[code] / 256, 16, 0x7fffffff);
            }
        }
    }
    out.samples.resize(frames);
    return out;
}

}  // namespace

Wave decodeXboxAdpcm(Bytes data, uint32_t channels, uint32_t rate) {
    if (channels < 1 || channels > 2) throw FormatError("sound with " + std::to_string(channels) + " channels");
    Wave out;
    out.channels = channels;
    out.rate = rate;
    const size_t blocks = data.size() / (kBlockBytes * channels);
    out.samples.resize(blocks * kBlockFrames * channels);
    for (size_t b = 0; b < blocks; b++) {
        const uint8_t* block = &data[b * kBlockBytes * channels];
        int16_t* to = &out.samples[b * kBlockFrames * channels];
        for (uint32_t c = 0; c < channels; c++) {
            Channel state;
            state.sample = static_cast<int16_t>(le16(block + 4 * c));
            state.index = std::min<int>(block[4 * c + 2], 88);
            // The block's first sample is played, its last step is not
            to[c] = static_cast<int16_t>(state.sample);
            const uint8_t* codes = block + 4 * channels;
            for (size_t i = 0; i + 1 < kBlockFrames; i++) {
                const uint8_t pair = codes[i / 8 * 4 * channels + 4 * c + i % 8 / 2];
                to[(i + 1) * channels + c] = state.next(i & 1 ? pair >> 4 : pair & 15);
            }
        }
    }
    return out;
}

Wave decodePs2Adpcm(Bytes data, uint32_t rate) {
    ByteReader in(data);
    constexpr int filters[][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
    Wave out{1, rate, {}};
    int last = 0, older = 0;
    while (in.left()) {
        const auto block = in.bytes(16);
        if (block[1] == 7) break;  // silent end marker, after the last playable block
        const int filter = block[0] >> 4, shift = block[0] & 15;
        if (filter > 4 || shift > 12) throw FormatError("invalid PS2 ADPCM block");
        for (int i = 0; i < 28; ++i) {
            const int code = (block[2 + i / 2] >> ((i % 2) * 4)) & 15;
            const int delta = (code < 8 ? code : code - 16) * (4096 >> shift);
            const int predicted = (last * filters[filter][0] + older * filters[filter][1] + 32) >> 6;
            older = last;
            last = std::clamp(delta + predicted, -32768, 32767);
            out.samples.push_back(static_cast<int16_t>(last));
        }
    }
    return out;
}

Wave readDsp(Bytes file, size_t header) {
    ByteReader in(file);
    std::array<int, 16> pairs;
    for (int& one : pairs) one = in.i16();
    if (in.u16() || in.u16() > 0xff) throw FormatError("invalid DSP ADPCM header");
    int last = in.i16(), older = in.i16();
    in.seek(48);
    const uint32_t first = in.u32(), end = in.u32(), rate = in.u32();
    if (first != 2 || !rate || rate > 48000) throw FormatError("invalid DSP ADPCM header");
    in.seek(header);
    // `end` is the last step's place, with the two of each block's head counted. Files may end up to three steps before
    size_t steps = size_t{end} + 1;
    if (steps > in.left() * 2 + 3 || in.left() * 2 > steps + 16) throw FormatError("invalid DSP ADPCM length");
    steps = std::min(steps, in.left() * 2);
    Wave out{1, rate, {}};
    out.samples.reserve(steps / 16 * 14 + 14);
    while (steps > 2) {
        const Bytes block = in.bytes(std::min<size_t>(in.left(), 8));
        const size_t pair = block[0] >> 4, shift = block[0] & 15;
        if (pair > 7 || shift > 12) throw FormatError("invalid DSP ADPCM block");
        const size_t count = std::min<size_t>(steps, 16);
        for (size_t i = 2; i < count; i++) {
            const int code = i % 2 ? block[i / 2] & 15 : block[i / 2] >> 4;
            const int delta = (code < 8 ? code : code - 16) * (1 << shift);
            const int64_t sum = int64_t{delta} * 2048 + 1024 + int64_t{last} * pairs[2 * pair] + int64_t{older} * pairs[2 * pair + 1];
            older = last;
            last = static_cast<int>(std::clamp<int64_t>(sum >> 11, -32768, 32767));
            out.samples.push_back(static_cast<int16_t>(last));
        }
        steps -= count;
    }
    return out;
}

Wave decodeDtk(Bytes data) {
    constexpr size_t kBlock = 32, kSteps = 28;
    constexpr int filters[][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}};
    if (data.empty() || data.size() % kBlock) throw FormatError("disc music of a wrong length");
    Wave out{2, 48000, {}};
    out.samples.resize(data.size() / kBlock * kSteps * 2);
    int16_t* to = out.samples.data();
    std::array<std::array<int, 2>, 2> past{};  // in 64ths, not yet cut to 16 bits
    for (size_t at = 0; at < data.size(); at += kBlock, to += kSteps * 2) {
        const uint8_t* block = &data[at];
        for (size_t c = 0; c < 2; c++) {
            const int filter = block[c] >> 4, shift = block[c] & 15;
            if (block[c] != block[c + 2] || filter > 3 || shift > 12) throw FormatError("not the disc's own music");
            auto& [last, older] = past[c];
            for (size_t i = 0; i < kSteps; i++) {
                const int code = block[4 + i] >> (4 * c) & 15;
                const int delta = (code < 8 ? code : code - 16) * (4096 >> shift) * 64;
                const auto guess = std::clamp<int64_t>((int64_t{last} * filters[filter][0] + int64_t{older} * filters[filter][1] + 32) >> 6, -0x200000, 0x1fffff);
                older = std::exchange(last, delta + static_cast<int>(guess));
                to[2 * i + c] = static_cast<int16_t>(std::clamp(last >> 6, -32768, 32767));
            }
        }
    }
    return out;
}

Wave readPss(Bytes reference, Bytes bank) {
    if (reference.size() != 12) throw FormatError("invalid PS2 sound reference");
    ByteReader info(reference);
    const auto start = info.u32(), length = info.u32(), rate = info.u32();
    if (!rate || !length || length % 16) throw FormatError("invalid PS2 sound length or rate");
    return decodePs2Adpcm(ByteReader(bank, start).bytes(length), rate);
}

static uint32_t vagRate(Bytes header, uint64_t fileSize) {
    ByteReader in(header);
    if (in.u32() != tag("VAGp")) throw FormatError("missing VAGp header");
    const auto big = [](Bytes b) { return uint32_t{b[0]} << 24 | uint32_t{b[1]} << 16 | b[2] << 8 | b[3]; };
    in.seek(12);
    const auto bytes = big(in.bytes(4)), rate = big(in.bytes(4));
    if (!rate || bytes % 16 || fileSize != 48ull + bytes) throw FormatError("invalid VAGp size or rate");
    return rate;
}

double vagSeconds(Bytes header, uint64_t fileSize) {
    const auto rate = vagRate(header, fileSize);
    return ((fileSize - 48) / 16) * 28.0 / rate;
}

// The HD tracks have one Vorbis stream each. Walk page boundaries so a capture
// pattern inside a packet cannot be mistaken for the final sample position.
double vorbisSeconds(Bytes file) {
    ByteReader in(file);
    uint32_t rate = 0, stream = 0;
    while (in.left()) {
        if (in.u32() != tag("OggS") || in.u8() != 0) throw FormatError("invalid Ogg page");
        const auto flags = in.u8();
        const uint64_t low = in.u32(), high = in.u32();
        const auto serial = in.u32();
        in.bytes(8);
        size_t size = 0;
        for (auto n : in.bytes(in.u8())) size += n;
        ByteReader packet(in.bytes(size));
        if (!rate) {
            if (!(flags & 2) || packet.u8() != 1 || packet.u32() != tag("vorb") || packet.u16() != 0x7369 ||
                packet.u32() || !packet.u8() || !(rate = packet.u32()))
                throw FormatError("invalid Vorbis identification");
            stream = serial;
        } else if (stream != serial || (flags & 2)) throw FormatError("expected one Vorbis stream");
        if (flags & 4) {
            if (in.left() || high >= 0x80000000u) throw FormatError("invalid final Ogg page");
            return static_cast<double>(low | (high << 32)) / rate;
        }
    }
    throw FormatError("missing final Ogg page");
}

XboxAdpcm XboxAdpcm::read(Bytes beginning) {
    ByteReader in(beginning);
    if (in.u32() != tag("RIFF")) throw FormatError("not a RIFF file");
    in.u32();
    if (in.u32() != tag("WAVE")) throw FormatError("not a wave file");
    XboxAdpcm out;
    while (in.left() >= 8) {
        const uint32_t name = in.u32(), size = in.u32();
        if (name == tag("data")) {
            if (out.channels < 1 || out.channels > 2 || !out.rate) break;
            out.start = beginning.size() - in.left(), out.blocks = size / (kBlockBytes * out.channels);
            return out;
        }
        ByteReader chunk(in.bytes(size));
        if (name != tag("fmt ")) continue;
        if (chunk.u16() != 0x69) break;
        out.channels = chunk.u16();
        out.rate = chunk.u32();
    }
    throw FormatError("music of an unknown kind");
}

Wave readWave(Bytes file) {
    if (file.size() >= 48 && le32(file.data()) == tag("VAGp"))
        return decodePs2Adpcm(file.subspan(48), vagRate(file, file.size()));
    ByteReader in(file);
    if (in.u32() != tag("RIFF")) return readDsp(file);  // it has no name of its own
    in.u32();
    if (in.u32() != tag("WAVE")) throw FormatError("not a wave file");
    Bytes fmt;
    uint32_t frames = 0;
    uint32_t kind = 0, channels = 0, rate = 0, bits = 0;
    while (in.left() >= 8) {
        const uint32_t name = in.u32(), size = in.u32();
        if (name == tag("fmt ")) {
            fmt = in.bytes(size);
            ByteReader format(fmt);
            kind = format.u16();
            channels = format.u16();
            rate = format.u32();
            format.bytes(6);
            bits = format.u16();
        } else if (name == tag("fact") && kind == 2) {
            frames = ByteReader(in.bytes(size)).u32();
        } else if (name == tag("data")) {
            const Bytes data = in.bytes(size);
            if (kind == 2) return readMsAdpcm(fmt, data, frames);
            if (kind == 0x69) return decodeXboxAdpcm(data, channels, rate);
            if (kind != 1 || !channels || (bits != 8 && bits != 16)) throw FormatError("wave file of an unknown kind");
            Wave out;
            out.channels = channels;
            out.rate = rate;
            for (size_t i = 0; i + bits / 8 <= data.size(); i += bits / 8)
                out.samples.push_back(bits == 8 ? static_cast<int16_t>((data[i] - 128) * 256) : static_cast<int16_t>(le16(&data[i])));
            return out;
        } else {
            in.bytes(size);
        }
        if (size & 1 && in.left()) in.u8();
    }
    throw FormatError("wave file without samples");
}

std::vector<uint8_t> writeWav(const Wave& wave) {
    std::vector<uint8_t> out;
    const uint32_t bytes = static_cast<uint32_t>(wave.samples.size() * 2);
    put32(out, tag("RIFF"));
    put32(out, 36 + bytes);
    put32(out, tag("WAVE"));
    put32(out, tag("fmt "));
    put32(out, 16);
    put16(out, 1);
    put16(out, wave.channels);
    put32(out, wave.rate);
    put32(out, wave.rate * wave.channels * 2);
    put16(out, wave.channels * 2);
    put16(out, 16);
    put32(out, tag("data"));
    put32(out, bytes);
    for (const int16_t s : wave.samples) put16(out, static_cast<uint16_t>(s));
    return out;
}

}  // namespace rerun

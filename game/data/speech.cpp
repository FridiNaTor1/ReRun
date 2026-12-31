#include "data/speech.h"

#include <array>
#include <string>

#include "data/disc.h"

namespace rerun {
namespace {

constexpr uint32_t kRate = 22050;
// First line of each event, counted from 1 (0x282dec)
constexpr std::array<uint32_t, Speech::kEvents + 1> kFirstLine{1, 21, 36, 46, 61, 71, 81, 85, 95, 100, 104};

}  // namespace

Speech Speech::read(const Disc& disc) {
    if (disc.layout() != pita::Layout::HD) return parse(disc.read("piLaunch/talkToMe.dat"));

    // HD voices/IG_%s/IG_%s_%03d, in voice order (different from menu order).
    constexpr std::string_view names[]{"vio", "dom", "btb", "fle", "fow", "sin", "rod", "wha", "cou", "bri"};
    Speech out;
    out.format_ = Format::Wave;
    for (const auto name : names) {
        const std::string stem = "ig_" + std::string(name);
        const auto prefix = "voices/" + stem + "/" + stem + "_";
        for (uint32_t line = 0; line < kLinesPerDriver; ++line) {
            const auto path = prefix + std::to_string(1000 + line).substr(1) + ".wav";
            Place& place = out.places_.emplace_back();
            if (!disc.hasMember(path)) continue;
            const auto wave = disc.read(path);
            place = {out.file_.size(), wave.size()};
            out.file_.insert(out.file_.end(), wave.begin(), wave.end());
        }
    }
    if (!out.driverCount()) throw FormatError("no HD voices");
    return out;
}

Speech Speech::parse(std::vector<uint8_t> file) {
    Speech out;
    out.file_ = std::move(file);
    // The first sample follows the padded directory. PS2 0x253a50 reads 0x2040 bytes.
    const auto directory = ByteReader(out.file_).u32();
    // The GameCube's has the same length, and a header before each sound.
    const auto isDsp = [&] { return out.file_.size() >= 0x2040 + 52 && le32(&out.file_[0x2040 + 48]) == 2 && !le32(&out.file_[0x2040 + 40]); };
    if (directory == 0x2040) out.format_ = isDsp() ? Format::GameCube : Format::Ps2;
    else if (directory != kPlaces * 8) throw FormatError("unknown speech directory");
    const uint32_t block = out.format_ == Format::Ps2 ? 16 : out.format_ == Format::GameCube ? 1 : XboxAdpcm::kBlockBytes;
    ByteReader in(out.file_);
    for (uint32_t i = 0; i < directory / 8; i++) {
        Place place;
        place.offset = in.u32();
        place.size = in.u32();
        if (place.size && (place.offset < directory || place.size % block))
            throw FormatError("invalid speech block");
        if (place.offset > out.file_.size() || place.size > out.file_.size() - place.offset) throw FormatError("speech goes past its file");
        out.places_.push_back(place);
    }
    return out;
}

uint32_t Speech::driverCount() const {
    uint32_t last = 0;
    for (uint32_t i = 0; i < places_.size(); i++)
        if (places_[i].size) last = i + 1;
    return (last + kLinesPerDriver - 1) / kLinesPerDriver;
}

uint32_t Speech::lineCount(uint32_t event) { return kFirstLine.at(event + 1) - kFirstLine.at(event); }

uint32_t Speech::place(uint32_t driver, uint32_t event, uint32_t line) { return driver * kLinesPerDriver + kFirstLine.at(event) - 1 + line; }

Wave Speech::line(uint32_t place) const {
    const Place& p = places_.at(place);
    const auto data = Bytes(file_).subspan(p.offset, p.size);
    if (format_ == Format::Wave) return readWave(data);
    if (format_ == Format::GameCube) return readDsp(data, 64);
    if (format_ == Format::Ps2) return decodePs2Adpcm(data, kRate);
    return decodeXboxAdpcm(data, 1, kRate);
}

}  // namespace rerun

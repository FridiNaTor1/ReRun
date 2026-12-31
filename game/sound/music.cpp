#include "sound/music.h"

#include <algorithm>
#include <bit>
#include <cstring>

#ifdef RERUN_VORBISFILE
#include <vorbis/vorbisfile.h>
#endif

#include "io/text.h"

namespace rerun::sound {
namespace {

#ifdef RERUN_VORBISFILE
size_t readPacket(void* out, size_t size, size_t count, void* source) {
    auto& bytes = *static_cast<Bytes*>(source);
    if (!size) return 0;
    count = std::min(count, bytes.size() / size);
    if (count) std::memcpy(out, bytes.data(), count * size);
    bytes = bytes.subspan(count * size);
    return count;
}

Wave vorbis(Bytes file) {
    OggVorbis_File stream{};
    if (ov_open_callbacks(&file, &stream, nullptr, 0, {readPacket, nullptr, nullptr, nullptr}))
        throw FormatError("cannot open HD music");
    const std::unique_ptr<OggVorbis_File, decltype(&ov_clear)> close(&stream, ov_clear);
    const auto* info = ov_info(&stream, -1);
    if (!info || info->channels < 1 || info->channels > 2 || info->rate <= 0)
        throw FormatError("unsupported HD music");
    Wave out{static_cast<uint32_t>(info->channels), static_cast<uint32_t>(info->rate), {}};
    int16_t buffer[4096];
    int section = 0;
    while (true) {
        const long bytes = ov_read(&stream, reinterpret_cast<char*>(buffer), sizeof buffer,
                                   std::endian::native == std::endian::big, 2, 1, &section);
        if (!bytes) return out;
        if (bytes < 0 || section != 0) throw FormatError("broken HD music stream");
        out.samples.insert(out.samples.end(), buffer, buffer + bytes / 2);
    }
}
#endif

}  // namespace

std::shared_ptr<const audio::Samples> readMusic(const Disc& disc, std::string_view title) {
    auto stem = lowerText(title);
    if (disc.layout() == pita::Layout::HD) {
#ifdef RERUN_VORBISFILE
        return audio::samplesOf(vorbis(disc.read("music/" + stem + ".ogg")));
#else
        throw FormatError("HD music playback needs libvorbisfile");
#endif
    }
    if (disc.layout() == pita::Layout::Overdrive && stem.size() > 8) stem = stem.substr(0, 6) + "~1";
    auto file = disc.read("rtd/music/" + stem + ".xma");
    if (disc.layout() == pita::Layout::Overdrive) return audio::samplesOf(readWave(file));
    if (disc.gameCube()) {
        // As long as the Xbox's, so that it ends when the match's beats do
        Wave wave = decodeDtk(file);
        wave.samples.resize(static_cast<size_t>(Disc::musicSeconds(stem) * wave.rate) * wave.channels);
        return audio::samplesOf(std::move(wave));
    }
    return audio::samplesOf(std::move(file));
}

}  // namespace rerun::sound

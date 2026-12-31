#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace rerun::install {

enum class Version { Unknown, XboxUsa, XboxEur, Ps2Eur, Ps3Usa, Ps3Eur, CubeUsa, CubeEur };
std::string_view versionId(Version version);  // stable name for settings and translation keys

enum class Status {
    Ok, Unsupported, Incomplete, BadData, UnsafeDestination, WrongVersion, NoSpace, Cancelled, IoError,
    OtherGame,  // a whole disc, but none that we know
    CutShort,   // a disc image without its end, or with a broken list of files
    Packed      // an archive, a compressed image or a package of the PlayStation 3
};

struct Source {
    Status status = Status::Unsupported;
    Version version = Version::Unknown;
    uint64_t bytes = 0;  // installed file sizes, excluding filesystem overhead
    std::string file;    // relative name if one file failed
};

// Xbox image, PS2 image (BIN with or without its CUE, ISO), GameCube image (ISO, GCM, CISO, GCZ, RVZ), readable HD DPK, or unpacked folder. Checks the program's
// hash on disc, the archive header on HD, and all sizes. install() hashes each file it copies.
Source identify(const std::filesystem::path& source);

}  // namespace rerun::install

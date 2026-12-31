#include "launcher/core/install.h"
#include "platform/paths.h"

#include <iostream>

namespace {

using namespace rerun::install;

const char* description(Status status) {
    switch (status) {
    case Status::Ok: return "ok";
    case Status::Unsupported: return "unrecognised source";
    case Status::Incomplete: return "incomplete";
    case Status::BadData: return "checksum or size mismatch";
    case Status::UnsafeDestination: return "choose a new folder or a managed install";
    case Status::WrongVersion: return "repair needs the installed edition";
    case Status::NoSpace: return "insufficient space";
    case Status::Cancelled: return "cancelled";
    case Status::IoError: return "cannot read or write";
    case Status::OtherGame: return "another game, or an unknown version";
    case Status::CutShort: return "disc image cut short or broken";
    case Status::Packed: return "packed: unpack it first";
    }
    return "unknown error";
}

}  // namespace

int main(int argc, char** argv) {
    using namespace rerun::install;
    const std::string_view command = argc > 1 ? argv[1] : "";
    if (command == "identify" && argc == 3) {
        const auto info = identify(rerun::paths::fromUtf8(argv[2]));
        std::cout << versionId(info.version) << "  " << description(info.status) << "  " << info.bytes << " bytes";
        if (!info.file.empty()) std::cout << "  " << info.file;
        std::cout << '\n';
        return info.status == Status::Ok ? 0 : 1;
    }
    Result result;
    if (command == "uninstall" && argc == 3) result = uninstall(rerun::paths::fromUtf8(argv[2]));
    else if (command == "verify" && argc == 3) result = verify(rerun::paths::fromUtf8(argv[2]));
    else if (command == "install" && argc == 4) result = install(rerun::paths::fromUtf8(argv[2]), rerun::paths::fromUtf8(argv[3]));
    else {
        std::cerr << "rerun_install identify SOURCE | install SOURCE DEST | verify DEST | uninstall DEST\n";
        return 2;
    }
    std::cout << versionId(result.version) << "  " << description(result.status) << "  " << result.filesKept
              << " kept, " << result.filesWritten << " written, " << result.filesRemoved << " removed\n";
    if (result.status == Status::NoSpace) std::cout << result.bytesNeeded << " bytes needed\n";
    if (!result.file.empty()) std::cout << result.file << '\n';
    for (const auto& path : result.damaged) std::cout << path << '\n';
    return result.status == Status::Ok ? 0 : 1;
}

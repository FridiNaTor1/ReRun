#import <AppKit/AppKit.h>

#include "platform/paths.h"

namespace rerun::paths {

std::filesystem::path dataFolder(bool hidden) {
    const auto data = profiles().parent_path() / "data";
    std::error_code ec;
    if (std::filesystem::is_directory(data, ec)) return data;
    if (hidden) return {};

    @autoreleasepool {
        [NSApplication sharedApplication];
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.message = @"Choose the folder containing your unpacked Xbox disc.";
        panel.canChooseDirectories = YES;
        panel.canChooseFiles = NO;
        panel.allowsMultipleSelection = NO;
        if ([panel runModal] != NSModalResponseOK) return {};
        return std::filesystem::path(panel.URL.fileSystemRepresentation);
    }
}

}  // namespace rerun::paths

#pragma once
// The desktop's own window for choosing a file or folder: kdialog or zenity on Linux, the Explorer's on Windows. Not in Steam's Game Mode, where the launcher's own page does it.
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace rerun::launcher {

class SystemDialog {
public:
    static bool possible();
    // Comes back at once. `title` is shown above it
    void open(bool folder, const std::string& title, const std::filesystem::path& start);
    bool isOpen() const;
    std::optional<std::filesystem::path> take();  // what was chosen, once

private:
    struct Answer {
        std::mutex lock;
        bool open = false;
        std::optional<std::filesystem::path> chosen;
    };
    std::shared_ptr<Answer> answer_;  // the thread keeps it when the launcher is closed first
};

}  // namespace rerun::launcher

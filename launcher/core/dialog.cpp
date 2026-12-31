#include "dialog.h"

#include <thread>
#include <utility>
#include <vector>

#include "places.h"

#if defined(__ANDROID__)
#include "platform/android/activity.h"
#elif defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <shobjidl.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace fs = std::filesystem;

namespace rerun::launcher {

#if defined(__ANDROID__)
bool SystemDialog::possible() { return true; }
void SystemDialog::open(bool folder, const std::string&, const fs::path&) {
    if (isOpen()) return;
    answer_ = std::make_shared<Answer>();
    answer_->open = true;
    activity::chooseDisc(folder);
}
#elif defined(_WIN32)
namespace {
std::optional<fs::path> asked(HWND over, bool folder, const fs::path& title, const fs::path& start) {
    std::optional<fs::path> out;
    IFileOpenDialog* window = nullptr;
    if (CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&window)) != S_OK) return out;
    FILEOPENDIALOGOPTIONS options = 0;
    window->GetOptions(&options);
    window->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    window->SetTitle(title.c_str());
    if (IShellItem* at = nullptr; SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&at)) == S_OK) window->SetFolder(at), at->Release();
    IShellItem* chosen = nullptr;
    if (window->Show(over) == S_OK && window->GetResult(&chosen) == S_OK) {
        PWSTR path = nullptr;
        if (chosen->GetDisplayName(SIGDN_FILESYSPATH, &path) == S_OK) out = path;
        CoTaskMemFree(path);
        chosen->Release();
    }
    window->Release();
    return out;
}
}  // namespace

bool SystemDialog::possible() { return !inGameMode(); }

void SystemDialog::open(bool folder, const std::string& title, const fs::path& start) {
    if (isOpen()) return;
    answer_ = std::make_shared<Answer>();
    answer_->open = true;
    // In front of the launcher, which goes on drawing: it only looks at no key and no button meanwhile
    std::thread([folder, words = pathOf(title), from = pathOf(plainPath(textOf(start))), over = GetActiveWindow(), answer = answer_] {
        const bool ready = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
        auto chosen = asked(over, folder, words, from);
        if (ready) CoUninitialize();
        const std::lock_guard hold(answer->lock);
        answer->chosen = std::move(chosen);
        answer->open = false;
    }).detach();
}
#elif defined(__linux__)
namespace {
fs::path tool(const char* name) {
    std::string all = environment("PATH");
    for (size_t at = 0; at <= all.size();) {
        const size_t end = std::min(all.find(':', at), all.size());
        if (const fs::path file = fs::path(all.substr(at, end - at)) / name; end > at && access(file.c_str(), X_OK) == 0) return file;
        at = end + 1;
    }
    return {};
}
}  // namespace

bool SystemDialog::possible() {
    static const bool there = !inGameMode() && (!environment("DISPLAY").empty() || !environment("WAYLAND_DISPLAY").empty()) && (!tool("kdialog").empty() || !tool("zenity").empty());
    return there;
}

void SystemDialog::open(bool folder, const std::string& title, const fs::path& start) {
    if (isOpen()) return;
    const bool plasma = environment("XDG_CURRENT_DESKTOP").find("KDE") != std::string::npos;
    fs::path program = tool(plasma ? "kdialog" : "zenity");
    if (program.empty()) program = tool(plasma ? "zenity" : "kdialog");
    if (program.empty()) return;
    std::vector<std::string> args{program.string()};
    if (program.filename() == "kdialog") args.insert(args.end(), {"--title", title, folder ? "--getexistingdirectory" : "--getopenfilename", start.string()});
    else {
        args.insert(args.end(), {"--file-selection", "--title=" + title, "--filename=" + start.string() + "/"});
        if (folder) args.push_back("--directory");
    }
    answer_ = std::make_shared<Answer>();
    answer_->open = true;
    std::thread([args, answer = answer_]() mutable {
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        argv.push_back(nullptr);
        std::string said;
        int ends[2], status = -1;
        if (pipe2(ends, O_CLOEXEC) == 0) {
            posix_spawn_file_actions_t actions;
            posix_spawn_file_actions_init(&actions);
            posix_spawn_file_actions_adddup2(&actions, ends[1], 1);
            pid_t pid = -1;
            const bool runs = posix_spawn(&pid, argv[0], &actions, nullptr, argv.data(), environ) == 0;
            posix_spawn_file_actions_destroy(&actions);
            close(ends[1]);
            char part[1024];
            for (ssize_t n; runs && (n = read(ends[0], part, sizeof part)) > 0;) said.append(part, static_cast<size_t>(n));
            close(ends[0]);
            if (runs) waitpid(pid, &status, 0);
        }
        while (!said.empty() && said.back() == '\n') said.pop_back();
        const std::lock_guard hold(answer->lock);
        if (status == 0 && !said.empty()) answer->chosen = pathOf(said);
        answer->open = false;
    }).detach();
}
#else
bool SystemDialog::possible() { return false; }
void SystemDialog::open(bool, const std::string&, const fs::path&) {}
#endif

bool SystemDialog::isOpen() const {
    if (!answer_) return false;
    const std::lock_guard hold(answer_->lock);
    return answer_->open;
}

std::optional<fs::path> SystemDialog::take() {
    if (!answer_) return std::nullopt;
    const std::lock_guard hold(answer_->lock);
#ifdef __ANDROID__
    if (answer_->open) {
        if (auto path = activity::disc()) {
            answer_->open = false;
            if (!path->empty()) answer_->chosen = *path;
        }
    }
#endif
    return std::exchange(answer_->chosen, std::nullopt);
}

}  // namespace rerun::launcher

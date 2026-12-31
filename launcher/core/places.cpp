#include "places.h"

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <initguid.h>
#include <knownfolders.h>
#include <shlobj.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "platform/paths.h"

namespace fs = std::filesystem;

namespace rerun::launcher {

std::string environment(const char* name) {
#ifdef _WIN32
    const wchar_t* const value = _wgetenv(pathOf(name).c_str());
    return value ? textOf(fs::path(value)) : std::string();
#else
    const char* const value = std::getenv(name);
    return value ? value : "";
#endif
}

std::string plainPath(const std::string& path) {
    if (path.starts_with("\\\\?\\UNC\\")) return "\\\\" + path.substr(8);
    return path.starts_with("\\\\?\\") ? path.substr(4) : path;
}

std::string textOf(const fs::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}
fs::path pathOf(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

fs::path home() {
#ifdef _WIN32
    return pathOf(environment("USERPROFILE"));
#else
    return pathOf(environment("HOME"));
#endif
}

fs::path downloads() {
#ifdef _WIN32
    PWSTR moved = nullptr;
    fs::path out;
    if (SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_DONT_VERIFY, nullptr, &moved) == S_OK) out = moved;
    CoTaskMemFree(moved);
    if (!out.empty()) return out;
#elif defined(__linux__) && !defined(__ANDROID__)
    // Desktops name it in the player's language: XDG_DOWNLOAD_DIR="$HOME/Lataukset"
    const std::string own = environment("XDG_CONFIG_HOME");
    std::istringstream all(readText((own.empty() ? home() / ".config" : pathOf(own)) / "user-dirs.dirs"));
    for (std::string line; std::getline(all, line);) {
        constexpr std::string_view kName = "XDG_DOWNLOAD_DIR=\"";
        if (!line.starts_with(kName)) continue;
        std::string to = line.substr(kName.size(), line.rfind('"') - kName.size());
        if (to.starts_with("$HOME")) to = textOf(home()) + to.substr(5);
        while (to.ends_with('/')) to.pop_back();
        if (to.starts_with("/")) return pathOf(to);
    }
#endif
    return home() / "Downloads";
}

std::string shortPath(const fs::path& path) {
    const std::string all = plainPath(textOf(path)), start = plainPath(textOf(home()));
    const bool inside = start.size() > 1 && all.starts_with(start) && (all.size() == start.size() || all[start.size()] == '/' || all[start.size()] == '\\');
    return inside ? "~" + all.substr(start.size()) : all;
}

fs::path programFolder() {
#ifdef _WIN32
    std::wstring name(32768, 0);
    name.resize(GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size())));
    return fs::path(name).parent_path();
#elif defined(__APPLE__)
    char name[4096];
    uint32_t size = sizeof name;
    std::error_code error;
    return _NSGetExecutablePath(name, &size) == 0 ? fs::weakly_canonical(name, error).parent_path() : fs::path();
#else
    std::error_code error;
    return fs::read_symlink("/proc/self/exe", error).parent_path();
#endif
}

fs::path userFolder() { return paths::profiles().parent_path(); }

fs::path appImage() {
    const fs::path file = pathOf(environment("APPIMAGE"));
    std::error_code error;
    return !file.empty() && fs::is_regular_file(file, error) ? file : fs::path();
}

namespace {
fs::path program(const char* name) {
    fs::path file = programFolder() / name;
#ifdef _WIN32
    file += ".exe";
#endif
    std::error_code error;
    return fs::is_regular_file(file, error) ? file : fs::path();
}
}  // namespace

fs::path launcherProgram() {
    const fs::path image = appImage();
    return image.empty() ? program("rerun-launcher") : image;
}
#ifdef __ANDROID__
fs::path gameProgram() { return "GameActivity"; }
#else
fs::path gameProgram() { return program("rerun"); }
#endif

bool onDeck() { return environment("SteamDeck") == "1"; }
#ifdef __ANDROID__
bool inGameMode() { return true; }
#else
bool inGameMode() { return !environment("SteamGamepadUI").empty() || environment("XDG_CURRENT_DESKTOP") == "gamescope" || !environment("GAMESCOPE_WAYLAND_DISPLAY").empty(); }
#endif

std::string readText(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

bool writeWhole(const fs::path& file, const std::string& text) {
    std::error_code error;
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), error);
    fs::path part = file;
    part += ".new";
    {
        std::ofstream out(part, std::ios::binary);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        if (!out) return fs::remove(part, error), false;
    }
    fs::rename(part, file, error);
    if (error) {
        std::error_code ignored;
        fs::remove(part, ignored);
    }
    return !error;
}

}  // namespace rerun::launcher

#include "desktop_entry.h"

#include <string>

#include "failure.h"
#include "places.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>
#endif

namespace fs = std::filesystem;

namespace rerun::launcher::desktop {
#ifdef _WIN32
namespace {
// With what the system needs for its shortcuts while it lives
struct Link {
    const bool ready = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    IShellLinkW* link = nullptr;
    IPersistFile* file = nullptr;
    Link() {
        if (CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)) == S_OK) link->QueryInterface(IID_PPV_ARGS(&file));
    }
    Link(const Link&) = delete;
    ~Link() {
        if (file) file->Release();
        if (link) link->Release();
        if (ready) CoUninitialize();
    }
};
}  // namespace

bool possible() { return true; }

fs::path entryFile() {
    PWSTR programs = nullptr;
    fs::path out;
    if (SHGetKnownFolderPath(FOLDERID_Programs, KF_FLAG_CREATE, nullptr, &programs) == S_OK) out = fs::path(programs) / "ReRun.lnk";
    CoTaskMemFree(programs);
    return out;
}

bool added(const fs::path& program) {
    std::error_code error;
    const fs::path at = entryFile();
    if (at.empty() || !fs::is_regular_file(at, error)) return false;
    const Link one;
    wchar_t to[MAX_PATH] = L"";
    return one.file && one.file->Load(at.c_str(), STGM_READ) == S_OK && one.link->GetPath(to, MAX_PATH, nullptr, SLGP_RAWPATH) == S_OK && fs::path(to) == pathOf(plainPath(textOf(program)));
}

void add(const fs::path& program, const std::map<int, std::span<const uint8_t>>&) {
    const fs::path at = entryFile(), to = pathOf(plainPath(textOf(program)));
    const Link one;
    if (at.empty() || !one.file || one.link->SetPath(to.c_str()) != S_OK || one.link->SetWorkingDirectory(to.parent_path().c_str()) != S_OK || one.link->SetIconLocation(to.c_str(), 0) != S_OK ||
        one.link->SetDescription(L"Cel Damage, rewritten for today's computers") != S_OK || one.file->Save(at.c_str(), TRUE) != S_OK)
        throw Failure("desktop_cannot_write", textOf(at));
}

void remove() {
    std::error_code ignored;
    fs::remove(entryFile(), ignored);
}

#else
namespace {

constexpr char kId[] = "fo.fridinator.ReRun";

fs::path dataFolder() { return userFolder().parent_path(); }
fs::path iconFile(int size) { return dataFolder() / "icons/hicolor" / (std::to_string(size) + "x" + std::to_string(size)) / "apps" / (std::string(kId) + ".png"); }

// In quotation marks as the desktop entry specification has it, with what a value of the file changes once more
std::string quoted(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '`' || c == '$') out += "\\\\", out += c;
        else if (c == '\\') out += "\\\\\\\\";
        else if (c == '%') out += "%%";
        else out += c;
    }
    return out + '"';
}

std::string entryOf(const fs::path& program) {
    return "[Desktop Entry]\nType=Application\nName=ReRun\nComment=Cel Damage, rewritten for today's computers\nExec=" + quoted(textOf(program)) +
           "\nIcon=" + kId + "\nTerminal=false\nCategories=Game;ActionGame;\nStartupWMClass=fo.fridinator.ReRun\n";
}

}  // namespace

bool possible() {
#if defined(__linux__) && !defined(__ANDROID__)
    return true;
#else
    return false;
#endif
}

fs::path entryFile() { return dataFolder() / "applications" / (std::string(kId) + ".desktop"); }
bool added(const fs::path& program) { return possible() && readText(entryFile()) == entryOf(program); }

void add(const fs::path& program, const std::map<int, std::span<const uint8_t>>& icons) {
    for (const auto& [size, bytes] : icons)
        if (!writeWhole(iconFile(size), std::string(bytes.begin(), bytes.end()))) throw Failure("desktop_cannot_write", textOf(iconFile(size)));
    if (!writeWhole(entryFile(), entryOf(program))) throw Failure("desktop_cannot_write", textOf(entryFile()));
}

void remove() {
    std::error_code ignored;
    fs::remove(entryFile(), ignored);
    for (const int size : {16, 24, 32, 48, 64, 128, 256, 512}) fs::remove(iconFile(size), ignored);
}
#endif

}  // namespace rerun::launcher::desktop

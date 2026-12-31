#include "steam.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iterator>
#include <optional>

#include "failure.h"
#include "places.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace fs = std::filesystem;

namespace rerun::launcher::steam {
namespace {

constexpr char kName[] = "ReRun", kTag[] = "ReRun";

uint32_t crc32(const std::string& data) {
    static const auto table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned char b : data) c = table[(c ^ b) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}
bool iequals(const std::string& a, const std::string& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

// ---------------------------------------------------------------- binary KeyValues (shortcuts.vdf)
// Types: 0 map, 1 string, 2 int32, 3 float32, 7 uint64 (pointer / color in some files), 10 int64, 8 end of map.
struct Node {
    uint8_t type = 0;
    std::string key;
    std::string text;            // type 1
    std::vector<uint8_t> raw;    // types 2, 3, 7, 10: the value bytes, little endian
    std::vector<Node> children;  // type 0
    Node* find(const std::string& name) {
        for (auto& c : children)
            if (iequals(c.key, name)) return &c;
        return nullptr;
    }
    const Node* find(const std::string& name) const { return const_cast<Node*>(this)->find(name); }
    std::string string(const std::string& name) const {
        const Node* n = find(name);
        return n && n->type == 1 ? n->text : std::string{};
    }
    std::optional<uint32_t> u32(const std::string& name) const {
        const Node* n = find(name);
        if (!n || n->type != 2 || n->raw.size() != 4) return std::nullopt;
        return uint32_t(n->raw[0]) | uint32_t(n->raw[1]) << 8 | uint32_t(n->raw[2]) << 16 | uint32_t(n->raw[3]) << 24;
    }
    void setString(const std::string& name, const std::string& value) {
        Node* n = find(name);
        if (!n) children.push_back({}), n = &children.back(), n->key = name;
        n->type = 1, n->text = value, n->raw.clear(), n->children.clear();
    }
    void setU32(const std::string& name, uint32_t value) {
        Node* n = find(name);
        if (!n) children.push_back({}), n = &children.back(), n->key = name;
        n->type = 2, n->text.clear(), n->children.clear();
        n->raw = {uint8_t(value), uint8_t(value >> 8), uint8_t(value >> 16), uint8_t(value >> 24)};
    }
    Node& map(const std::string& name) {
        Node* n = find(name);
        if (!n) children.push_back({}), n = &children.back(), n->key = name, n->type = 0;
        if (n->type != 0) throw Failure("steam_bad_file");
        return *n;
    }
};
class VdfReader {
public:
    explicit VdfReader(const std::vector<uint8_t>& data) : m_data(data) {}
    // The file is a map's children followed by its end byte.
    Node root() {
        Node r;
        r.type = 0;
        readChildren(r, 0);
        if (m_pos != m_data.size()) throw Failure("steam_bad_file");
        return r;
    }

private:
    uint8_t byte() {
        if (m_pos >= m_data.size()) throw Failure("steam_bad_file");
        return m_data[m_pos++];
    }
    std::string cstring() {
        std::string s;
        for (uint8_t c; (c = byte()) != 0;) s.push_back(static_cast<char>(c));
        return s;
    }
    void readChildren(Node& parent, int depth) {
        if (depth > 32) throw Failure("steam_bad_file");
        for (;;) {
            const uint8_t type = byte();
            if (type == 8) return;
            Node n;
            n.type = type;
            n.key = cstring();
            switch (type) {
            case 0: readChildren(n, depth + 1); break;
            case 1: n.text = cstring(); break;
            case 2: case 3: for (int i = 0; i < 4; ++i) n.raw.push_back(byte()); break;
            case 7: case 10: for (int i = 0; i < 8; ++i) n.raw.push_back(byte()); break;
            default: throw Failure("steam_bad_file");
            }
            parent.children.push_back(std::move(n));
        }
    }
    const std::vector<uint8_t>& m_data;
    size_t m_pos = 0;
};
void writeVdf(const Node& map, std::vector<uint8_t>& out) {
    auto str = [&](const std::string& s) {
        out.insert(out.end(), s.begin(), s.end());
        out.push_back(0);
    };
    for (const auto& c : map.children) {
        out.push_back(c.type);
        str(c.key);
        if (c.type == 0) writeVdf(c, out);
        else if (c.type == 1) str(c.text);
        else out.insert(out.end(), c.raw.begin(), c.raw.end());
    }
    out.push_back(8);
}
Node emptyShortcuts() {
    Node root;
    root.map("shortcuts");
    return root;
}

struct Shortcut {
    std::string exe, startDir;  // in quotation marks
    uint32_t appId = 0;         // as Steam makes it for others' programs, of `exe` and the name
};
Shortcut shortcutOf(const fs::path& program) {
    Shortcut out;
    out.exe = '"' + textOf(program) + '"', out.startDir = '"' + textOf(program.parent_path()) + '"';
    out.appId = crc32(out.exe + kName) | 0x80000000u;
    return out;
}

bool tagged(const Node& entry) {
    const Node* tags = entry.find("tags");
    if (!tags || tags->type != 0) return false;
    for (const auto& t : tags->children)
        if (t.type == 1 && t.text == kTag) return true;
    return false;
}
// Ours: the same number, or our name and tag when the program stood somewhere else before
Node* findEntry(Node& shortcuts, const Shortcut& s) {
    for (auto& e : shortcuts.children)
        if (e.type == 0 && e.u32("appid") == s.appId) return &e;
    for (auto& e : shortcuts.children)
        if (e.type == 0 && e.string("AppName") == kName && tagged(e)) return &e;
    return nullptr;
}
std::vector<uint8_t> readAll(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw Failure("steam_bad_file");  // there, but not to be read: never taken for an empty one
    return {std::istreambuf_iterator<char>(in), {}};
}
fs::path shortcutsFile(const fs::path& account) { return account / "config" / "shortcuts.vdf"; }
Node readShortcuts(const fs::path& file) {
    std::error_code ec;
    if (!fs::exists(file, ec)) return emptyShortcuts();
    const auto data = readAll(file);
    if (data.empty()) return emptyShortcuts();
    Node root = VdfReader(data).root();
    root.map("shortcuts");
    return root;
}
std::string utcStamp() {
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &now);
#else
    gmtime_r(&now, &tm);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%SZ", &tm);
    return buffer;
}
std::vector<fs::path> candidateRoots() {
    std::vector<fs::path> roots;
    if (auto o = environment("RERUN_STEAM_ROOT"); !o.empty()) return {pathOf(o)};
#ifdef _WIN32
    auto reg = [&](HKEY hive, const wchar_t* key, const wchar_t* value) {
        wchar_t buffer[1024];
        DWORD size = sizeof(buffer);
        if (RegGetValueW(hive, key, value, RRF_RT_REG_SZ, nullptr, buffer, &size) == ERROR_SUCCESS)
            roots.push_back(fs::path(buffer));
    };
    reg(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    reg(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath");
    reg(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath");
    for (const char* key : {"ProgramFiles(x86)", "ProgramFiles"})
        if (auto p = environment(key); !p.empty()) roots.push_back(pathOf(p) / "Steam");
#else
    const auto home = environment("HOME");
    if (home.empty()) return roots;
    const fs::path h = pathOf(home);
#if defined(__APPLE__)
    roots.push_back(h / "Library/Application Support/Steam");
#else
    for (const auto& p : {h / ".steam/steam", h / ".steam/root", h / ".local/share/Steam",
                          h / ".var/app/com.valvesoftware.Steam/.local/share/Steam",
                          h / ".var/app/com.valvesoftware.Steam/.steam/steam"})
        roots.push_back(p);
#endif
#endif
    return roots;
}
long nextNumber(const Node& map) {
    long next = 0;
    for (const Node& n : map.children) {
        char* end = nullptr;
        const long number = std::strtol(n.key.c_str(), &end, 10);
        if (end && !*end && number >= next) next = number + 1;
    }
    return next;
}

// Beside the shortcuts, by the number of ours; a picture that the player has put there himself stays. Gives the place of the icon
fs::path writePictures(const Pictures& pictures, const fs::path& grid, uint32_t appId) {
    fs::path icon;
    std::error_code error;
    fs::create_directories(grid, error);
    for (const auto& [ending, bytes] : {std::pair{"p", pictures.grid}, {"", pictures.wide}, {"_hero", pictures.hero}, {"_logo", pictures.logo}, {"_icon", pictures.icon}}) {
        if (bytes.empty()) continue;
        const std::string stem = std::to_string(appId) + ending;
        fs::path file;
        for (const char* type : {".png", ".jpg", ".jpeg", ".webp", ".ico"})
            if (fs::exists(grid / (stem + type), error)) file = grid / (stem + type);
        if (file.empty()) {
            file = grid / (stem + ".png");
            if (!writeWhole(file, std::string(bytes.begin(), bytes.end()))) throw Failure("steam_cannot_write", textOf(file));
        }
        if (std::string_view(ending) == "_icon") icon = file;
    }
    return icon;
}

fs::path beside(const fs::path& file, const std::string& ending) {
    fs::path out = file;
    out += ending;
    return out;
}

}  // namespace

std::optional<Installation> find() {
    std::vector<fs::path> seen;
    for (const auto& candidate : candidateRoots()) {
        std::error_code ec;
        if (!fs::is_directory(candidate / "userdata", ec)) continue;
        const auto canonical = fs::weakly_canonical(candidate, ec);
        if (ec || std::find(seen.begin(), seen.end(), canonical) != seen.end()) continue;
        seen.push_back(canonical);
        Installation s;
        s.root = canonical;
        s.flatpak = textOf(canonical).find("com.valvesoftware.Steam") != std::string::npos;
        for (const auto& entry : fs::directory_iterator(canonical / "userdata", ec)) {
            const auto name = textOf(entry.path().filename());
            if (!entry.is_directory() || name.empty() || name == "0" || name.find_first_not_of("0123456789") != std::string::npos)
                continue;
            s.accounts.push_back(entry.path());
        }
        std::sort(s.accounts.begin(), s.accounts.end());
        if (!s.accounts.empty()) return s;
    }
    return std::nullopt;
}
// Steam keeps its own copy of the shortcuts while it runs: a change shows after Steam restarts, and Steam may write
// its copy back over the file. Linux: ~/.steam/steam.pid names a live "steam" process. Windows: the
// HKCU\Software\Valve\Steam\ActiveProcess pid is a live steam.exe.
bool running([[maybe_unused]] const Installation& s) {
#ifdef _WIN32
    DWORD pid = 0, size = sizeof(pid);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\ActiveProcess", L"pid", RRF_RT_REG_DWORD, nullptr, &pid,
                     &size) != ERROR_SUCCESS || !pid)
        return false;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W e{};
    e.dwSize = sizeof(e);
    bool found = false;
    for (BOOL ok = Process32FirstW(snapshot, &e); ok; ok = Process32NextW(snapshot, &e))
        if (e.th32ProcessID == pid && _wcsicmp(e.szExeFile, L"steam.exe") == 0) found = true;
    CloseHandle(snapshot);
    return found;
#else
    std::vector<fs::path> pidFiles{s.root / "steam.pid"};  // a fake tree's own pid file (tests)
    if (environment("RERUN_STEAM_ROOT").empty()) {
        const fs::path h = pathOf(environment("HOME"));
        pidFiles = {h / ".steam/steam.pid", h / ".var/app/com.valvesoftware.Steam/.steam/steam.pid"};
    }
    for (const auto& file : pidFiles) {
        std::ifstream in(file);
        long pid = 0;
        if (!(in >> pid) || pid <= 0) continue;
        std::ifstream comm("/proc/" + std::to_string(pid) + "/comm");
        std::string name;
        if (std::getline(comm, name) && (name == "steam" || name == "steamwebhelper")) return true;
    }
    return false;
#endif
}


bool added(const Installation& s, const fs::path& program) {
    const Shortcut wanted = shortcutOf(program);
    return !s.accounts.empty() && std::all_of(s.accounts.begin(), s.accounts.end(), [&](const fs::path& account) {
        try {
            Node root = readShortcuts(shortcutsFile(account));
            const Node* const entry = findEntry(root.map("shortcuts"), wanted);
            return entry && entry->string("Exe") == wanted.exe;
        } catch (const std::exception&) {
            return false;
        }
    });
}

void add(const Installation& s, const fs::path& program, const Pictures& pictures) {
    if (running(s)) throw Failure("steam_running");
    const Shortcut wanted = shortcutOf(program);
    const std::string stamp = utcStamp();
    for (const fs::path& account : s.accounts) {
        const fs::path file = shortcutsFile(account);
        Node root = readShortcuts(file);
        Node& shortcuts = root.map("shortcuts");
        Node* entry = findEntry(shortcuts, wanted);
        if (!entry) {
            Node made;
            made.key = std::to_string(nextNumber(shortcuts));
            shortcuts.children.push_back(made);
            entry = &shortcuts.children.back();
            for (const char* const empty : {"AppName", "Exe", "StartDir", "icon", "ShortcutPath", "LaunchOptions"}) entry->setString(empty, "");
            entry->setU32("IsHidden", 0), entry->setU32("AllowDesktopConfig", 1), entry->setU32("AllowOverlay", 1), entry->setU32("OpenVR", 0), entry->setU32("Devkit", 0);
            entry->setString("DevkitGameID", ""), entry->setU32("DevkitOverrideAppID", 0), entry->setU32("LastPlayTime", 0), entry->setString("FlatpakAppID", ""), entry->setString("sortas", "");
        }
        const fs::path icon = writePictures(pictures, account / "config" / "grid", wanted.appId);
        entry->setU32("appid", wanted.appId);
        entry->setString("AppName", kName), entry->setString("Exe", wanted.exe), entry->setString("StartDir", wanted.startDir);
        if (!icon.empty()) entry->setString("icon", textOf(icon));
        if (!tagged(*entry)) {
            Node& tags = entry->map("tags");
            tags.setString(std::to_string(nextNumber(tags)), kTag);
        }
        std::vector<uint8_t> out;
        writeVdf(root, out);
        std::error_code error;
        const bool there = fs::exists(file, error);
        if (there && readAll(file) == out) continue;
        if (there) {  // what was there before the first change ever, and before this one
            if (!fs::exists(beside(file, ".rerun-original.bak"), error)) fs::copy_file(file, beside(file, ".rerun-original.bak"));
            fs::copy_file(file, beside(file, ".rerun-" + stamp + ".bak"), fs::copy_options::skip_existing);
        }
        // Read back before it takes the place of the old one
        Node check = VdfReader(out).root();
        if (!findEntry(check.map("shortcuts"), wanted) || !writeWhole(file, std::string(out.begin(), out.end()))) throw Failure("steam_cannot_write", textOf(file));
    }
}

}  // namespace rerun::launcher::steam

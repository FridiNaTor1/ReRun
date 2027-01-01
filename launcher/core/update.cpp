#include "update.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

#include "failure.h"
#include "json.h"
#include "lines.h"
#include "places.h"
#include "platform/sha256.h"
#include "version.h"
#include "zip.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#ifdef __APPLE__
#include <cerrno>
#include <spawn.h>
#include <stdio.h>
extern char** environ;
#endif
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace rerun::launcher::update {
namespace {
std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
[[noreturn]] void fail(const char* key, const std::string& detail = {}) { throw Failure(key, detail); }

// The kind written in a package's marker, empty when there is none
std::string packageKind(const fs::path& folder) { return valueOf(parseLines(readText(folder / kPackageMarker)), "kind"); }

std::string hashOf(const fs::path& file, const std::atomic<bool>* cancel) {
    std::ifstream in(file, std::ios::binary);
    std::vector<char> buffer(1 << 20);
    Sha256 hash;
    while (in.read(buffer.data(), static_cast<std::streamsize>(buffer.size())), in.gcount() > 0) {
        if (cancel && cancel->load()) fail("cancelled");
        hash.update(buffer.data(), static_cast<size_t>(in.gcount()));
    }
    return hash.hex();
}

bool processAlive(uint64_t pid) {
#ifdef _WIN32
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, DWORD(pid));
    if (!h) return false;
    const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return alive;
#else
    return kill(pid_t(pid), 0) == 0;
#endif
}

// A rename that waits for files another program holds open (Windows: antivirus scanners, a game still closing).
bool move(const fs::path& from, const fs::path& to, std::string& error, int attempts) {
    for (int i = 0;; ++i) {
#ifdef _WIN32
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
        const DWORD code = GetLastError();
        const bool locked = code == ERROR_SHARING_VIOLATION || code == ERROR_ACCESS_DENIED || code == ERROR_LOCK_VIOLATION;
        error = textOf(to.filename()) + (locked ? "" : ", " + std::to_string(code));
        if (!locked || i + 1 >= attempts) return false;
#else
        std::error_code ec;
        fs::rename(from, to, ec);
        if (!ec) return true;
        error = textOf(to.filename()) + ", " + ec.message();
        if (ec != std::errc::device_or_resource_busy || i + 1 >= attempts) return false;
#endif
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
}

constexpr const char* kPortable = "bin/rerun-portable.txt";  // the games and profiles are beside the program

// Every file of the new package into the folder; the replaced ones go to backup first. On a failure everything done
// is undone, in reverse.
void swapFolder(const Plan& plan, const fs::path& backup, const Log& log, int attempts) {
    std::vector<fs::path> files;
    for (auto it = fs::recursive_directory_iterator(plan.source); it != fs::recursive_directory_iterator(); ++it) {
        std::error_code ec;
        const bool link = it->is_symlink(ec), dir = !link && it->is_directory(ec);
        if (!dir) files.push_back(it->path().lexically_relative(plan.source));
    }
    std::sort(files.begin(), files.end());
    struct Step {
        fs::path relative;
        bool replaced;
    };
    std::vector<Step> done;
    std::vector<fs::path> createdDirs;
    std::string error;
    // Who took this file away keeps the games and profiles in the user's folder (engine/platform/folders.cpp), and does not get it back
    const bool ownFolder = fs::exists(plan.target / "bin/rerun-package.txt") && !fs::exists(plan.target / kPortable);
    try {
        for (const auto& relative : files) {
            if (lower(textOf(*relative.begin())) == ".update") continue;
            if (ownFolder && relative == fs::path(kPortable)) continue;
            const fs::path oldFile = plan.target / relative, newFile = plan.source / relative, saved = backup / relative;
            std::vector<fs::path> missing;
            for (fs::path d = oldFile.parent_path(); !d.empty() && d != plan.target && !fs::exists(fs::symlink_status(d)); d = d.parent_path())
                missing.push_back(d);
            fs::create_directories(oldFile.parent_path());
            createdDirs.insert(createdDirs.end(), missing.begin(), missing.end());
            const bool replaced = fs::exists(fs::symlink_status(oldFile));
            if (replaced) {
                fs::create_directories(saved.parent_path());
                if (!move(oldFile, saved, error, attempts)) fail("update_cannot_replace", error);
            }
            if (!move(newFile, oldFile, error, attempts)) {
                std::string ignored;
                if (replaced) move(saved, oldFile, ignored, attempts);
                fail("update_cannot_replace", error);
            }
            done.push_back({relative, replaced});
        }
    } catch (const Failure& e) {
        log(std::string("Update failed: ") + e.what() + "; restoring the previous version");
        bool restored = true;
        for (auto it = done.rbegin(); it != done.rend(); ++it) {
            std::string ignored;
            restored = move(plan.target / it->relative, plan.source / it->relative, ignored, attempts) && restored;
            if (it->replaced) restored = move(backup / it->relative, plan.target / it->relative, ignored, attempts) && restored;
        }
        std::error_code ec;
        for (const auto& d : createdDirs) fs::remove(d, ec);  // (only when empty)
        if (!restored) fail("update_half", e.detail);
        throw;
    }
    log("Replaced " + std::to_string(done.size()) + " files");
}

// The AppImage: the new file renamed over the old one (atomic; the running launcher keeps the old one open).
void swapAppImage(const Plan& plan, const Log& log) {
    std::error_code ec;
    const auto perms = fs::status(plan.target, ec).permissions();
    if (!ec) fs::permissions(plan.source, perms | fs::perms::owner_exec | fs::perms::owner_read, ec);
    std::string error;
    if (!move(plan.source, plan.target, error, 1)) fail("update_cannot_replace", error);
    log("Replaced " + textOf(plan.target));
}

#ifdef __APPLE__
// The archive hash covers the whole download. Also check the extracted bundle
// before the exchange, so a damaged executable or resource cannot strand the user.
bool signedApp(const fs::path& app) {
    std::string program = "/usr/bin/codesign", path = app.string();
    char* args[] = {program.data(), const_cast<char*>("--verify"), const_cast<char*>("--deep"),
                    const_cast<char*>("--strict"), path.data(), nullptr};
    pid_t pid;
    if (posix_spawn(&pid, program.c_str(), nullptr, nullptr, args, environ)) return false;
    int status;
    pid_t result;
    do { result = waitpid(pid, &status, 0); } while (result < 0 && errno == EINTR);
    return result == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
#endif

// Each zip contains one package folder.
fs::path onlyFolder(const fs::path& dir) {
    fs::path found;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (!e.is_directory() || !found.empty()) fail("update_bad_package");
        found = e.path();
    }
    if (found.empty()) fail("update_bad_package");
    return found;
}
}  // namespace

// ------------------------------------------------------------ versions
std::string currentVersion() {
    if (!environment(kApiUrlEnv).empty())
        if (auto v = environment(kTestVersionEnv); !v.empty()) return v;
    return kVersion;
}

bool checksAllowed() {
    const std::string test = environment(kApiUrlEnv);
    return test.empty() ? kRelease && net::allowed(kApiUrl) : net::allowed(test);
}

std::vector<int> versionParts(std::string v) {
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) v.erase(0, 1);
    std::vector<int> parts;
    size_t i = 0;
    while (i < v.size()) {
        if (!std::isdigit(static_cast<unsigned char>(v[i]))) return {};
        long n = 0;
        while (i < v.size() && std::isdigit(static_cast<unsigned char>(v[i]))) n = std::min(n * 10 + (v[i++] - '0'), 1000000000L);
        parts.push_back(int(n));
        if (i == v.size() || v[i] != '.') break;
        ++i;
    }
    return parts;
}

int compareVersions(const std::string& a, const std::string& b) {
    const auto x = versionParts(a), y = versionParts(b);
    for (size_t i = 0; i < std::max(x.size(), y.size()); ++i) {
        const int p = i < x.size() ? x[i] : 0, q = i < y.size() ? y[i] : 0;
        if (p != q) return p < q ? -1 : 1;
    }
    return 0;
}

// ------------------------------------------------------------ releases
Release parseRelease(const std::string& apiJson, const std::string& manifestJson) {
    const auto release = json::parse(apiJson);
    if (!release || !release->isObject()) fail("update_bad_answer");
    Release r;
    r.tag = release->str("tag_name");
    r.notes = release->str("body");
    r.page = release->str("html_url");
    r.date = release->str("published_at");
    std::map<std::string, std::string> assets;
    if (const json::Value* list = release->find("assets"); list && list->isArray())
        for (const auto& a : list->items)
            if (!a.str("name").empty()) assets[a.str("name")] = a.str("browser_download_url");
    const auto m = json::parse(manifestJson);
    if (!m || !m->isObject() || versionParts(m->str("version")).empty()) fail("update_bad_answer");
    r.version = m->str("version");
    r.commit = m->str("commit");
    if (!m->str("date").empty()) r.date = m->str("date");
    if (!m->str("notes").empty()) r.notes = m->str("notes");  // (CHANGELOG.md's section; the API's body adds the downloads)
    if (r.tag.empty()) r.tag = "v" + r.version;
    if (compareVersions(r.tag, r.version) != 0) fail("update_bad_answer");
    if (const json::Value* packages = m->find("packages"); packages && packages->isObject())
        for (const auto& [key, p] : packages->members) {
            Package package{key, p.str("file"), lower(p.str("sha256")), {}, p.u64("size").value_or(0)};
            if (auto a = assets.find(package.file); a != assets.end()) package.url = a->second;
            r.packages[key] = package;
        }
    if (const json::Value* updater = m->find("updater"); updater && updater->isObject())
        for (const auto& [kind, key] : updater->members)
            if (key.isString()) r.updater[kind] = key.text;
    return r;
}

Release fetchLatest(const std::atomic<bool>* cancel) {
    const std::string url = environment(kApiUrlEnv).empty() ? kApiUrl : environment(kApiUrlEnv);
    std::string api;
    net::get({.url = url, .body = &api, .api = true, .cancel = cancel});
    const auto release = json::parse(api);
    if (!release || !release->isObject()) fail("update_bad_answer");
    std::string manifestUrl;
    if (const json::Value* list = release->find("assets"); list && list->isArray())
        for (const auto& a : list->items)
            if (a.str("name") == kManifestName) manifestUrl = a.str("browser_download_url");
    if (manifestUrl.empty()) fail("update_no_info");
    std::string manifest;
    net::get({.url = manifestUrl, .body = &manifest, .maxBody = 1u << 20, .cancel = cancel});
    return parseRelease(api, manifest);
}

// ------------------------------------------------------------ this installation

const char* kindKey(Kind kind) {
    switch (kind) {
    case Kind::MacBundle: return "macos-arm64";
    case Kind::AppImage: return "linux-appimage";
    case Kind::WindowsPortable: return "windows-portable";
    default: return "";
    }
}

Kind kindFromKey(const std::string& key) {
    for (Kind k : {Kind::AppImage, Kind::WindowsPortable, Kind::MacBundle})
        if (key == kindKey(k)) return k;
    return Kind::Unsupported;
}

Install detectInstall() {
    Install in;
    const fs::path exe = programFolder();
#ifndef __APPLE__
    std::error_code ec;
#endif
#ifdef _WIN32
    if (exe.empty() || packageKind(exe) != kindKey(Kind::WindowsPortable) || !fs::is_regular_file(exe / "rerun-launcher.exe", ec)) {
        return in;
    }
    in.kind = Kind::WindowsPortable;
    in.target = exe.parent_path();  // the programs are in its folder bin
    in.staging = in.target / ".update";
#elif defined(__APPLE__)
    const auto contents = exe.parent_path();
    const auto app = contents.parent_path();
    if (exe.filename() != "MacOS" || contents.filename() != "Contents" || app.extension() != ".app" ||
        packageKind(contents / "Resources") != kindKey(Kind::MacBundle)) {
        return in;
    }
    in.kind = Kind::MacBundle;
    in.target = app;
    // A unique private sibling is created only when Download is pressed.
#else
    const std::string appimage = environment("APPIMAGE");
    if (appimage.empty() || !fs::is_regular_file(pathOf(appimage), ec) || packageKind(exe) != kindKey(Kind::AppImage)) {
        return in;
    }
    in.kind = Kind::AppImage;
    in.target = pathOf(appimage);
    in.staging = in.target.parent_path() / ".rerun-update";
#endif
    return in;
}

std::optional<Package> packageFor(const Release& r, const Install& in) {
    if (in.kind == Kind::Unsupported) return std::nullopt;
    std::string key = kindKey(in.kind);
    if (auto u = r.updater.find(key); u != r.updater.end()) key = u->second;
    else return std::nullopt;  // (only kinds the manifest names update themselves)
    auto p = r.packages.find(key);
    if (p == r.packages.end() || p->second.url.empty() || p->second.sha256.size() != 64 || p->second.file.empty() ||
        p->second.file.find_first_of("/\\") != std::string::npos || p->second.file[0] == '.')
        return std::nullopt;
    return p->second;
}

// ------------------------------------------------------------ staging
void savePlan(const Plan& p, const fs::path& file) {
    Lines doc;
    doc.emplace_back("kind", kindKey(p.kind));
    doc.emplace_back("source", textOf(p.source));
    doc.emplace_back("target", textOf(p.target));
    doc.emplace_back("staging", textOf(p.staging));
    doc.emplace_back("version", p.version);
    doc.emplace_back("from_version", p.fromVersion);
    if (!writeWhole(file, writeLines(doc))) fail("net_cannot_write", textOf(file));
}

Plan loadPlan(const fs::path& file) {
    const std::string text = readText(file);
    if (text.empty()) fail("update_bad_plan", textOf(file));
    const auto doc = parseLines(text);
    const auto get = [&](const char* key) { return valueOf(doc, key); };
    Plan p;
    p.kind = kindFromKey(get("kind"));
    p.source = pathOf(get("source"));
    p.target = pathOf(get("target"));
    p.staging = pathOf(get("staging"));
    p.version = get("version");
    p.fromVersion = get("from_version");
    if (p.kind == Kind::Unsupported || p.source.empty() || p.target.empty() || p.staging.empty()) fail("update_bad_plan");
    return p;
}

Plan stage(const Release& r, Install in, const net::Progress& progress, const std::atomic<bool>* cancel, const Log& log) {
    const auto package = packageFor(r, in);
    if (!package) fail(in.kind == Kind::Unsupported ? "update_not_package" : "update_no_package");
    std::error_code ec;
#ifndef _WIN32
    if (in.kind == Kind::MacBundle) {
        std::string dir = (in.target.parent_path() / ".rerun-update.XXXXXX").string();
        if (!mkdtemp(dir.data())) fail("update_cannot_write_folder");
        in.staging = dir;
    } else
#endif
    {
        fs::remove_all(in.staging, ec);
        fs::create_directories(in.staging, ec);
    }
    if (ec) fail("update_cannot_write_folder", textOf(in.staging.parent_path()));
    struct StagingCleanup {
        fs::path dir;
        ~StagingCleanup() {
            std::error_code ignored;
            if (!dir.empty()) fs::remove_all(dir, ignored);
        }
    } cleanup{in.staging};
    const fs::path download = in.staging / pathOf(package->file), part = in.staging / pathOf(package->file + ".part");
    log("Downloading " + package->file + " (" + r.version + ")");
    net::get({.url = package->url, .file = part, .progress = progress, .cancel = cancel});
    if (package->size && fs::file_size(part, ec) != package->size) {
        fail("net_interrupted");
    }
    log("Checking SHA-256");
    if (hashOf(part, cancel) != package->sha256) fail("update_damaged");
    fs::rename(part, download, ec);
    if (ec) fail("net_cannot_write", textOf(download));
    Plan plan{in.kind, {}, in.target, in.staging, r.version, currentVersion()};
    if (in.kind == Kind::AppImage) {
        plan.source = download;
        fs::permissions(download, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read |
                                      fs::perms::others_exec, ec);
    } else {
        log("Unpacking");
        std::string error;
        const fs::path unpacked = in.staging / "new";
        if (!zip::unpack(download, unpacked, &error, cancel)) {
            fail("update_bad_package", error);
        }
        fs::remove(download, ec);
        plan.source = onlyFolder(unpacked);
        if (in.kind == Kind::MacBundle) {
            const auto contents = plan.source / "Contents";
            bool ok = plan.source.filename() == "ReRun.app" && packageKind(contents / "Resources") == kindKey(in.kind);
            // zip::unpack writes ordinary files. Only the known programs need execute permission.
            for (const char* name : {"rerun-launcher", "rerun"}) {
                const auto file = contents / "MacOS" / name;
                if (!fs::is_regular_file(file, ec)) { ok = false; break; }
                fs::permissions(file, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                                fs::perm_options::add, ec);
                if (ec) { ok = false; break; }
            }
            if (!ok) {
                fail("update_bad_package");
            }
        } else if (!fs::is_regular_file(plan.source / "bin/rerun-launcher.exe", ec) || packageKind(plan.source / "bin") != kindKey(in.kind)) {
            fail("update_bad_package");
        }
    }
    savePlan(plan, in.staging / "plan.txt");
    log("Ready: " + textOf(plan.source));
    cleanup.dir.clear();
    return plan;
}

// ------------------------------------------------------------ the swap
void apply(const Plan& plan, const Log& log, int attempts) {
    if (plan.kind == Kind::AppImage) return swapAppImage(plan, log);
    if (plan.kind == Kind::MacBundle) {
#ifdef __APPLE__
        if (!signedApp(plan.source)) fail("update_damaged");
        if (renamex_np(plan.source.c_str(), plan.target.c_str(), RENAME_SWAP))
            fail("update_cannot_replace");
        return;
#else
        fail("update_no_package");
#endif
    }
    const fs::path backup = plan.staging / "previous";
    std::error_code ec;
    fs::remove_all(backup, ec);
    swapFolder(plan, backup, log, attempts);
}

void startLauncher(const Plan& plan) {
#ifdef _WIN32
    const fs::path exe = plan.target / "bin" / "rerun-launcher.exe";
    std::wstring line = L"\"" + exe.wstring() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    const std::wstring dir = plan.target.wstring();
    if (CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
#elif defined(__APPLE__)
    auto program = (plan.target / "Contents/MacOS/rerun-launcher").string();
    char* argv[] = {program.data(), nullptr};
    pid_t pid;
    if (posix_spawn(&pid, program.c_str(), nullptr, nullptr, argv, environ))
        std::fprintf(stderr, "Cannot restart %s\n", program.c_str());
#else
    std::string program = plan.target.string();
    const std::string dir = plan.target.parent_path().string();
    char* argv[] = {program.data(), nullptr};
    const pid_t pid = fork();
    if (pid == 0) {
        if (fork() != 0) _exit(0);
        setsid();
        for (int fd = 3; fd < 1024; ++fd) close(fd);
        if (chdir(dir.c_str()) != 0) {
        }
        // (the AppImage runtime sets these again for the new image)
        unsetenv("APPIMAGE");
        unsetenv("APPDIR");
        unsetenv("ARGV0");
        unsetenv("OWD");
        execv(argv[0], argv);
        _exit(127);
    }
    if (pid > 0) {
        int status = 0;
        waitpid(pid, &status, 0);
    }
#endif
}

#ifdef _WIN32
void launchHelper(const Plan& plan, bool restart) {
    const fs::path helper = plan.staging / "helper";
    std::error_code ec;
    fs::remove_all(helper, ec);
    fs::create_directories(helper);
    for (const auto& e : fs::directory_iterator(plan.source / "bin")) {
        const std::string name = lower(textOf(e.path().filename()));
        if (name == "rerun-launcher.exe" || e.path().extension() == ".dll")
            fs::copy_file(e.path(), helper / e.path().filename(), fs::copy_options::overwrite_existing);
    }
    const fs::path exe = helper / "rerun-launcher.exe";
    std::wstring line = L"\"" + exe.wstring() + L"\" --apply-update \"" + (plan.staging / "plan.txt").wstring() + L"\" --wait-pid " +
                        std::to_wstring(GetCurrentProcessId()) + (restart ? L" --restart" : L"");
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    const std::wstring dir = helper.wstring();
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &startup, &process))
        fail("update_cannot_replace");
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}
#endif

namespace {
void reason(const std::exception& error, std::string& key, std::string& detail) {
    if (const auto* failure = dynamic_cast<const Failure*>(&error)) key = failure->key, detail = failure->detail;
    else detail = error.what();
}
}  // namespace

int applyMain(const std::vector<std::string>& args) {
    Plan plan;
    uint64_t waitPid = 0;
    bool restart = false;
    int attempts = 40;
    try {
        if (args.size() < 2) fail("update_bad_plan");
        plan = loadPlan(pathOf(args[1]));
        for (size_t i = 2; i < args.size(); ++i) {
            if (args[i] == "--wait-pid" && i + 1 < args.size()) waitPid = std::stoull(args[++i]);
            else if (args[i] == "--restart") restart = true;
            else if (args[i] == "--attempts" && i + 1 < args.size()) attempts = std::max(1, std::stoi(args[++i]));
            else fail("update_bad_plan", args[i]);
        }
    } catch (const std::exception& e) {
        std::cerr << "--apply-update: " << e.what() << "\n";
        return 2;
    }
    std::ofstream logFile(plan.staging / "update.log", std::ios::app);
    const Log log = [&](const std::string& line) {
        logFile << line << std::endl;
        std::cout << line << std::endl;
    };
    // the launcher that started this has a minute to close
    for (int i = 0; waitPid && processAlive(waitPid) && i < 600; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    bool ok = true;
    std::string key, detail;
    if (waitPid && processAlive(waitPid)) {
        ok = false;
        key = "update_still_open";
        log(key);
    } else {
        try {
            log("Updating " + textOf(plan.target) + " to " + plan.version);
            apply(plan, log, attempts);
            log("Updated");
        } catch (const std::exception& e) {
            ok = false, reason(e, key, detail);
            log(e.what());
        }
    }
    writeResult(plan, ok, key, detail);
    if (restart) startLauncher(plan);
    return ok ? 0 : 1;
}

bool finish(const Plan& plan, bool restart) {
#ifdef _WIN32
    try {
        launchHelper(plan, restart);
        return true;
    } catch (const std::exception& e) {
        std::string key, detail;
        reason(e, key, detail);
        writeResult(plan, false, key, detail);
        if (restart) startLauncher(plan);
        return false;
    }
#else
    std::ofstream logFile(plan.staging / "update.log", std::ios::app);
    const Log log = [&](const std::string& line) { logFile << line << std::endl; };
    bool ok = true;
    std::string key, detail;
    try {
        log("Updating " + textOf(plan.target) + " to " + plan.version);
        apply(plan, log);
        log("Updated");
    } catch (const std::exception& e) {
        ok = false, reason(e, key, detail);
        log(e.what());
    }
    writeResult(plan, ok, key, detail);
#ifdef __APPLE__
    // After a successful exchange this private directory contains the old bundle.
    logFile.close();
    std::error_code ec;
    fs::remove_all(plan.staging, ec);
#endif
    if (restart) startLauncher(plan);
    return false;
#endif
}

// ------------------------------------------------------------ results
fs::path resultFile() { return userFolder() / "update-result.txt"; }

void writeResult(const Plan& plan, bool ok, const std::string& key, const std::string& detail) {
    Lines doc;
    doc.emplace_back("ok", ok ? "1" : "0");
    doc.emplace_back("version", plan.version);
    doc.emplace_back("from_version", plan.fromVersion);
    doc.emplace_back("key", key), doc.emplace_back("detail", detail);
    // The Windows helper runs in a folder of its own, where it does not see whether the package keeps everything beside the program. The next start looks there
    // only if it does (engine/platform/folders.cpp)
    fs::path file = resultFile();
    if (plan.kind == Kind::WindowsPortable) {
        const fs::path beside = plan.target / file.filename();
        std::error_code ec;
        if (fs::is_regular_file(plan.target / kPortable, ec)) file = beside;
        else fs::remove(beside, ec);  // 1.0.1 and earlier always left it there, and nobody took it away
    }
    writeWhole(file, writeLines(doc));
}

std::optional<Result> takeResult() {
    const std::string text = readText(resultFile());
    if (text.empty()) return std::nullopt;
    std::error_code ec;
    fs::remove(resultFile(), ec);
    const auto doc = parseLines(text);
    const auto get = [&](const char* key) { return valueOf(doc, key); };
    Result r;
    r.ok = get("ok") == "1";
    r.version = get("version");
    r.fromVersion = get("from_version");
    r.key = get("key"), r.detail = get("detail");
    if (r.version.empty()) return std::nullopt;
    return r;
}

void cleanup(const Install& in) {
    if (in.staging.empty()) return;
    std::error_code ec;
    if (fs::exists(in.staging, ec)) fs::remove_all(in.staging, ec);
}
}  // namespace rerun::launcher::update

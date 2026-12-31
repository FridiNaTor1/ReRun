#include "process.h"

#include "places.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#elif defined(__ANDROID__)
#include "platform/android/activity.h"
#else
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <thread>
extern char** environ;
#endif

namespace rerun::launcher {
namespace fs = std::filesystem;

#ifdef _WIN32
namespace {
std::wstring widen(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}
// One argument quoted the way CommandLineToArgvW reads it back.
std::wstring quote(const std::wstring& arg) {
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') { ++slashes; continue; }
        out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}
}  // namespace

ChildProcess::~ChildProcess() {
    if (m_process) CloseHandle(m_process);
}
bool ChildProcess::start(const fs::path& program, const std::vector<std::string>& args, std::string* error) {
    std::wstring cmd = quote(program.wstring());
    for (const std::string& a : args) cmd += L" " + quote(widen(a));
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(program.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, program.parent_path().c_str(), &si, &pi)) {
        if (error) *error = textOf(program);
        return false;
    }
    CloseHandle(pi.hThread);
    m_process = pi.hProcess;
    return true;
}
bool ChildProcess::running() {
    if (!m_process) return false;
    if (WaitForSingleObject(m_process, 0) == WAIT_TIMEOUT) return true;
    DWORD code = 0;
    GetExitCodeProcess(m_process, &code);
    m_exitCode = int(code);
    CloseHandle(m_process);
    m_process = nullptr;
    return false;
}
bool openOutside(const std::string& what) {
    return reinterpret_cast<intptr_t>(ShellExecuteW(nullptr, L"open", widen(plainPath(what)).c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}
#elif defined(__ANDROID__)
ChildProcess::~ChildProcess() = default;
bool ChildProcess::start(const fs::path&, const std::vector<std::string>& args, std::string*) {
    // The activity adds --online itself
    const bool combined = args.size() == 5 && args[2] == "--later";
    if ((!combined && args.size() != 3) || args.back() != "--online" || args[0] != "--data") return false;
    activity::play(args[1], combined ? args[3] : "");
    return true;
}
bool ChildProcess::running() { return activity::playing(); }
void share(const fs::path& report) { activity::share(textOf(report)); }
bool openOutside(const std::string& what) { return what.rfind("https://", 0) == 0 && activity::open(what); }  // no folders: an app's own ones are closed to others
#else
ChildProcess::~ChildProcess() {
    // the game keeps running when the launcher closes; reap it if it already ended
    if (m_pid > 0) waitpid(m_pid, nullptr, WNOHANG);
}
bool ChildProcess::start(const fs::path& program, const std::vector<std::string>& args, std::string* error) {
    std::vector<std::string> all;
    all.push_back(program.string());
    all.insert(all.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (std::string& a : all) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = -1;
    if (posix_spawn(&pid, program.c_str(), nullptr, nullptr, argv.data(), environ) != 0) {
        if (error) *error = program.string();
        return false;
    }
    m_pid = pid;
    return true;
}
bool ChildProcess::running() {
    if (m_pid <= 0) return false;
    int status = 0;
    const pid_t r = waitpid(m_pid, &status, WNOHANG);
    if (r == 0) return true;
    m_exitCode = r == m_pid && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    m_pid = -1;
    return false;
}
bool openOutside(const std::string& what) {
#ifdef __APPLE__
    const char* opener = "/usr/bin/open";
#else
    const char* opener = "xdg-open";
#endif
    std::string target = what;
    // In Steam's Game Mode a browser has no window that anybody sees; Steam's own has
    if (inGameMode() && target.starts_with("https://")) target = "steam://openurl/" + target;
    char* argv[] = { const_cast<char*>(opener), target.data(), nullptr };
    pid_t pid = -1;
    if (posix_spawnp(&pid, opener, nullptr, nullptr, argv, environ) != 0) return false;
    std::thread([pid] { waitpid(pid, nullptr, 0); }).detach();  // some of them only end with the program they have opened
    return true;
}
#endif
}  // namespace rerun::launcher

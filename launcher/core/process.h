#pragma once
// Starting the game, and opening a folder or page with the system's program for it.
#include <filesystem>
#include <string>
#include <vector>

namespace rerun::launcher {
class ChildProcess {
public:
    ~ChildProcess();
    // Starts `program` with `args` (not through a shell). False with `error` set when it cannot.
    bool start(const std::filesystem::path& program, const std::vector<std::string>& args, std::string* error);
    // True while it runs; reaps it when it ended (exitCode() then holds its status).
    bool running();
    int exitCode() const { return m_exitCode; }

private:
#ifdef _WIN32
    void* m_process = nullptr;
#elif !defined(__ANDROID__)
    int m_pid = -1;
#endif
    int m_exitCode = 0;
};

// With the program that the system has for it: a folder, or an address. False when there is none
bool openOutside(const std::string& what);
#ifdef __ANDROID__
void share(const std::filesystem::path& report);  // with the program that the player chooses
#endif
}  // namespace rerun::launcher

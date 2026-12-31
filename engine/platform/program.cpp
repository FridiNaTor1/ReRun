#include "platform/program.h"

#include <SDL.h>

#include <cstdio>
#include <filesystem>
#include <utility>

#include "platform/log.h"
#include "platform/paths.h"
#include "platform/window.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace rerun::program {

#ifdef _WIN32
namespace {
// A pipe or a file that somebody has put there stays
bool leads(DWORD which) {
    const HANDLE out = GetStdHandle(which);
    return out && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN;
}
}  // namespace
#endif

void begin() {
#ifdef _WIN32
    const bool out = leads(STD_OUTPUT_HANDLE), errors = leads(STD_ERROR_HANDLE);
    if ((!out || !errors) && AttachConsole(ATTACH_PARENT_PROCESS)) {
        if (!out && !std::freopen("CONOUT$", "w", stdout)) log::print("program: no console for its words");
        if (!errors && !std::freopen("CONOUT$", "w", stderr)) log::print("program: no console for its errors");
    }
    // Windows 11 gives a program whose window is covered or minimised a clock of 15.6 ms and slow cores. Older ones have neither, nor the call
    using Set = BOOL(WINAPI*)(HANDLE, PROCESS_INFORMATION_CLASS, void*, DWORD);
    const auto set = reinterpret_cast<Set>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation")));
    for (const ULONG what : {PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION, PROCESS_POWER_THROTTLING_EXECUTION_SPEED}) {
        PROCESS_POWER_THROTTLING_STATE state{PROCESS_POWER_THROTTLING_CURRENT_VERSION, what, 0};
        if (!set || set(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof state)) break;
    }
#endif
}

void tell(const std::string& words) {
    log::print("%s", words.c_str());
    SDL_Window* over = window::handle();
#ifndef __ANDROID__  // a window of our own over the whole screen would hide it
    if (over) SDL_HideWindow(std::exchange(over, nullptr));
#endif
    if (SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "ReRun", words.c_str(), over) != 0) log::print("program: no window for that: %s", SDL_GetError());
}

bool instead(const std::string& name) {
    char* base = SDL_GetBasePath();
    if (!base) return false;
    fs::path file = paths::fromUtf8(base) / name;
    SDL_free(base);
#ifdef _WIN32
    file += ".exe";
#endif
    std::error_code error;
    if (!fs::is_regular_file(file, error)) return false;
#ifdef _WIN32
    std::wstring line = L"\"" + file.wstring() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(file.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, file.parent_path().c_str(), &startup, &process)) return false;
    CloseHandle(process.hThread), CloseHandle(process.hProcess);
    return true;
#else
    std::string program = file.string();
    char* argv[] = {program.data(), nullptr};
    execv(argv[0], argv);
    return false;
#endif
}

}  // namespace rerun::program

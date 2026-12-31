// ReRun.exe, the one program at the top of the Windows package: it starts bin/rerun-launcher.exe with the same words and ends.
// It needs no library of ours, for those lie in bin too.
#include <windows.h>

namespace {
constexpr DWORD kLongest = 32768;
wchar_t file[kLongest], line[2 * kLongest];

// What was written behind the program's own name, which may stand in quotes
const wchar_t* words(const wchar_t* all) {
    bool quoted = false;
    for (; *all && (quoted || (*all != L' ' && *all != L'\t')); ++all)
        if (*all == L'"') quoted = !quoted;
    return all;
}

int refuse(const wchar_t* why) {
    MessageBoxW(nullptr, why, L"ReRun", MB_OK | MB_ICONERROR);
    return 1;
}
}  // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    constexpr wchar_t kProgram[] = L"bin\\rerun-launcher.exe";
    DWORD end = GetModuleFileNameW(nullptr, file, kLongest);
    while (end && file[end - 1] != L'\\') --end;
    if (end + ARRAYSIZE(kProgram) > kLongest) return refuse(L"The path of this folder is too long.");
    lstrcpyW(file + end, kProgram);
    // Opened inside the ZIP file, Windows unpacks this program alone
    if (GetFileAttributesW(file) == INVALID_FILE_ATTRIBUTES)
        return refuse(L"The folder \"bin\" is missing beside ReRun.exe.\n\nUnpack the whole ZIP file first, then start ReRun.exe from the unpacked folder.");
    const wchar_t* rest = words(GetCommandLineW());
    if (lstrlenW(file) + lstrlenW(rest) + 3 > static_cast<int>(ARRAYSIZE(line))) return refuse(L"Too many words to pass on.");
    lstrcpyW(line, L"\""), lstrcatW(line, file), lstrcatW(line, L"\""), lstrcatW(line, rest);
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(file, line, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
        return refuse(L"Windows did not start bin\\rerun-launcher.exe. A virus scanner may hold it back.");
    AllowSetForegroundWindow(process.dwProcessId);
    CloseHandle(process.hThread), CloseHandle(process.hProcess);
    return 0;
}

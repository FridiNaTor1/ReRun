#include "platform/crash.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>

#include <csignal>
#else
#include <csignal>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/ucontext.h>
#include <unistd.h>
#include <unwind.h>
#endif

namespace rerun::crash {
namespace {
constexpr int kFrames = 48;
char sProgram[160];
char sWhat[256];  // of the exception that nobody has caught

#ifdef _WIN32
wchar_t sFile[1024];
HANDLE sOut = INVALID_HANDLE_VALUE;
void put(const char* text, size_t length) {
    DWORD done;
    WriteFile(sOut, text, static_cast<DWORD>(length), &done, nullptr);
}
#else
char sFile[1024];
int sOut = -1;
void put(const char* text, size_t length) {
    while (length > 0) {
        const ssize_t done = write(sOut, text, length);
        if (done <= 0) return;
        text += done, length -= static_cast<size_t>(done);
    }
}
#endif

// Without memory of its own: the heap may be what is broken
#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
void say(const char* format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    const int length = std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    if (length > 0) put(line, static_cast<size_t>(length) < sizeof line ? static_cast<size_t>(length) : sizeof line - 1);
}

void head(const char* fault) {
    say("%s\n", sProgram);
    const std::time_t now = std::time(nullptr);
    char when[64];
    if (const std::tm* utc = std::gmtime(&now); utc && std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S UTC", utc)) say("%s\n", when);
    say("%s\n", fault);
    if (sWhat[0]) say("%s\n", sWhat);
}

// The file's name alone: a whole path may have the player's name in it
template <class Char>
const Char* nameOf(const Char* path) {
    const Char* name = path;
    for (; *path; path++)
        if (*path == '/' || *path == '\\') name = path + 1;
    return name;
}

[[noreturn]] void unhandled() {
    if (const auto error = std::current_exception()) {
        try {
            std::rethrow_exception(error);
        } catch (const std::exception& e) {
            std::snprintf(sWhat, sizeof sWhat, "exception: %s", e.what());
        } catch (...) {
            std::snprintf(sWhat, sizeof sWhat, "exception of another kind");
        }
    }
    std::abort();
}

#ifdef _WIN32

void where(int number, uint64_t address) {
    HMODULE module = nullptr;
    wchar_t path[512] = L"";
    if (address && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(static_cast<uintptr_t>(address)), &module) &&
        GetModuleFileNameW(module, path, 511)) {
        char name[128] = "";
        WideCharToMultiByte(CP_UTF8, 0, nameOf(path), -1, name, sizeof name - 1, nullptr, nullptr);
        say("%2d %s+0x%llx\n", number, name, static_cast<unsigned long long>(address - reinterpret_cast<uintptr_t>(module)));
    } else say("%2d 0x%llx\n", number, static_cast<unsigned long long>(address));
}

void trace(CONTEXT context) {
#ifdef _M_X64
    for (int i = 0; i < kFrames && context.Rip; i++) {
        where(i, context.Rip);
        DWORD64 base = 0;
        if (auto* function = RtlLookupFunctionEntry(context.Rip, &base, nullptr)) {
            void* data = nullptr;
            DWORD64 frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, context.Rip, function, &context, &data, &frame, nullptr);
        } else {  // it calls nothing: or a jump to nowhere, whose caller is on top of the stack
            MEMORY_BASIC_INFORMATION memory;
            if (!VirtualQuery(reinterpret_cast<void*>(context.Rsp), &memory, sizeof memory) || memory.State != MEM_COMMIT || (memory.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return;
            context.Rip = *reinterpret_cast<DWORD64*>(context.Rsp), context.Rsp += 8;
        }
    }
#else
    void* frames[kFrames];
    (void)context;
    const int count = RtlCaptureStackBackTrace(0, kFrames, frames, nullptr);
    for (int i = 0; i < count; i++) where(i, reinterpret_cast<uintptr_t>(frames[i]));
#endif
}

bool begin() {
    static volatile LONG once = 0;
    if (InterlockedExchange(&once, 1)) return false;
    sOut = CreateFileW(sFile, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return sOut != INVALID_HANDLE_VALUE;
}
void end() { say("\n"), CloseHandle(sOut); }

LONG WINAPI fault(EXCEPTION_POINTERS* found) {
    constexpr DWORD kThrow = 0x20474343;  // a C++ exception that nobody takes: when this goes on, the runtime calls unhandled(), which knows what it says
    if (found->ExceptionRecord->ExceptionCode == kThrow) return EXCEPTION_CONTINUE_EXECUTION;
    if (!begin()) return EXCEPTION_CONTINUE_SEARCH;
    const auto& record = *found->ExceptionRecord;
    char what[128];
    if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2)
        std::snprintf(what, sizeof what, "fault 0x%08lx, %s 0x%llx", record.ExceptionCode, record.ExceptionInformation[0] == 0 ? "reading" : record.ExceptionInformation[0] == 1 ? "writing" : "running",
                      static_cast<unsigned long long>(record.ExceptionInformation[1]));
    else std::snprintf(what, sizeof what, "fault 0x%08lx", record.ExceptionCode);
    head(what), trace(*found->ContextRecord), end();
    return EXCEPTION_CONTINUE_SEARCH;
}

void aborted(int) {
    if (begin()) {
        CONTEXT context;
        RtlCaptureContext(&context);
        head("abort"), trace(context), end();
    }
    TerminateProcess(GetCurrentProcess(), 3);
}

#else

struct Place {
    uintptr_t at = 0;
    uintptr_t back = 0;  // ARM: the signal's own frame leads on to the return address and leaves out the place itself
};

struct Walk {
    Place from;  // the frames of this file and of the signal are passed over until here
    int count = 0;
    bool open = false;
    int passed = 0;
};

void where(int number, uintptr_t address) {
    Dl_info info{};
    if (address && dladdr(reinterpret_cast<void*>(address), &info) && info.dli_fname) {
        const uintptr_t offset = address - reinterpret_cast<uintptr_t>(info.dli_fbase);
        say("%2d %s+0x%llx%s%s\n", number, nameOf(info.dli_fname), static_cast<unsigned long long>(offset), info.dli_sname ? " " : "", info.dli_sname ? info.dli_sname : "");
    } else say("%2d 0x%llx\n", number, static_cast<unsigned long long>(address));
}

_Unwind_Reason_Code frame(_Unwind_Context* context, void* data) {
    Walk& walk = *static_cast<Walk*>(data);
    const auto address = static_cast<uintptr_t>(_Unwind_GetIP(context));
    if (!address) return _URC_END_OF_STACK;
    if (!walk.open) {
        if (address != walk.from.at && address != walk.from.back) return ++walk.passed > 200 ? _URC_END_OF_STACK : _URC_NO_REASON;
        walk.open = true;
        if (address == walk.from.at) return _URC_NO_REASON;  // it is written already
    }
    where(walk.count, address);
    return ++walk.count >= kFrames ? _URC_END_OF_STACK : _URC_NO_REASON;
}

Place placeOf(void* given) {
    const auto& machine = static_cast<ucontext_t*>(given)->uc_mcontext;
#if defined(__linux__) && defined(__x86_64__)
    return {static_cast<uintptr_t>(machine.gregs[16])};  // REG_RIP
#elif defined(__linux__) && defined(__aarch64__)
    return {static_cast<uintptr_t>(machine.pc), static_cast<uintptr_t>(machine.regs[30])};
#elif defined(__APPLE__) && defined(__aarch64__)
    return {static_cast<uintptr_t>(__darwin_arm_thread_state64_get_pc(machine->__ss))};
#elif defined(__APPLE__) && defined(__x86_64__)
    return {static_cast<uintptr_t>(machine->__ss.__rip)};
#else
    (void)machine;
    return {};
#endif
}

constexpr int kSignals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};
struct sigaction sBefore[std::size(kSignals)];

void fault(int signal, siginfo_t* info, void* context) {
    static volatile sig_atomic_t once = 0;
    // What was there before decides how the program ends; the instruction runs once more and meets it
    for (size_t i = 0; i < std::size(kSignals); i++) sigaction(kSignals[i], &sBefore[i], nullptr);
    if (once) return;
    once = 1;
    alarm(5);  // should the trace itself get stuck
    sOut = open(sFile, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (sOut >= 0) {
        char what[96];
        const char* name = signal == SIGSEGV ? "SIGSEGV" : signal == SIGBUS ? "SIGBUS" : signal == SIGFPE ? "SIGFPE" : signal == SIGILL ? "SIGILL" : "SIGABRT";
        if (signal == SIGABRT) std::snprintf(what, sizeof what, "%s", name);
        else std::snprintf(what, sizeof what, "%s, address 0x%llx", name, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(info->si_addr)));
        head(what);
        Walk walk{placeOf(context)};
        if (walk.from.at) where(walk.count++, walk.from.at);
        _Unwind_Backtrace(frame, &walk);
        if (!walk.open) {  // neither was met: then all there is, with our own frames
            walk.open = true;
            _Unwind_Backtrace(frame, &walk);
        }
        say("\n");
        close(sOut);
    }
    alarm(0);
    // A signal that somebody has sent does not come again by itself
    if (signal == SIGABRT || info->si_code <= 0) raise(signal);
}

#endif
}  // namespace

void watch(const std::filesystem::path& file, const char* program) {
#if defined(__SANITIZE_ADDRESS__)
    (void)file, (void)program;  // which says more
#else
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    if (const auto size = std::filesystem::file_size(file, error); !error && size > 64 * 1024) std::filesystem::remove(file, error);
    std::snprintf(sProgram, sizeof sProgram, "%s", program);
    if (file.native().size() >= std::size(sFile)) return;
    std::copy(file.native().begin(), file.native().end(), sFile);
    static bool watches = false;  // Android calls main again in the same process: what was there before must not become ourselves
    if (std::exchange(watches, true)) return;
    std::set_terminate(unhandled);
#ifdef _WIN32
    SetUnhandledExceptionFilter(fault);
    std::signal(SIGABRT, aborted);
    ULONG spare = 32 * 1024;  // for a stack that has come to its end
    SetThreadStackGuarantee(&spare);
#else
    _Unwind_Backtrace([](_Unwind_Context*, void*) { return _URC_END_OF_STACK; }, nullptr);  // its library is there from now on
    static char stack[64 * 1024];  // for a stack that has come to its end
    stack_t other{};
    other.ss_sp = stack, other.ss_size = sizeof stack;
    sigaltstack(&other, nullptr);
    struct sigaction action {};
    action.sa_sigaction = fault, action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for (size_t i = 0; i < std::size(kSignals); i++) sigaction(kSignals[i], &action, &sBefore[i]);
#endif
#endif
}

}  // namespace rerun::crash

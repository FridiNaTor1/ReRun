#include "platform/log.h"
#ifdef __ANDROID__
#include <android/log.h>
#endif

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <string>

namespace rerun::log {
namespace {
std::mutex sMutex;
std::FILE* sFile = nullptr;
bool sQuiet = false;
const auto sStart = std::chrono::steady_clock::now();

void write(const char* text, size_t length) {
#ifdef __ANDROID__
    if (!sQuiet) __android_log_print(ANDROID_LOG_INFO, "ReRun", "%.*s", static_cast<int>(length), text);
#else
    if (!sQuiet) std::fwrite(text, 1, length, stderr);
#endif
    if (sFile) {
        std::fwrite(text, 1, length, sFile);
        std::fflush(sFile);
    }
}
}  // namespace

std::filesystem::path older(const std::filesystem::path& file, int runs) {
    auto name = file.stem();
    name += "-" + std::to_string(runs), name += file.extension();
    return file.parent_path() / name;
}

bool open(const std::filesystem::path& file) {
    std::lock_guard<std::mutex> lock(sMutex);
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    if (sFile) std::fclose(sFile);
    // On Windows a file that another program still writes keeps its name. Then both write into it
    const auto last = older(file, 0);
    std::filesystem::rename(file, last, ec);
    if (!ec) {
        std::filesystem::remove(older(file, kOlder), ec);
        for (int runs = kOlder; runs > 0; runs--) std::filesystem::rename(older(file, runs - 1), older(file, runs), ec);
    }
#ifdef _WIN32
    sFile = _wfopen(file.c_str(), L"a");
#else
    sFile = std::fopen(file.c_str(), "a");
#endif
    if (!sFile) return false;
    const std::time_t now = std::time(nullptr);
    char when[64];
    if (const std::tm* utc = std::gmtime(&now); utc && std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S UTC\n", utc)) std::fputs(when, sFile), std::fflush(sFile);
    return true;
}

void close() {
    std::lock_guard<std::mutex> lock(sMutex);
    if (sFile) std::fclose(sFile);
    sFile = nullptr;
}

void setQuiet(bool quiet) { sQuiet = quiet; }

void line(const char* text) {
    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - sStart).count();
    char stamp[32];
    std::snprintf(stamp, sizeof stamp, "[%8.3f] ", t);
    const std::string whole = std::string(stamp) + text + '\n';
    std::lock_guard<std::mutex> lock(sMutex);
    write(whole.data(), whole.size());
}

void print(const char* format, ...) {
    char text[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    line(text);
}
}  // namespace rerun::log

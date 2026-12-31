#pragma once
// The runtime's log: each line to stderr and to a file with the
// time since start. Thread-safe; flushed per line so a crash keeps everything up to it.
#include <filesystem>

namespace rerun::log {
// Creates the folder; false (stderr only) when it cannot. The files of the last runs stay: game.log is this run, game-1.log the one before it
constexpr int kOlder = 9;
bool open(const std::filesystem::path& file);
std::filesystem::path older(const std::filesystem::path& file, int runs);  // the name that a file of so many runs ago has
void close();
void line(const char* text);
void print(const char* format, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
void setQuiet(bool quiet);  // no stderr copy
}  // namespace rerun::log

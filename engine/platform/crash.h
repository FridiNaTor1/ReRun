#pragma once
// A program that ends by a fault leaves a short trace in a file: which fault, and where as module and offset, which
// llvm-symbolizer or addr2line turn into lines with the program of the same version. The fault then ends the program as it would have.
#include <filesystem>

namespace rerun::crash {
// `program`: its name and version, the first line of a trace. Traces are added to the file; nothing is written before a fault
void watch(const std::filesystem::path& file, const char* program);
}  // namespace rerun::crash

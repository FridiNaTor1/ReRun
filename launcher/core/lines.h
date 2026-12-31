#pragma once
// Small files for people and programs: a line for each thing, `key value`. A \n in a value is written as \\n.
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace rerun::launcher {

using Lines = std::vector<std::pair<std::string, std::string>>;
std::map<std::string, std::string> parseLines(const std::string& text);
std::string writeLines(const Lines& lines);
std::string valueOf(const std::map<std::string, std::string>& lines, const std::string& key);  // empty: not there

}  // namespace rerun::launcher

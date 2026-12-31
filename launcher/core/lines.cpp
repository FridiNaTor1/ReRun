#include "lines.h"

#include <sstream>

namespace rerun::launcher {

std::map<std::string, std::string> parseLines(const std::string& text) {
    std::map<std::string, std::string> out;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const size_t space = std::min(line.find(' '), line.size());
        std::string value;
        for (size_t i = space + 1; i < line.size(); i++) {
            if (line[i] == '\\' && i + 1 < line.size()) value += line[++i] == 'n' ? '\n' : line[i];
            else value += line[i];
        }
        out[line.substr(0, space)] = value;
    }
    return out;
}

std::string writeLines(const Lines& lines) {
    std::string out;
    for (const auto& [key, value] : lines) {
        out += key + ' ';
        for (const char c : value) {
            if (c == '\n') out += "\\n";
            else if (c == '\\') out += "\\\\";
            else out += c;
        }
        out += '\n';
    }
    return out;
}

std::string valueOf(const std::map<std::string, std::string>& lines, const std::string& key) {
    const auto found = lines.find(key);
    return found == lines.end() ? std::string() : found->second;
}

}  // namespace rerun::launcher

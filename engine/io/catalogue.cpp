#include "io/catalogue.h"

#include <array>
#include <bitset>
#include <utility>

#include "io/byte_reader.h"
#include "platform/log.h"

namespace rerun {
namespace {

// Both the original's positional %0..%9 and the program's sequential arguments. A bare
// percent sign (e.g. "100% of") is literal. Inserted names are never parsed a second time.
template <typename Literal, typename Argument>
void parts(std::string_view line, Literal literal, Argument argument) {
    size_t next = 0;
    while (!line.empty()) {
        const size_t at = line.find('%');
        literal(line.substr(0, at));
        if (at == line.npos) break;
        line.remove_prefix(at + 1);
        if (line.starts_with('%')) {
            literal("%");
            line.remove_prefix(1);
        } else if (!line.empty() && line.front() >= '0' && line.front() <= '9') {
            argument(static_cast<size_t>(line.front() - '0'));
            line.remove_prefix(1);
        } else if (line.starts_with('d') || line.starts_with('s') || line.starts_with('S') || line.starts_with(".2f")) {
            argument(next++);
            line.remove_prefix(line.front() == '.' ? 3 : 1);
        } else literal("%");
    }
}

struct Arguments {
    std::bitset<10> values;
    std::array<size_t, 4> buttons{};
    bool operator==(const Arguments&) const = default;
};

Arguments arguments(std::string_view line) {
    Arguments used;
    constexpr std::string_view marks[] = {"{accept}", "{back}", "{start}", "{again}"};
    for (size_t i = 0; i < used.buttons.size(); i++)
        for (size_t at = line.find(marks[i]); at != line.npos; at = line.find(marks[i], at + marks[i].size())) used.buttons[i]++;
    parts(line, [](std::string_view) {}, [&](size_t index) {
        if (index >= used.values.size()) throw FormatError("too many text arguments");
        used.values.set(index);
    });
    return used;
}

}  // namespace

std::string fillText(std::string_view line, std::initializer_list<std::string> values) {
    std::string out;
    parts(line, [&](std::string_view word) { out += word; }, [&](size_t index) {
        if (index < values.size()) out += values.begin()[index];
    });
    return out;
}

std::vector<TextRow> readWords(std::string_view file) {
    std::vector<TextRow> rows;
    if (file.starts_with("\xef\xbb\xbf")) file.remove_prefix(3);
    for (size_t number = 1; !file.empty(); number++) {
        const size_t end = file.find('\n');
        std::string_view row = file.substr(0, end);
        file.remove_prefix(end == file.npos ? file.size() : end + 1);
        if (row.ends_with('\r')) row.remove_suffix(1);
        if (row.empty() || row.starts_with('#')) continue;
        const size_t a = row.find('\t'), b = a == row.npos ? row.npos : row.find('\t', a + 1);
        if (a == 0 || b == row.npos || row.find('\t', b + 1) != row.npos)
            throw FormatError("expected key, source and text on line " + std::to_string(number));
        std::string words;
        for (size_t i = b + 1; i < row.size(); i++) {
            if (row[i] == '\\' && i + 1 < row.size() && (row[i + 1] == 'n' || row[i + 1] == 's'))
                words += row[++i] == 'n' ? '\n' : ' ';
            else words += row[i];
        }
        rows.push_back({std::string(row.substr(0, a)), std::string(row.substr(a + 1, b - a - 1)), std::move(words)});
    }
    return rows;
}

Catalogue::Catalogue(std::vector<TextRow> english) {
    for (TextRow& row : english)
        if (!english_.emplace(row.key, std::move(row.words)).second) throw FormatError("duplicate English key " + row.key);
}

void Catalogue::select(std::string_view language, std::string_view file) {
    Table selected;
    const std::string tag(language);
    if (language != "en") {
        for (TextRow& row : readWords(file)) {
            const auto base = english_.find(row.key);
            if (base == english_.end()) {
                log::print("%s: unknown text key %s", tag.c_str(), row.key.c_str());
                continue;
            }
            if (row.words.empty()) {
                log::print("%s: empty %s, using English", tag.c_str(), row.key.c_str());
            } else if (arguments(base->second) != arguments(row.words)) {
                log::print("%s: wrong arguments for %s, using English", tag.c_str(), row.key.c_str());
                row.words.clear();
            }
            if (!selected.emplace(row.key, std::move(row.words)).second) throw FormatError("duplicate text key " + row.key);
        }
        for (const auto& [key, words] : english_) {
            const auto found = selected.find(key);
            if (found == selected.end()) {
                if (!words.empty()) log::print("%s: missing %s, using English", tag.c_str(), key.c_str());
            } else if (found->second.empty()) selected.erase(found);
        }
    }
    translated_ = std::move(selected);
}

const std::string& Catalogue::english(std::string_view key) const {
    const auto found = english_.find(key);
    return found == english_.end() ? none_ : found->second;
}

const std::string& Catalogue::operator[](std::string_view key) const {
    const auto found = translated_.find(key);
    return found == translated_.end() ? english(key) : found->second;
}

}  // namespace rerun

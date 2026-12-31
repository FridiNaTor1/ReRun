#include "data/texts.h"

#include <algorithm>
#include <utility>

#include "data/program.h"
#include "io/byte_reader.h"
#include "io/language.h"
#include "io/text.h"
#include "io/utf8.h"
#include "platform/log.h"

namespace rerun {
namespace {

struct File {
    std::string_view tag, file;
};
constexpr File kLanguages[] = {
#include "en.inc"
#include "de.inc"
#include "fr.inc"
#include "es.inc"
#include "it.inc"
#include "pt.inc"
#include "nl.inc"
#include "da.inc"
#include "sv.inc"
#include "nb.inc"
#include "fi.inc"
#include "pl.inc"
#include "ru.inc"
#include "ja.inc"
#include "ko.inc"
};

std::string numbered(int number) { return "cel." + std::to_string(number); }

}  // namespace

std::vector<std::string> readDiscTexts(const Disc& disc, std::string_view language) {
    std::string file = "CelText.txt";
    if (disc.layout() != pita::Layout::Xbox) {
        const auto tag = lowerText(language.substr(0, language.find_first_of("-_.")));
        file.insert(file.begin(), tag == "fr" ? 'f' : tag == "de" ? 'g' : tag == "it" ? 'i' : tag == "es" ? 's' : 'e');
    }
    return readCelText(disc.setting(file));
}

std::vector<std::string> readCelText(Bytes data) {
    // 0x176620: UTF-16, an empty line between two entries. Empty entries count.
    std::vector<std::string> lines;
    std::string line;
    for (size_t at = 0; at + 2 <= data.size(); at += 2) {
        const uint32_t c = littleEndian(data, at, 2);
        if (!c) break;
        appendUtf8(line, c);
        if (line.ends_with("\r\n\r\n")) line.resize(line.size() - 4), lines.push_back(std::exchange(line, {}));
    }
    lines.push_back(line);
    for (std::string& text : lines) std::erase(text, '\r');
    return lines;
}

Texts::Texts(const Disc& disc, std::string_view language) : words_(readWords(kLanguages[0].file)) {
    // The quick-play profile already has a filename in existing installations. 0x22b50
    // used the program's name when available and otherwise the port's English name.
    quickSave_ = Program(disc).text(0x279f9c, true).value_or(words_.english("quick_save"));

    // The port's numbered keys follow Xbox. The GameCube and the later editions
    // have different numbers and omit the Xbox commentary, even in the English file.
    if (disc.layout() != pita::Layout::Xbox) later_ = disc;
    else if (!disc.gameCube()) lines_ = readDiscTexts(disc);
    select(language);
}

std::string Texts::tagOf(std::string_view language) {
    const auto tag = languageTag(language);
    return std::any_of(std::begin(kLanguages), std::end(kLanguages), [&](const File& entry) { return entry.tag == tag; }) ? tag : std::string();
}

std::string Texts::without(std::string_view language, std::string_view key) {
    Catalogue words(readWords(kLanguages[0].file));
    const std::string tag = tagOf(language);
    for (const File& entry : kLanguages)
        if (entry.tag == tag && tag != "en") words.select(entry.tag, entry.file);
    return words[key];
}

void Texts::select(std::string_view language) {
    language_ = tagOf(language);
    if (language_.empty()) {
        log::print("no texts in the language %s: English", std::string(language).c_str());
        language_ = "en";
    }
    hints_.clear();
    if (later_) {
        try {
            const auto lines = readDiscTexts(*later_, language_);
            const int first = later_->layout() == pita::Layout::HD ? 363 : 366;
            if (lines.size() >= static_cast<size_t>(first + 10)) hints_.assign(lines.begin() + first, lines.begin() + first + 10);
        } catch (const FormatError&) {
            // Some installations have only the settings of one language.
        }
    }
    if (language_ == "en") return words_.select("en", {});
    for (const File& entry : kLanguages)
        if (entry.tag == language_) words_.select(entry.tag, entry.file);
}

const std::string& Texts::gateHint(int number) const {
    const size_t index = static_cast<size_t>(number - 0x16e);
    if (index < hints_.size() && !hints_[index].empty()) return hints_[index];
    return words_[index == 0 ? "missed_gate" : index == 1 ? "wrong_way" : "follow_arrow"];
}

const std::vector<Texts::Language>& Texts::languages() {
    static const std::vector<Language> kAll = [] {
        std::vector<Language> out;
        for (const File& entry : kLanguages) {
            Language& one = out.emplace_back(Language{std::string(entry.tag), std::string(entry.tag)});
            for (const TextRow& row : readWords(entry.file))
                if (row.key == "language_name") one.name = row.words;
        }
        std::sort(out.begin() + 1, out.end(), [](const Language& a, const Language& b) { return a.name < b.name; });
        return out;
    }();
    return kAll;
}

const std::string& Texts::operator[](int number) const {
    const std::string& word = words_[numbered(number)];
    if (word.empty() && static_cast<size_t>(number) < lines_.size()) return lines_[static_cast<size_t>(number)];
    return word;
}

std::string Texts::driverName(std::string_view name) const {
    // Pack +0x70 uses the short form for two drivers and the full form for the others.
    for (int i = 151; i <= 170; i++) {
        const std::string key = numbered(i);
        if (words_.english(key) == name) return words_[key];
    }
    return std::string(name);
}

std::string capitals(std::string_view text) {
    constexpr std::u32string_view lower = U"ąćęłńśźżœÿё", upper = U"ĄĆĘŁŃŚŹŻŒŸЁ";
    std::string out;
    bool mark = false;  // {accept} stays as it is
    while (!text.empty()) {
        const auto before = text;
        uint32_t c = takeUtf8(text);
        mark = c == '{' || (mark && c != '}');
        if (mark) out += before.substr(0, before.size() - text.size());
        else if (c == U'ß') out += "SS";
        else if ((c >= 'a' && c <= 'z') || (c >= U'à' && c <= U'þ' && c != U'÷') || (c >= U'а' && c <= U'я')) appendUtf8(out, c - 32);
        else if (const size_t i = lower.find(c); i != lower.npos) appendUtf8(out, upper[i]);
        else out += before.substr(0, before.size() - text.size());
    }
    return out;
}

}  // namespace rerun

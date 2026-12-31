#include "shell/achievements.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <locale>
#include <sstream>
#include <utility>

#include "io/file.h"
#include "platform/log.h"

namespace rerun::shell {
namespace {

// 2027-01-31T18:05:00Z
std::string dateOf(int64_t seconds) {
    using namespace std::chrono;
    const sys_seconds at{std::chrono::seconds(seconds)};
    const auto day = floor<days>(at);
    const year_month_day date(day);
    const hh_mm_ss time(at - day);
    char out[48];
    std::snprintf(out, sizeof out, "%04d-%02u-%02uT%02d:%02d:%02dZ", static_cast<int>(date.year()), static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()),
                  static_cast<int>(time.hours().count()), static_cast<int>(time.minutes().count()), static_cast<int>(time.seconds().count()));
    return out;
}

std::optional<int64_t> secondsOf(const std::string& date) {
    int y = 0, h = 0, m = 0, s = 0;
    unsigned month = 0, d = 0;
    char end = 0;
    if (std::sscanf(date.c_str(), "%d-%u-%uT%d:%d:%d%c", &y, &month, &d, &h, &m, &s, &end) != 7 || end != 'Z') return std::nullopt;
    using namespace std::chrono;
    const year_month_day day{year(y), std::chrono::month(month), std::chrono::day(d)};
    if (!day.ok() || h < 0 || h > 23 || m < 0 || m > 59 || s < 0 || s > 59) return std::nullopt;
    return sys_seconds(sys_days(day) + hours(h) + minutes(m) + seconds(s)).time_since_epoch().count();
}

std::filesystem::path with(std::filesystem::path file, const char* ending) { return file += ending; }

}  // namespace

const match::Standing* Moment::standing() const {
    const auto found = std::find_if(result.standings.begin(), result.standings.end(), [&](const match::Standing& s) { return s.player == player; });
    return found != result.standings.end() ? &*found : nullptr;
}

// ---- Who counts

Watcher::Watcher(const std::vector<Achievement>& list, const match::MatchSetup& setup, size_t world) : setup_(setup), world_(world) {
    for (size_t p = 0; p < setup.players.size(); p++)
        for (size_t a = 0; a < list.size(); a++)
            if (list[a].counter) all_.push_back({p, a, list[a].counter(), 0, {}});
}

std::vector<Gain> Watcher::step(const match::MatchResult& result, std::span<const match::Deed> deeds, std::span<const Record* const> records) {
    const bool decided = result.winner && !decided_;
    decided_ |= decided;
    std::vector<Gain> out;
    for (Watched& w : all_) {
        w.counter->step({setup_, result, deeds, w.player, decided, world_, w.player < records.size() ? records[w.player] : nullptr});
        Gain gain{w.player, w.achievement, w.counter->count, {}};
        std::set_difference(w.counter->parts.begin(), w.counter->parts.end(), w.toldParts.begin(), w.toldParts.end(), std::inserter(gain.parts, gain.parts.end()));
        if (gain.count <= w.told && gain.parts.empty()) continue;
        w.told = std::max(w.told, gain.count), w.toldParts = w.counter->parts;
        out.push_back(std::move(gain));
    }
    return out;
}

// ---- What a profile has

const Book::Entry& Book::operator[](std::string_view id) const {
    static const Entry kNothing;
    const auto found = entries_.find(id);
    return found != entries_.end() ? found->second : kNothing;
}

int Book::progress(const Achievement& a) const {
    const Entry& e = (*this)[a.id];
    if (e.achieved) return a.goal;
    if (a.kind == Achievement::Kind::Count) return std::min(a.goal, e.count);
    if (a.kind == Achievement::Kind::Parts) return std::min(a.goal, static_cast<int>(e.parts.size()));
    std::map<std::string, int> alike;
    int most = 0;
    for (const std::string& part : e.parts) most = std::max(most, ++alike[part.substr(0, part.find('/'))]);
    return std::min(a.goal, most);
}

bool Book::add(const Achievement& a, const Gain& gain, int64_t now) {
    Entry& e = entries_[a.id];
    e.count = std::max(e.count, gain.count);
    e.parts.insert(gain.parts.begin(), gain.parts.end());
    if (e.achieved || progress(a) < a.goal) return false;
    e.achieved = now;
    return true;
}

void Book::merge(const Book& other) {
    for (const auto& [id, theirs] : other.entries_) {
        Entry& ours = entries_[id];
        if (theirs.achieved) ours.achieved = std::min(ours.achieved.value_or(*theirs.achieved), *theirs.achieved);
        ours.count = std::max(ours.count, theirs.count);
        ours.parts.insert(theirs.parts.begin(), theirs.parts.end());
    }
}

void Book::settle(const std::vector<Achievement>& list, int64_t now) {
    for (const Achievement& a : list)
        if (const auto e = entries_.find(a.id); e != entries_.end() && !e->second.achieved && progress(a) >= a.goal) e->second.achieved = now;
}

// A line for each: its name, the date or a -, the count, the parts
std::string write(const Book& book) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "rerun-achievements 1\n";
    for (const auto& [id, e] : book.entries_) {
        out << id << ' ' << (e.achieved ? dateOf(*e.achieved) : "-") << ' ' << e.count;
        for (const std::string& part : e.parts) out << ' ' << part;
        out << '\n';
    }
    out << "end\n";
    return out.str();
}

bool read(std::string_view text, Book& out) {
    std::istringstream in{std::string(text)};
    std::string line;
    if (!std::getline(in, line) || line != "rerun-achievements 1") return false;
    Book book;
    while (std::getline(in, line)) {
        if (line == "end") {
            out = std::move(book);
            return true;
        }
        std::istringstream row(line);
        row.imbue(std::locale::classic());
        std::string id, date;
        Book::Entry e;
        if (!(row >> id >> date >> e.count) || e.count < 0) return false;
        if (date != "-" && !(e.achieved = secondsOf(date))) return false;
        for (std::string part; row >> part;) e.parts.insert(part);
        book.entries_[id] = std::move(e);
    }
    return false;
}

// ---- On the disk. A new file first, then it takes the old one's place, and that one stays as .old: whatever happens, one of the three is whole.
// They only ever get more, so all that can be read count together

namespace {

constexpr const char* kFiles[] = {"", ".new", ".old"};

Book load(const std::filesystem::path& file) {
    Book out;
    for (const char* ending : kFiles) {
        const std::filesystem::path name = with(file, ending);
        std::error_code error;
        if (!std::filesystem::exists(name, error)) continue;
        try {
            const std::vector<uint8_t> data = readFile(name);
            Book one;
            if (read({reinterpret_cast<const char*>(data.data()), data.size()}, one)) out.merge(one);
            else log::print("achievements: %s is not whole", name.string().c_str());
        } catch (const std::exception& e) {
            log::print("achievements: %s", e.what());
        }
    }
    return out;
}

void store(const std::filesystem::path& file, Book book) {
    book.merge(load(file));  // another program may have the same folder
    const std::string text = write(book);
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    if (!writeFile(with(file, ".new"), text.data(), text.size())) return log::print("achievements: cannot write %s", file.string().c_str());
    std::filesystem::rename(file, with(file, ".old"), error);  // there may be none yet
    std::filesystem::rename(with(file, ".new"), file, error);
    if (error) log::print("achievements: cannot write %s", file.string().c_str());
}

}  // namespace

Books::Open& Books::open(const std::string& profile) {
    const auto found = open_.find(profile);
    if (found != open_.end()) return found->second;
    wait();
    return open_[profile] = {load(folder_ / (fileName(profile) + ".achievements")), false};
}

const Book& Books::of(const std::string& profile) { return open(profile).book; }

bool Books::add(const std::string& profile, const Achievement& a, const Gain& gain, int64_t now) {
    Open& book = open(profile);
    book.changed = true;
    return book.book.add(a, gain, now);
}

void Books::merge(const std::string& profile, const Book& other, int64_t now) {
    auto& dest = open(profile);
    dest.book.merge(other);
    dest.book.settle(achievements(), now);
    dest.changed = true;
}

void Books::keep() {
    std::vector<std::pair<std::filesystem::path, Book>> all;
    for (auto& [profile, open] : open_)
        if (std::exchange(open.changed, false)) all.emplace_back(folder_ / (fileName(profile) + ".achievements"), open.book);
    if (all.empty()) return;
    wait();
    writing_ = std::async(std::launch::async, [all = std::move(all)] {
        for (const auto& [file, book] : all) store(file, book);
    });
}

void Books::wait() {
    if (writing_.valid()) writing_.get();
}

void Books::forget(const std::string& profile) {
    wait();
    open_.erase(profile);
    std::error_code error;
    for (const char* ending : kFiles) std::filesystem::remove(with(folder_ / (fileName(profile) + ".achievements"), ending), error);
}

}  // namespace rerun::shell

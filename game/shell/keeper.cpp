#include "shell/keeper.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <string_view>
#include <utility>

#include "io/file.h"
#include "platform/log.h"

namespace rerun::shell {
namespace {

std::string nameNow() {
    const std::time_t now = std::time(nullptr);
    std::tm parts{};
#ifdef _WIN32
    localtime_s(&parts, &now);
#else
    localtime_r(&now, &parts);
#endif
    char name[32];
    std::strftime(name, sizeof name, "%Y-%m-%d_%H-%M-%S", &parts);
    return name;
}

match::ReplayEnd endOf(const match::MatchResult& result) {
    match::ReplayEnd end;
    end.over = true;
    end.cars = static_cast<uint8_t>(std::min<size_t>(result.standings.size(), 255));
    for (const match::Standing& standing : result.standings) {
        if (!standing.began || *standing.began >= 255) continue;  // whoever left has the place of his car
        if (end.places.size() <= *standing.began) end.places.resize(*standing.began + 1);
        end.places[*standing.began] = static_cast<uint8_t>(std::clamp(standing.place + 1, 1, 255));
    }
    if (result.winner && *result.winner < result.standings.size()) {
        const match::Standing& first = result.standings[*result.winner];
        if (first.player && *first.player < 255) end.winner = static_cast<uint8_t>(*first.player);
        end.character = first.character, end.team = result.winningTeam();
    }
    return end;
}

}  // namespace

bool Keeper::ours(const std::string& name) {
    constexpr std::string_view kForm = "0000-00-00_00-00-00";
    if (name.size() < kForm.size()) return false;
    for (size_t i = 0; i < kForm.size(); i++)
        if (kForm[i] == '0' ? name[i] < '0' || name[i] > '9' : name[i] != kForm[i]) return false;
    return true;
}

Keeper::Keeper(std::filesystem::path folder) : folder_(std::move(folder)), thread_([this] { run(); }) {}

Keeper::~Keeper() {
    ended();
    {
        const std::lock_guard hold(lock_);
        ends_ = true;
    }
    wake_.notify_one();
    thread_.join();
}

void Keeper::begin(match::ReplayAbout about) {
    ended();
    // Two within one second: the second one's name comes after the first one's
    std::string name = nameNow();
    if (last_.starts_with(name)) name = last_ + "a";
    last_ = name;
    about_ = std::move(about);
    if (about_.online) name.append(kOnline);
    file_ = folder_ / name.append(kEnding);
    fresh_ = true;
}

void Keeper::follow(const match::Recording& match, const match::MatchResult& result, std::vector<match::Correction> corrections, uint32_t repairs) {
    if (file_.empty() || over_) return;
    if (repairs != repairs_ || match.steps < steps_) {  // from the beginning, in place of what the file has
        repairs_ = repairs, steps_ = 0, halts_ = changes_ = hashes_ = 0, fresh_ = true;
        part_ = {};
    }
    const auto news = [](auto& to, const auto& from, size_t& had) {
        to.insert(to.end(), from.begin() + static_cast<std::ptrdiff_t>(had), from.end());
        had = from.size();
    };
    for (match::Correction& one : corrections) part_.corrections.push_back(std::move(one));
    const uint32_t before = std::exchange(steps_, match.steps);
    size_t inputs = size_t{before} * match.setup.players.size();
    news(part_.match.inputs, match.inputs, inputs);
    part_.match.steps += match.steps - before;
    news(part_.match.halts, match.halts, halts_), news(part_.match.changes, match.changes, changes_), news(part_.match.hashes, match.hashes, hashes_);
    if ((over_ = result.over)) hand(endOf(result));
    else if (before / kEvery != steps_ / kEvery) hand();
}

void Keeper::ended() {
    if (steps_ && !over_) hand(match::ReplayEnd{});
    file_.clear();
    part_ = {}, steps_ = repairs_ = 0, halts_ = changes_ = hashes_ = 0, over_ = fresh_ = false;
}

// What is new goes to the thread
void Keeper::hand(std::optional<match::ReplayEnd> end) {
    Work work;
    work.file = file_, work.players = about_.setup.players.size(), work.end = std::move(end);
    if (std::exchange(fresh_, false)) work.start = match::replayStart(about_);
    const uint32_t next = part_.first + part_.match.steps;
    work.part = std::exchange(part_, {});
    part_.first = next;
    {
        const std::lock_guard hold(lock_);
        waiting_.push_back(std::move(work));
    }
    wake_.notify_one();
}

void Keeper::settle() {
    std::unique_lock hold(lock_);
    done_.wait(hold, [this] { return waiting_.empty() && !writes_; });
}

void Keeper::run() {
    for (;;) {
        std::vector<Work> now;
        bool ends = false;
        {
            std::unique_lock hold(lock_);
            writes_ = false;
            if (waiting_.empty()) done_.notify_all();
            wake_.wait(hold, [this] { return ends_ || !waiting_.empty(); });
            now.swap(waiting_), ends = ends_, writes_ = true;
        }
        for (const Work& work : now) write(work);
        if (ends) return;
    }
}

void Keeper::write(const Work& work) {
    if (work.start.empty() && work.file == broken_) return;
    std::error_code error;
    std::vector<uint8_t> bytes = work.start;
    const auto add = [&](const std::vector<uint8_t>& more) { bytes.insert(bytes.end(), more.begin(), more.end()); };
    if (work.part.match.steps || !work.part.corrections.empty()) add(match::replayPart(work.part, work.players));
    if (work.end) add(match::replayEnd(*work.end));
    broken_.clear();
    if (work.start.empty()) {
        std::ofstream file(work.file, std::ios::binary | std::ios::app);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        file.close();
        if (!file) broken_ = work.file, log::print("recordings: cannot write %s", work.file.string().c_str());
        return;
    }
    std::filesystem::create_directories(folder_, error);
    std::filesystem::path fresh = work.file;
    fresh += ".new";
    if (!writeFile(fresh, bytes.data(), bytes.size())) return void((broken_ = work.file, log::print("recordings: cannot write %s", fresh.string().c_str())));
    std::filesystem::rename(fresh, work.file, error);
    thin(work.file);
}

void Keeper::thin(const std::filesystem::path& file) const {
    std::error_code error;
    const auto online = [](const std::string& name) { return name.find(kOnline) != std::string::npos; };
    std::vector<std::filesystem::path> all;
    for (const auto& entry : std::filesystem::directory_iterator(folder_, error)) {
        const std::string name = entry.path().stem().string();
        if (entry.path().extension() == kEnding && ours(name) && !name.ends_with(kMarked) && online(name) == online(file.stem().string())) all.push_back(entry.path());
    }
    std::sort(all.begin(), all.end());  // their names are their times
    for (size_t i = 0; i + kMatches < all.size(); i++) std::filesystem::remove(all[i], error);
}

}  // namespace rerun::shell

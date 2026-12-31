#include "shell/keeper.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <string_view>
#include <utility>

#include "io/file.h"
#include "platform/log.h"

namespace rerun::shell {
namespace {

constexpr const char* kEnding = ".rec";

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

// What somebody has put there under another name stays
bool ours(const std::string& name) {
    constexpr std::string_view kForm = "0000-00-00_00-00-00";
    if (name.size() < kForm.size()) return false;
    for (size_t i = 0; i < kForm.size(); i++)
        if (kForm[i] == '0' ? name[i] < '0' || name[i] > '9' : name[i] != kForm[i]) return false;
    return true;
}

}  // namespace

Keeper::Keeper(std::filesystem::path folder) : folder_(std::move(folder)), thread_([this] { run(); }) {}

Keeper::~Keeper() {
    {
        const std::lock_guard hold(lock_);
        ends_ = true;
    }
    wake_.notify_one();
    thread_.join();
}

void Keeper::begin(std::string_view kind) {
    // Two within one second: the second one's name comes after the first one's
    std::string name = nameNow();
    if (last_.starts_with(name)) name = last_ + "a";
    last_ = name;
    file_ = folder_ / name.append(kind).append(kEnding);
}

void Keeper::take(const match::Recording& match) {
    if (file_.empty() || !match.steps) return;
    {
        const std::lock_guard hold(lock_);
        const auto same = std::find_if(waiting_.begin(), waiting_.end(), [&](const Work& w) { return w.file == file_; });
        if (same != waiting_.end()) same->match = match;
        else waiting_.push_back({file_, match});
    }
    wake_.notify_one();
}

void Keeper::follow(const match::Recording& match, bool over, bool corrected) {
    if (!match.steps) return;
    const bool another = !online_.steps || match.steps < online_.steps || !(match.setup == online_.setup);
    if (another) ended();
    if (another || corrected != corrected_) begin(corrected ? kCorrected : kOnline);
    corrected_ = corrected;
    if (another) online_.setup = match.setup;
    else if (match.steps == online_.steps) return;
    const uint32_t before = std::exchange(online_.steps, match.steps);
    online_.inputs.insert(online_.inputs.end(), match.inputs.begin() + static_cast<std::ptrdiff_t>(online_.inputs.size()), match.inputs.end());
    if (online_.changes.size() != match.changes.size()) online_.changes = match.changes;
    if (online_.hashes.size() != match.hashes.size()) online_.hashes = match.hashes;
    if (over || before / kEvery != match.steps / kEvery) take(online_);
}

void Keeper::ended() {
    if (online_.steps) take(online_);
    online_ = {};
}

void Keeper::run() {
    for (;;) {
        std::vector<Work> now;
        bool ends = false;
        {
            std::unique_lock hold(lock_);
            wake_.wait(hold, [this] { return ends_ || !waiting_.empty(); });
            now.swap(waiting_), ends = ends_;
        }
        for (const Work& work : now) write(work);
        if (ends) return;
    }
}

void Keeper::write(const Work& work) const {
    std::error_code error;
    std::filesystem::create_directories(folder_, error);
    std::filesystem::path fresh = work.file;
    fresh += ".new";
    const std::vector<uint8_t> bytes = match::writeRecording(work.match);
    if (!writeFile(fresh, bytes.data(), bytes.size())) return log::print("recordings: cannot write %s", fresh.string().c_str());
    std::filesystem::rename(fresh, work.file, error);
    const auto online = [](const std::filesystem::path& file) { return file.stem().string().find(kOnline) != std::string::npos; };
    std::vector<std::filesystem::path> all;
    for (const auto& entry : std::filesystem::directory_iterator(folder_, error))
        if (entry.path().extension() == kEnding && ours(entry.path().stem().string()) && online(entry.path()) == online(work.file)) all.push_back(entry.path());
    std::sort(all.begin(), all.end());  // their names are their times
    for (size_t i = 0; i + kMatches < all.size(); i++) std::filesystem::remove(all[i], error);
}

}  // namespace rerun::shell

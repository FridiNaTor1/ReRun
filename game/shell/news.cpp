#include "shell/news.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <utility>

namespace rerun::shell {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr float kTop = 3, kBottom = 22, kScale = 0.74f, kApart = 70, kSpeed = 70;  // the page's units a second
constexpr float kNote = 0.8f;
constexpr Argb kRed = 0xff8e160c, kYellow = 0xfffff04a;
constexpr double kStays = 9, kMoves = 0.3;
constexpr std::array kMarks{60, 30, 15, 10, 5, 3, 2, 1, 0};  // minutes

// Rounded up; 0: it is time. Nothing: no word of it, more than an hour away, or long over
std::optional<int> minutes(const std::optional<Clock::time_point>& at) {
    if (!at) return {};
    const auto left = std::chrono::ceil<std::chrono::minutes>(*at - Clock::now()).count();
    if (left > 60 || left < -10) return {};
    return static_cast<int>(std::max<int64_t>(left, 0));
}

// The version stays refused, however long ago that began
std::optional<int> refusedIn(const Directory::News& news) { return outdated(news) ? 0 : minutes(news.update); }

std::string restarts(const Texts& t, int left) {
    return left == 0 ? t["news_restart_now"] : left == 1 ? t["news_restart_one"] : Texts::fill(t["news_restart"], {std::to_string(left)});
}
std::string updates(const Texts& t, const std::string& newest, int left) {
    return Texts::fill(t[left == 0 ? "news_update_now" : left == 1 ? "news_update_one" : "news_update"], {newest, std::to_string(left)});
}

}  // namespace

bool outdated(const Directory::News& news) { return news.update && *news.update <= Clock::now(); }

std::vector<std::string> warnings(const Texts& texts, const Directory::News& news) {
    std::vector<std::string> out;
    if (const auto left = minutes(news.restart)) out.push_back(restarts(texts, *left));
    if (const auto left = refusedIn(news)) out.push_back(updates(texts, news.newest, *left));
    return out;
}

std::string refusal(const Texts& texts, const Directory& d) {
    if (d.news.newest.empty()) return texts["spy_version"];
    return Texts::fill(texts["update_needed"], {d.defaults.version, d.news.newest});
}

std::string problem(const Texts& texts, const Directory& d) {
    if (d.issue == "spy_version") return refusal(texts, d);
    if (d.issue == "spy_lost" || d.issue == "spy_failed")
        if (const auto left = minutes(d.news.restart); left && *left <= 1) return texts["spy_restarting"];
    return d.issue.empty() ? std::string() : texts[d.issue];
}

void NewsSign::draw(Canvas& canvas, const Texts& texts, const Directory::News& news, double now) {
    auto lines = warnings(texts, news);
    const size_t alarms = lines.size();
    if (!news.text.empty()) lines.push_back(news.text);
    if (!news.newest.empty() && !refusedIn(news)) lines.push_back(Texts::fill(texts["news_newer"], {news.newest}));
    if (lines.size() != std::exchange(lines_, lines.size())) since_ = now;
    if (lines.empty()) return;
    canvas.area(canvas.left(), kTop - 3, canvas.right(), kBottom + 4, 0xff393840);
    canvas.area(canvas.left(), kTop - 2, canvas.right(), kBottom + 3, 0xff7d7986);
    canvas.area(canvas.left(), kTop, canvas.right(), kBottom + 1, 0xff393840);
    canvas.area(canvas.left(), kTop + 1, canvas.right(), kBottom, alarms ? kRed : colour::kDarkGreen);
    const auto wide = [&](const std::string& line) { return canvas.textSize(line, kScale, true)[0]; };
    float all = -kApart;
    for (const auto& line : lines) all += wide(line) + kApart;
    // Beside the finger's way back
    const float left = canvas.touching ? std::max(canvas.left(), 100.0f) : canvas.left(), room = canvas.right() - left;
    float x = left + (room - all) / 2;
    if (all > room - 40) {
        const double round = static_cast<double>((room + all) / kSpeed);
        x = canvas.right() - static_cast<float>(std::fmod(now - since_, round)) * kSpeed;
    }
    for (size_t i = 0; i < lines.size(); i++) {
        canvas.text(lines[i], i < alarms ? kYellow : alarms ? colour::kWhite : colour::kGreen, x, kTop - 4, {.scale = kScale, .small = true});
        x += wide(lines[i]) + kApart;
    }
}

void NewsNote::step(const Texts& texts, const Directory::News& news, double now) {
    const std::array left{minutes(news.restart), refusedIn(news)};
    for (size_t i = 0; i < left.size(); i++) {
        if (!left[i]) {
            told_[i] = -1;
            continue;
        }
        // The smallest mark that is not below
        const int mark = *std::ranges::find_if(kMarks.rbegin(), kMarks.rend(), [&](int m) { return m >= *left[i]; });
        if (std::exchange(told_[i], mark) == mark) continue;
        waiting_.push_back(i ? updates(texts, news.newest, *left[i]) : restarts(texts, *left[i]));
    }
    if (waiting_.empty()) return;
    if (since_ < 0) since_ = now;
    if (now >= since_ + kStays) waiting_.pop_front(), since_ = -1;
}

void NewsNote::draw(Canvas& canvas, double now) const {
    if (waiting_.empty() || since_ < 0) return;
    const float out = static_cast<float>(std::clamp(std::min(now - since_, since_ + kStays - now) / kMoves, 0.0, 1.0));
    const std::string words = canvas.wrapped(waiting_.front(), 400, kNote, true);
    const auto size = canvas.textSize(words, kNote, true);
    const float half = size[0] / 2 + 14, high = size[1] + 6;
    const float top = canvas.bottom() - (high + 10) * out;
    canvas.area(320 - half - 3, top - 3, 320 + half + 3, top + high + 3, 0xff393840);
    canvas.area(320 - half - 2, top - 2, 320 + half + 2, top + high + 2, 0xff7d7986);
    canvas.area(320 - half, top, 320 + half, top + high, kRed);
    canvas.text(words, kYellow, 320, top, {.scale = kNote, .centred = true, .small = true});
}

}  // namespace rerun::shell

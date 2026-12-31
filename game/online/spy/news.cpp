#include "online/spy/news.h"

#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <utility>

#include "io/utf8.h"
#include "online/spy/config.h"

namespace rerun::online::spy {
namespace {

using namespace std::chrono_literals;

constexpr uint8_t kNews = 7;
constexpr size_t kLongest = 400;  // bytes of the text
constexpr auto kSeen = 2s, kFirstRetry = 10s;

std::optional<uint32_t> seconds(std::string_view text) {
    uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) return {};
    return value;
}

}  // namespace

// 0, a field with words NAME=VALUE, then the text to the end
News readNews(std::string_view reply) {
    const auto require = [](bool ok) { if (!ok) throw std::runtime_error("No news from WarriorSpy"); };
    require(reply.size() >= 2 && reply[0] == 0);
    const size_t length = static_cast<uint8_t>(reply[1]);
    require(reply.size() >= 2 + length);
    std::string_view words = reply.substr(2, length), text = reply.substr(2 + length);
    News out;
    while (!words.empty()) {
        const std::string_view word = words.substr(0, words.find(' '));
        words.remove_prefix(std::min(word.size() + 1, words.size()));
        const size_t is = word.find('=');
        if (is == word.npos) continue;
        const auto name = word.substr(0, is), value = word.substr(is + 1);
        if (name == "restart") out.restart = seconds(value);
        if (name == "update") out.update = seconds(value);
        if (name == "newest" && value.size() <= 32 && value.find_first_not_of("0123456789.") == value.npos) out.newest = value;
    }
    if (out.newest.empty()) out.update.reset();
    for (text = text.substr(0, kLongest); !text.empty();) {
        const auto rest = text;
        const auto code = takeUtf8(text);
        if (code == 0xfffd) continue;
        if (code < 32 || code == 127) out.text += ' ';
        else out.text += rest.substr(0, rest.size() - text.size());
    }
    while (out.text.ends_with(' ')) out.text.pop_back();
    return out;
}

News news(const Server& server) { return readNews(ask(server, kNews, {server.version, server.platform})); }

NewsDesk::NewsDesk(Server server, std::chrono::milliseconds every) : server_(std::move(server)), every_(every), thread_([this] { run(); }) {}

NewsDesk::~NewsDesk() {
    stop();
    thread_.join();
}

void NewsDesk::stop() {
    {
        std::lock_guard guard(lock_);
        stop_ = true;
    }
    wake_.notify_one();
}

void NewsDesk::seen(Often often) {
    std::lock_guard guard(lock_);
    const auto now = Clock::now();
    const bool first = !seen_ || now - *seen_ > kSeen;
    if (first) opened_ = now;
    seen_ = now;
    if (std::exchange(often_, often) != often || first) wake_.notify_one();
}

std::optional<News> NewsDesk::take() {
    std::lock_guard guard(lock_);
    return std::exchange(news_, {});
}

void NewsDesk::run() {
    std::unique_lock guard(lock_);
    std::chrono::milliseconds retry{};
    while (!stop_) {
        const auto now = Clock::now();
        if (!seen_ || now - *seen_ > kSeen) {
            wake_.wait(guard);
            continue;
        }
        const auto apart = retry.count() ? retry : often_ == Often::Match ? 2 * every_ : every_;
        if (often_ == Often::Once && !retry.count() && answered_ && *answered_ >= *opened_) {
            wake_.wait_for(guard, kSeen);
            continue;
        }
        if (answered_ && now < *answered_ + apart) {
            // Not longer than it is seen: whoever goes from a match to the menus gets the shorter time
            wake_.wait_until(guard, std::min(*answered_ + apart, now + std::chrono::duration_cast<Clock::duration>(kSeen)));
            continue;
        }
        guard.unlock();
        std::optional<News> answer;
        try {
            locate(server_, stop_);
            answer = news(server_);
        } catch (const std::exception&) {
            if (!server_.host.empty()) server_.ip = 0;  // it may have moved
        }
        guard.lock();
        answered_ = Clock::now();
        if (answer) news_ = std::move(answer), retry = {};
        else retry = std::min(std::max<std::chrono::milliseconds>(retry * 2, std::min<std::chrono::milliseconds>(kFirstRetry, every_)), every_);
    }
}

}  // namespace rerun::online::spy

#include "online/spy/desk.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <stdexcept>
#include <utility>

#include "data/avatars.h"
#include "online/spy/config.h"

namespace rerun::online::spy {
namespace {

constexpr uint8_t kPlaying = 13, kPlayer = 15, kFriends = 16, kPrivacy = 17, kAvatar = 18;
constexpr size_t kCardFields = 11, kPage = 16, kMostFriends = 512;
constexpr uint8_t kWrongKey = 2;
constexpr std::array<const char*, 3> kPrivacies{"friends", "everybody", "nobody"};

void require(bool ok) {
    if (!ok) throw std::runtime_error("Invalid WarriorSpy account reply");
}

int64_t number(std::string_view text) {
    int64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    require(error == std::errc{} && end == text.data() + text.size() && value >= 0);
    return value;
}

// Words of the server and of other players' games end up beside our own texts
bool word(std::string_view text) {
    return text.size() <= 32 && std::ranges::all_of(text, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    });
}

Card cardOf(const std::vector<std::string>& fields, size_t at) {
    require(at + kCardFields <= fields.size());
    const auto field = [&](size_t i) -> const std::string& { return fields[at + i]; };
    Card out;
    out.id = number(field(0));
    out.name = field(1);
    require(out.id > 0 && !out.name.empty() && out.name.size() <= 30);
    out.state = stateOf(field(2));
    if (out.state == Card::State::Hidden) return out;
    if (word(field(3))) out.title = field(3);
    if (field(4).size() <= 64) out.game = field(4);
    if (match::eventNamed(field(5))) out.mode = field(5);
    if (word(field(6))) out.place = field(6);
    out.since = number(field(7)), out.played = number(field(8)), out.last = number(field(9));
    out.achievements = static_cast<uint32_t>(std::min<int64_t>(number(field(10)), 1000));
    return out;
}

}  // namespace

Card::State stateOf(std::string_view word) {
    constexpr std::array<std::string_view, 5> states{"offline", "menus", "lobby", "match", "hidden"};
    const auto it = std::ranges::find(states, word);
    return it == states.end() ? Card::State::Menus : static_cast<Card::State>(it - states.begin());
}

uint8_t report(const Server& server, std::string_view device, const Doing& doing, std::chrono::seconds& next) {
    const std::string state(1, static_cast<char>('0' + static_cast<int>(doing.state)));
    const auto [status, reply] = request(server, kPlaying, {{}, device, state, doing.mode, doing.place});
    if (!status && !reply.empty()) next = std::chrono::seconds(std::clamp<int64_t>(number(reply[0]), 10, 120));
    return status;
}

uint8_t card(const Server& server, std::string_view device, Card& own) {
    const auto [status, reply] = request(server, kPlayer, {{}, device, {}});
    if (!status) own = cardOf(reply, 0);
    return status;
}

uint8_t friends(const Server& server, std::string_view device, std::vector<Card>& out) {
    out.clear();
    for (size_t from = 0, count = 1; from < count; from += kPage) {
        const auto [status, reply] = request(server, kFriends, {{}, device, std::to_string(from)});
        if (status) return status;
        require(!reply.empty());
        count = static_cast<size_t>(std::min<int64_t>(number(reply[0]), kMostFriends));
        // Somebody may have gone since the page before
        for (size_t at = 1; at + kCardFields <= reply.size(); at += kCardFields) out.push_back(cardOf(reply, at));
        if (reply.size() < 1 + kCardFields) break;
    }
    return 0;
}

uint8_t privacy(const Server& server, std::string_view device, std::optional<Privacy> choice, Privacy& now) {
    std::vector<std::string_view> fields{{}, device};
    if (choice) fields.push_back(kPrivacies[static_cast<size_t>(*choice)]);
    const auto [status, reply] = request(server, kPrivacy, fields);
    if (status) return status;
    require(!reply.empty());
    const auto found = std::ranges::find(kPrivacies, reply[0], [](const char* text) { return std::string_view(text); });
    require(found != kPrivacies.end());
    now = static_cast<Privacy>(found - kPrivacies.begin());
    return 0;
}

uint8_t avatar(const Server& server, std::string_view device, std::optional<uint8_t> choice, uint8_t& now) {
    std::vector<std::string_view> fields{{}, device};
    const std::string text = choice ? std::to_string(*choice) : "";
    if (choice) fields.push_back(text);
    const auto [status, reply] = request(server, kAvatar, fields);
    if (status) return status;
    require(!reply.empty());
    now = avatars::valid(number(reply[0]));
    return 0;
}

Desk::Desk(Server server, std::chrono::milliseconds apart) : server_(std::move(server)), apart_(apart), thread_([this] { run(); }) {}

Desk::~Desk() {
    stop();
    thread_.join();
}

void Desk::stop() {
    {
        std::lock_guard guard(lock_);
        stop_ = true;
    }
    wake_.notify_one();
}

void Desk::wait(Clock::time_point until) {
    std::unique_lock guard(lock_);
    done_.wait_until(guard, until, [&] { return ended_; });
}

Server& Desk::server() {
    locate(server_, stop_);
    return server_;
}

// Its name is asked for again: it may have moved
void Desk::unreached() {
    if (!server_.host.empty()) server_.ip = 0;
}

std::optional<uint32_t> Desk::open(std::string device) {
    std::lock_guard guard(lock_);
    if (device_ == device || stop_) return {};
    device_ = std::move(device);
    told_ = {Doing::State::Stopped, {}, {}};
    next_ = last_ = {};
    errands_.clear();
    wake_.notify_one();
    return ++signIn_;
}

void Desk::close() {
    std::unique_lock guard(lock_);
    if (device_.empty()) return;
    closing_ = true;
    wake_.notify_one();
    done_.wait(guard, [&] { return !closing_; });
}

bool Desk::isOpen() const {
    std::lock_guard guard(lock_);
    return !device_.empty();
}

void Desk::doing(Doing now) {
    std::lock_guard guard(lock_);
    if (now_ == now) return;
    now_ = std::move(now);
    wake_.notify_one();
}

bool Desk::ask(uint32_t signIn, Errand errand) {
    std::lock_guard guard(lock_);
    if (device_.empty() || signIn != signIn_ || errands_.size() >= 32) return false;
    errands_.push_back(std::move(errand));
    wake_.notify_one();
    return true;
}

bool Desk::tell(std::unique_lock<std::mutex>& guard, const Doing& doing) {
    const std::string device = device_;
    guard.unlock();
    std::chrono::seconds next{60};
    std::optional<uint8_t> status;
    try {
        status = report(server(), device, doing, next);
    } catch (const std::exception&) {
        // No server, or no network. The profile keeps everything, and the next minute asks again.
        unreached();
    }
    guard.lock();
    if (device_ != device) return true;
    const bool heard = status != kLimited;
    reached_ = status == 0 || !heard;
    if (heard) told_ = doing;
    last_ = Clock::now();
    next_ = heard ? last_ + next : last_ + apart_;
    if (status == kWrongKey) device_.clear(), errands_.clear();
    return heard;
}

void Desk::run() {
    std::unique_lock guard(lock_);
    for (;;) {
        const auto due = [&] { return now_ == told_ ? next_ : std::min(next_, last_ + apart_); };
        while (!stop_ && !closing_ && (device_.empty() || (errands_.empty() && Clock::now() < due())))
            device_.empty() ? wake_.wait(guard) : static_cast<void>(wake_.wait_until(guard, due()));
        if (stop_ || closing_) {
            // Whoever could not be reached a moment ago notices the silence, too
            // Two requests a second are always allowed, so the second goodbye gets through
            if (!device_.empty() && reached_ && !tell(guard, {Doing::State::Stopped, {}, {}})) {
                guard.unlock();
                std::this_thread::sleep_for(std::chrono::milliseconds(600));
                guard.lock();
                tell(guard, {Doing::State::Stopped, {}, {}});
            }
            device_.clear();
            errands_.clear();
            reached_ = closing_ = false;
            ended_ = stop_;
            done_.notify_all();
            if (stop_) return;
            continue;
        }
        if (Clock::now() >= due()) {
            tell(guard, Doing(now_));
            continue;
        }
        const Errand errand = std::move(errands_.front());
        errands_.pop_front();
        const std::string device = device_;
        guard.unlock();
        std::optional<uint8_t> status;
        try {
            status = errand(server(), device);
        } catch (const std::exception&) {
            unreached();
        }
        guard.lock();
        if (status == kWrongKey && device_ == device) device_.clear(), errands_.clear();
    }
}

}  // namespace rerun::online::spy

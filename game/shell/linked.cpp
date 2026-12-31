#include "shell/linked.h"

#include <chrono>
#include <utility>

#include "sim_rate.h"

namespace rerun::shell {
namespace {

constexpr long kBetween = 5 * kStepsPerSecond, kAfterFailure = 60 * kStepsPerSecond;
}  // namespace

int64_t Linked::today() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

Profile* Linked::seat() {
    for (size_t p = 0; p < kSeats; p++)
        if (c.state.stored[p] && c.state.profiles[p].name == name_) return &c.state.profiles[p];
    return nullptr;
}

Profile* Linked::profile() {
    if (name_.empty()) return nullptr;
    Profile* there = seat();
    if (!there && std::exchange(atSeat_, false)) c.storage.load(name_, own_);
    atSeat_ = there != nullptr;
    return there ? there : &own_;
}

void Linked::keep() {
    if (!std::exchange(dirty_, false)) return;
    Profile* p = profile();
    if (!p) return;
    if (!c.storage.save(*p)) d.issue = "spy_sync";
    c.books.keep();
    // The same player at two pads
    for (size_t i = 0; i < kSeats; i++) {
        Profile& other = c.state.profiles[i];
        if (!c.state.stored[i] || other.name != name_ || &other == p) continue;
        other.record = p->record, other.avatar = p->avatar, other.driver = p->driver;
        other.account = p->account, other.accountAvatar = p->accountAvatar;
    }
}

void Linked::find(const std::string& account, bool make) {
    keep();
    name_.clear();
    account_ = account;
    told_.reset(), sent_.reset();
    waits_ = atSeat_ = false;
    again_ = pictureAgain_ = 0;
    const auto all = c.storage.list();
    const auto pick = [&](auto&& fits) {
        for (const auto& entry : all)
            if (name_.empty() && fits(entry)) name_ = entry.name;
    };
    if (!d.profile.empty()) pick([&](const auto& entry) { return entry.name == d.profile; });
    pick([&](const auto& entry) { return entry.account == account; });
    pick([&](const auto& entry) { return entry.name == account && entry.account.empty(); });
    missing_ = name_.empty();
    if (missing_) {
        if (!make) return;
        // Never in place of a profile that cannot be read, or that goes with another account
        if (c.storage.has(account)) {
            d.issue = "spy_sync";
            return;
        }
        own_ = {};
        own_.name = name_ = account;
        missing_ = false;
        dirty_ = true;
    } else if (!c.storage.load(name_, own_)) {
        name_.clear();
        missing_ = true;
        return;
    }
    Profile& p = *profile();
    if (p.account == account) return;
    p.account = account, p.accountAvatar = 0;
    dirty_ = true;
    for (const auto& entry : all) {  // one profile goes with an account
        Profile other;
        if (entry.name == name_ || entry.account != account || !c.storage.load(entry.name, other)) continue;
        other.account.clear(), other.accountAvatar = 0;
        c.storage.save(other);
        for (size_t i = 0; i < kSeats; i++)
            if (c.state.stored[i] && c.state.profiles[i].name == entry.name) c.state.profiles[i].account.clear(), c.state.profiles[i].accountAvatar = 0;
    }
}

void Linked::receive() {
    Profile& p = *profile();
    if (d.received) {
        const auto incoming = std::move(*d.received);
        d.received.reset();
        const bool still = sent_ && p.record == sent_->record && c.books.of(name_) == sent_->book;
        p.record = together({&p.record, &incoming.record});
        c.books.merge(name_, incoming.book, today());
        dirty_ = true;
        waits_ = false;
        if (still) told_ = Directory::Progress{p.record, c.books.of(name_)};
        else told_.reset();
    } else if (waits_ && !d.syncing) {  // it did not arrive
        waits_ = false;
        again_ = c.steps + kAfterFailure;
    }
}

void Linked::picture() {
    Profile& p = *profile();
    if (!d.avatar) return;
    if (*d.avatar == p.avatar) {
        if (p.accountAvatar != p.avatar) p.accountAvatar = p.avatar, dirty_ = true;
    } else if (p.avatar != p.accountAvatar && (p.accountAvatar || *d.avatar == avatars::kUsual)) {
        // Chosen here since the two were the same. An account that has none yet begins with the profile's
        if (std::exchange(chosen_, p.avatar) != p.avatar) pictureAgain_ = c.steps + kStepsPerSecond;  // somebody turns through them
        if (!d.setAvatar || c.steps < pictureAgain_) return;
        pictureAgain_ = c.steps + kBetween;
        d.setAvatar(p.avatar);
    } else p.avatar = p.accountAvatar = *d.avatar, dirty_ = true;
}

void Linked::send() {
    if (d.syncing || waits_ || c.steps < again_) return;
    const Profile& p = *profile();
    const Book& book = c.books.of(name_);
    if (told_ && told_->record == p.record && told_->book == book) return;
    sent_ = Directory::Progress{p.record, book};
    waits_ = true;
    again_ = c.steps + kBetween;
    d.sync(*sent_);
}

void Linked::step(bool make) {
    const std::string& account = d.account.empty() ? d.user : d.account;
    if (!d.signedIn || !d.sync || c.state.allOpen || account.empty()) {
        keep();
        name_.clear(), account_.clear();
        return;
    }
    if (account != account_ || (missing_ && make)) find(account, make);
    if (name_.empty()) {
        if (make) missing_ = false;  // said once
        return;
    }
    receive();
    picture();
    keep();
    send();
}

}  // namespace rerun::shell

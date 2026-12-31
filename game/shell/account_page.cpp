#include "shell/account_page.h"

#include <algorithm>

#include "shell/news.h"

namespace rerun::shell {
namespace {

constexpr float kChoices = 282, kButtons = 317, kTop = 100;

void take(ListPage& page, const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before) {
    for (size_t p = 0; p < kSeats; p++) {
        const Hands& now = hands[p];
        const auto fresh = [&](bool Hands::*key) { return now.*key && !(before[p].*key); };
        if (now.tap) {
            if (now.y >= 400 && now.y <= 464 && now.x >= 40 && now.x < 182) page.press(p, false);
            else page.tap(now.x, now.y);
        }
        if (fresh(&Hands::up)) page.move(p, 1, true);
        if (fresh(&Hands::down)) page.move(p, -1, true);
        if (fresh(&Hands::left)) page.move(p, 1, false);
        if (fresh(&Hands::right)) page.move(p, -1, false);
        if (fresh(&Hands::accept)) page.press(p, true);
        if (fresh(&Hands::back)) page.press(p, false);
    }
    page.step();
}

// What has gone wrong, in white at the foot of the board; where the rest has to end
float drawIssue(Canvas& canvas, const Texts& texts, const Directory& directory, float bottom) {
    if (directory.issue.empty()) return bottom;
    constexpr float kScale = 0.8125f;
    const std::string words = problem(texts, directory);
    const float high = std::min(canvas.textSize(canvas.wrapped(words, kBoardRight - kBoardLeft, kScale), kScale)[1], 96.0f);
    boardWords(canvas, words, bottom - high, bottom, kScale, colour::kWhite);
    return bottom - high - 6;
}

}  // namespace

// ---- SignInPage

SignInPage::SignInPage(Context& context, Directory& directory) : ListPage(context, "WarriorSpy"), d_(directory), profiles_(context.storage.list()) {
    const Texts& t = c.texts;
    const auto help = [&](const char* key) { items.back()->help = [&t, key] { return t[key]; }; };
    add<Button>(t["spy_in"], kButtons, kTop, [this] { ask_ = Ask::SignIn; }), help("help_spy_in");
    add<Button>(t["spy_create"], kButtons, kTop, [this] { ask_ = Ask::Create; }), help("help_spy_create");
    add<Choice>(t["spy_stay"], kChoices, kTop, [this](int yes) { stays_ = yes != 0; }).fill({{t["yes"], 1}, {t["no"], 0}}, 0), help("help_spy_stay");
    if (!profiles_.empty()) {
        Choice& profile = add<Choice>(t["spy_profile"], kChoices, kTop, [this](int at) { d_.profile = at ? profiles_[static_cast<size_t>(at - 1)].name : std::string(); });
        std::vector<Choice::Option> options{{t["spy_name"], 0}};
        int now = 0;
        for (size_t i = 0; i < profiles_.size(); i++) {
            options.push_back({profiles_[i].name, static_cast<int>(i + 1), pictureOf(c, profiles_[i])});
            if (profiles_[i].name == d_.profile) now = static_cast<int>(i + 1);
        }
        profile.fill(std::move(options), now), help("help_spy_profile");
    }
    add<Button>(t["discord_join"], kButtons, kTop, [this] { ask_ = Ask::Discord; }), help("discord_talk");
    if (d_.guestAllowed) add<Button>(t["spy_guest"], kButtons, kTop, [this] { ask_ = Ask::Guest; }), help("help_spy_guest");
    stack(kTop);
    select(0);
}

void SignInPage::onPress(size_t player, bool accept) {
    if (!accept) {
        ask_ = Ask::Leave;
        return c.sounds.play("interfacepageturn");
    }
    if (d_.busy) return c.sounds.play("interfaceerr");
    Item& item = *items[static_cast<size_t>(selected())];
    if (auto* choice = dynamic_cast<Choice*>(&item)) choice->next(player);
    else item.press(player);
}

SignInPage::Ask SignInPage::step(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before) {
    ask_ = Ask::None;
    for (const auto& item : items) item->dim = d_.busy, item->fixed = d_.busy;
    take(*this, hands, before);
    return ask_;
}

void SignInPage::drawBoard(Canvas& canvas, double) const {
    if (d_.busy) {
        boardWords(canvas, c.texts["online_connecting"], kBoardTop, kBoardBottom, 1);
        return;
    }
    const float bottom = drawIssue(canvas, c.texts, d_, kBoardBottom);
    boardWords(canvas, help(), kBoardTop, bottom, 1);
}

// ---- OwnPage

OwnPage::OwnPage(Context& context, Directory& directory, std::function<Profile*()> profile) : ListPage(context, context.texts["own_page"]), d_(directory), profile_(std::move(profile)) {
    const Texts& t = c.texts;
    avatar_ = &add<Choice>("", kChoices, kTop, [this](int picture) {
        if (Profile* mine = profile_()) mine->avatar = static_cast<uint8_t>(picture), ask_ = Ask::Changed;
    });
    std::vector<Choice::Option> pictures;
    for (size_t i = 1; i <= avatars::kAll.size(); i++) pictures.push_back({d_.user, static_cast<int>(i), avatarPicture(c.lists, static_cast<int64_t>(i))});
    avatar_->fill(std::move(pictures), avatars::kUsual);
    avatar_->help = [&t] { return t["help_avatar"]; };
    privacy_ = &add<Choice>(t["own_sees"], kChoices, kTop, [this](int whom) {
        if (d_.setPrivacy) d_.setPrivacy(static_cast<online::spy::Privacy>(whom));
    });
    privacy_->fill({{t["own_friends"], 0}, {t["own_everybody"], 1}, {t["own_nobody"], 2}}, 0);
    privacy_->help = [&t] { return t["help_own_sees"]; };
    add<Button>(t["discord_join"], kButtons, kTop, [this] { ask_ = Ask::Discord; }).help = [&t] { return t["discord_talk"]; };
    add<Button>(t["spy_out"], kButtons, kTop, [this] { ask_ = Ask::SignOut; }).help = [&t] { return t["help_spy_out"]; };
    girder.arrows = false, girder.framed = girder.face = true;
    show();
    select(avatar_->shown ? 0 : 2);
}

void OwnPage::show() {
    const Profile* mine = profile_();
    avatar_->shown = mine != nullptr;
    if (mine) avatar_->set(avatars::valid(mine->avatar));
    privacy_->shown = mine || d_.privacy, privacy_->fixed = !d_.privacy || !d_.setPrivacy, privacy_->dim = !d_.privacy;
    if (d_.privacy) privacy_->set(static_cast<int>(*d_.privacy));
    girder.icon = avatarPicture(c.lists, mine ? mine->avatar : avatars::kUsual);
    stack(kTop);
}

void OwnPage::onPress(size_t player, bool accept) {
    if (!accept) {
        ask_ = Ask::Leave;
        return c.sounds.play("interfacepageturn");
    }
    if (d_.busy) return c.sounds.play("interfaceerr");
    Item& item = *items[static_cast<size_t>(selected())];
    if (auto* choice = dynamic_cast<Choice*>(&item)) choice->next(player);
    else item.press(player);
}

OwnPage::Ask OwnPage::step(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before) {
    ask_ = Ask::None;
    show();
    take(*this, hands, before);
    show();
    return ask_;
}

void OwnPage::drawBoard(Canvas& canvas, double) const {
    constexpr float kPicture = 84, kEach = 20, kMiddle = (kBoardLeft + kBoardRight) / 2;
    const Texts& t = c.texts;
    const Profile* mine = profile_();
    float top = kBoardTop, bottom = kBoardBottom;
    std::vector<std::string> lines;
    if (mine) {
        drawAvatar(canvas, c.lists, mine->avatar, kMiddle - kPicture / 2, top - 2, kPicture);
        top += kPicture + 6;
        const auto& all = achievements();
        const auto& book = c.books.of(mine->name);
        const auto got = std::ranges::count_if(all, [&](const auto& a) { return book.has(a); });
        lines.push_back(t["achievements"] + ": " + std::to_string(got) + "/" + std::to_string(all.size()));
    }
    if (d_.own) {
        const auto minutes = d_.own->played / 60;
        lines.push_back(Texts::fill(t["own_played"], {std::to_string(minutes / 60), std::to_string(minutes % 60)}));
    }
    if (!lines.empty()) bottom -= kEach * static_cast<float>(lines.size()), boardLines(canvas, lines, bottom - 3, kEach), bottom -= 11;
    bottom = drawIssue(canvas, t, d_, bottom);
    if (d_.issue.empty()) boardWords(canvas, help(), top, bottom, 1);
}

}  // namespace rerun::shell

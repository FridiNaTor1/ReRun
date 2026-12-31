#include "shell/party_page.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "shell/items.h"
#include "shell/rooms.h"
#include "view/event_texts.h"

namespace rerun::shell {
namespace {

using online::spy::Friend;
using online::spy::Mate;
using online::spy::Wish;

constexpr float kTop = 100, kPitch = 44, kLeft = 290, kWide = 296, kFace = 30;  // the plates of the friends
constexpr int kLines = 8;
constexpr float kPanels = 50, kPanelsTop = 138, kPanelsWide = 228, kPanelsHigh = kPanelsWide * 196 / 264, kUnder = 320;  // the party on the board, and the words below it
constexpr float kChoices = 317, kChoicesTop = 144;
constexpr float kKeysLeft = 190, kKeysTop = 146;
constexpr float kFoot = 410, kAddLeft = 171, kAddRight = 288;
constexpr double kInvites = 10, kNote = 6, kMoves = 0.25;  // seconds of a sign

int wrap(int now, int by, int count) { return count ? ((now + by) % count + count) % count : 0; }

void note(Canvas& canvas, std::string_view text, float left, float y, float width, float size = 0.75f) {
    canvas.text(text, colour::kWhite, left + width / 2, y - size * 6, {.scale = size, .centred = true, .shadow = true, .small = true, .maxWidth = width});
}

void plate(Canvas& canvas, float left, float top, float right, float bottom, bool chosen) {
    canvas.area(left, top, right, bottom, chosen ? colour::kGreen : colour::kPanel);
    canvas.area(left + 2, top + 2, right - 2, bottom - 2, colour::kDarkGreen);
}

}  // namespace

std::string partyNote(const Texts& texts, const online::spy::Company& company) {
    return company.note.empty() ? std::string() : Texts::fill(texts[company.note], {company.about});
}

PartyPage::PartyPage(Context& context, Directory& directory, const std::array<Hands, kSeats>& held)
    : c(context), d(directory), last_(held), keyboard_(context), opened_(context.now()), notes_(directory.company.notes) {
    const auto& company = d.company;
    if (!company.friends.empty()) friend_ = company.friends.front().id;  // whoever invites stands first
    else if (company.parties) side_ = Side::Party;
    if (!company.mates.empty()) mate_ = company.mates.front().name;
}

// Without parties on the server there are only the friends
bool PartyPage::shown(Side side) const { return side == Side::Friends || d.company.parties; }

int PartyPage::columns() const { return count(Side::Party) <= 4 ? 2 : count(Side::Party) <= 9 ? 3 : 4; }

Box PartyPage::panel(size_t mate) const {
    const auto many = static_cast<size_t>(columns());
    const float w = kPanelsWide / static_cast<float>(many), h = kPanelsHigh / static_cast<float>(many);
    return {kPanels + w * static_cast<float>(mate % many), kPanelsTop + h * static_cast<float>(mate / many), w, h};
}

size_t PartyPage::count(Side side) const { return side == Side::Party ? d.company.mates.size() : d.company.friends.size(); }

size_t PartyPage::place(Side side) const {
    const auto& company = d.company;
    return side == Side::Party ? static_cast<size_t>(std::ranges::find(company.mates, mate_, &Mate::name) - company.mates.begin())
                               : static_cast<size_t>(std::ranges::find(company.friends, friend_, &Friend::id) - company.friends.begin());
}

size_t PartyPage::line(Side side) const {
    const size_t at = place(side);
    return at < count(side) ? at : 0;
}

void PartyPage::choose(Side side, int at) {
    side_ = side;
    if (at < 0 || static_cast<size_t>(at) >= count(side)) return;
    if (side == Side::Party) mate_ = d.company.mates[static_cast<size_t>(at)].name;
    else friend_ = d.company.friends[static_cast<size_t>(at)].id;
}

std::vector<PartyPage::Action> PartyPage::actions() const {
    using Kind = Wish::Kind;
    const auto& company = d.company;
    std::vector<Action> out;
    if (!company.account) return out;
    if (!count(side_)) return {{"party_add", {}, true}};
    if (side_ == Side::Party) {
        const Mate& m = company.mates[line(side_)];
        if (m.name == company.self) {
            if (company.together) out.push_back({"party_follow", {Kind::Follow}});
            out.push_back({"party_leave", {Kind::Leave}});
            return out;
        }
        const auto known = std::ranges::find(company.friends, m.name, &Friend::name);
        if (known == company.friends.end()) out.push_back({"party_befriend", {Kind::Add, 0, m.name}});
        else if (known->bond == Friend::Bond::Asks) out.push_back({"party_accept", {Kind::Accept, known->id}});
        if (company.leading()) out.push_back({"party_remove", {Kind::Remove, 0, m.name}, false, true});
        return out;
    }
    const Friend& f = company.friends[line(side_)];
    switch (f.bond) {
        case Friend::Bond::Asks: return {{"party_accept", {Kind::Accept, f.id}}, {"party_decline", {Kind::Reject, f.id}}, {"party_block", {Kind::Block, f.id}, false, true}};
        case Friend::Bond::Asked: return {{"party_withdraw", {Kind::Unfriend, f.id}}};
        case Friend::Bond::Friend: break;
    }
    if (f.invites) out = {{"party_join", {Kind::Join, f.id}}, {"party_decline", {Kind::Decline, f.id}}};
    if (lobby(f)) out.push_back({"online_join", {Kind::Join, f.id, f.name}, false, false, true});
    if (f.invited) out.push_back({"party_uninvite", {Kind::Uninvite, f.id}});
    else if (company.parties && f.doing != Friend::Doing::Offline && !company.mate(f.name) && company.mates.size() < online::spy::kPartyPlaces)
        out.push_back({"party_invite", {Kind::Invite, f.id}});
    out.push_back({"party_unfriend", {Kind::Unfriend, f.id}, false, true});
    out.push_back({"party_block", {Kind::Block, f.id}, false, true});
    return out;
}

// The party stands in rows, and beside its last column are the friends
void PartyPage::turn(int x, int y) {
    const int at = static_cast<int>(line(side_)), all = static_cast<int>(count(side_)), wide = columns();
    if (side_ == Side::Friends) {
        if (x < 0 && shown(Side::Party)) {  // to the panel at the edge, in the first row if that has been left
            side_ = Side::Party;
        } else if (y && all) choose(side_, wrap(at, y, all));
        return;
    }
    if (x > 0 && (at % wide == wide - 1 || at + 1 >= all)) side_ = Side::Friends;
    else if (x && at + x >= 0 && (x > 0 || at % wide)) choose(side_, at + x);
    else if (y && all > wide) {
        const int rows = (all + wide - 1) / wide, row = wrap(at / wide, y, rows);
        choose(side_, std::min(row * wide + at % wide, all - 1));
    }
}

void PartyPage::open() {
    const auto all = actions();
    if (all.empty()) return c.sounds.play("interfaceerr");
    if (all.front().types) return act(all.front());
    choose(side_, static_cast<int>(line(side_)));
    menu_ = true, action_ = 0, sure_.reset();
}

void PartyPage::act(const Action& action) {
    menu_ = false;
    if (action.types) keyboard_.open(Keyboard::Field::Name), typing_ = true;
    else if (action.visits) {
        const auto f = std::ranges::find(d.company.friends, action.wish.id, &Friend::id);
        const auto* there = f == d.company.friends.end() ? nullptr : lobby(*f);
        if (!there || d.busy) return c.sounds.play("interfaceerr");
        d.join(*there, {});
        d.called = true;  // the lobby opens in place of this page
    } else if (d.wish) d.wish(action.wish);
}

const std::string& PartyPage::chosen() const {
    return side_ == Side::Party ? d.company.mates[line(side_)].name : d.company.friends[line(side_)].name;
}

std::vector<std::string> PartyPage::menu() const {
    if (sure_) return {c.texts["no"], c.texts["yes"]};
    std::vector<std::string> out;
    for (const Action& action : actions()) out.push_back(c.texts[action.word]);
    return out;
}

void PartyPage::press(int line) {
    if (sure_) {
        if (line) act(*sure_);
        else menu_ = false;
        return;
    }
    const Action action = actions()[static_cast<size_t>(line)];
    if (!action.asks) return act(action);
    sure_ = action, action_ = 0;
    sure_->wish.name = chosen();
}

void PartyPage::submit() {
    if (d.wish) d.wish({Wish::Kind::Add, 0, keyboard_.name});
    typing_ = false;
}

bool PartyPage::typeEvent(const SDL_Event& event) {
    if (!typing_) return false;
    const auto action = keyboard_.event(event);
    if (action == Keyboard::Edit::Submit) submit();
    return action != Keyboard::Edit::Ignore;
}

bool PartyPage::step(const std::array<Hands, kSeats>& hands) {
    girder_.step(c.sounds, c.now() - opened_);
    if (d.lookUp) d.lookUp();
    if (std::exchange(notes_, d.company.notes) != d.company.notes) noted_ = c.now();
    if (!shown(side_)) side_ = Side::Friends, menu_ = false;  // the connection may have ended
    const auto before = std::exchange(last_, hands);
    if (menu_ && place(side_) == count(side_)) return menu_ = false;  // whom it is about has gone: what is pressed now is for nobody else
    for (size_t i = 0; i < hands.size(); i++) {
        const Hands& h = hands[i];
        const auto fresh = [&](bool Hands::*key) { return h.*key && !(before[i].*key); };
        int x = int(fresh(&Hands::right)) - int(fresh(&Hands::left)), y = int(fresh(&Hands::down)) - int(fresh(&Hands::up));
        bool accept = fresh(&Hands::accept), back = fresh(&Hands::back), again = fresh(&Hands::again);
        const bool friends = fresh(&Hands::friends);
        if (typing_) {
            const auto act = keyboard_.step(h, before[i], kKeysLeft, kKeysTop);
            if (act == Keyboard::Act::Leave) typing_ = false;
            else if (act == Keyboard::Act::Done) submit();
            continue;
        }
        if (h.tap) {
            const size_t open = menu_ ? menu().size() : 0;
            if (h.y >= 400 && h.y <= 464 && h.x < kLeft) {
                if (h.x < kAddLeft && !touched_) back = true;
                else if (!menu_) again = true;
            } else if (menu_) {
                const float at = (h.y - kChoicesTop - 10) / kPitch;
                if (h.x < kChoices || at < 0 || at >= static_cast<float>(open)) back = true;
                else action_ = static_cast<int>(at), accept = true;
            } else if (h.x < kLeft) {
                size_t mate = 0;
                const auto in = [&](const Box& box) { return h.x >= box.x && h.x < box.x + box.w && h.y >= box.y && h.y < box.y + box.h; };
                while (mate < count(Side::Party) && !in(panel(mate))) mate++;
                if (mate == count(Side::Party)) continue;
                choose(Side::Party, static_cast<int>(mate)), accept = true;
            } else {
                const float at = (h.y - kTop - 10) / kPitch;
                const int all = static_cast<int>(count(Side::Friends)), row = first_ + static_cast<int>(at);
                if (at < 0 || at >= kLines || row >= std::max(all, 1)) continue;
                if (h.x > kLeft + kWide + 20) {
                    if (row == first_ && first_) y = -1;
                    else if (row == first_ + kLines - 1 && row + 1 < all) y = 1;
                    side_ = Side::Friends;
                } else choose(Side::Friends, row), accept = true;
            }
        }
        if (menu_) {
            const int all = static_cast<int>(menu().size());
            if (back || !all) menu_ = false;
            else if (accept) press(std::min(action_, all - 1));
            else if (y) action_ = wrap(action_, y, all), c.sounds.play("interfacescroll");
            continue;
        }
        if (back || friends) return true;
        if (again && d.company.account) act({"party_add", {}, true});
        else if (accept) open();
        else if (x || y) turn(x, y);
        if (x || y) c.sounds.play("interfacescroll");
    }
    // The chosen friend and one more on the side that somebody goes to stay in sight
    const int at = static_cast<int>(line(Side::Friends)), all = static_cast<int>(count(Side::Friends));
    first_ = std::clamp(first_, std::min(at + 2, all) - kLines, std::max(at - 1, 0));
    first_ = std::clamp(first_, 0, std::max(all - kLines, 0));
    return false;
}

const online::spy::Card* PartyPage::card(const Friend& f) const {
    const auto it = d.cards.find(f.id);
    return it == d.cards.end() ? nullptr : &it->second;
}

// The host's name in the list is whatever the host's program has sent. So the server has to say as well that the friend is in a lobby, and
// the friend's own report that the same is played there. Whoever goes there all the same is stopped by Client::enter: the chat's names are the server's
const online::spy::Listing* PartyPage::lobby(const Friend& f) const {
    using Is = online::spy::Card::State;
    if (d.connected || !d.join || (f.doing != Friend::Doing::Lobby && f.doing != Friend::Doing::Match)) return nullptr;
    const auto* its = card(f);
    const bool told = its && its->here() && (its->state == Is::Lobby || its->state == Is::Match) && !its->mode.empty() && !its->place.empty();
    if (!told && !(its && its->state == Is::Hidden)) return nullptr;  // the report comes some seconds later
    const auto it = std::ranges::find_if(d.games, [&](const auto& g) {
        return g.host == f.name && (!told || (g.mode == its->mode && online::lobby::sameArena(g.arena, its->place)));
    });
    return it == d.games.end() || it->password || !unsuited(c, d, *it).empty() ? nullptr : &*it;
}

// The chat says at once where a friend is, the card some seconds later what is played there
std::string PartyPage::plays(const Friend& f) const {
    using Is = online::spy::Card::State;
    const auto* its = card(f);
    if (!its || f.bond != Friend::Bond::Friend) return {};
    if (!its->here()) return its->state == Is::Offline || its->state == Is::Hidden ? std::string() : its->game;
    if (f.doing == Friend::Doing::Offline || (its->state != Is::Match && its->state != Is::Lobby)) return {};
    std::string out;
    if (const auto event = match::eventNamed(its->mode)) out = view::eventName(c.texts, *event);
    if (!its->place.empty()) out += (out.empty() ? "" : ", ") + arenaName(c.texts, c.lists, its->place);
    return out;
}

std::string PartyPage::status(const Friend& f) const {
    const auto& t = c.texts;
    if (f.bond == Friend::Bond::Asks) return t["party_asks"];
    if (f.bond == Friend::Bond::Asked) return t["party_waits"];
    if (f.invites) return t["party_invites_you"];
    if (d.company.mate(f.name)) return t["party_together"];
    if (f.invited) return t["party_invited"];
    if (f.declined) return t["party_declined"];
    const auto* its = card(f);
    if (f.doing == Friend::Doing::Offline && its && !its->here() && !plays(f).empty()) return its->game;  // another game
    if (f.doing == Friend::Doing::Match && its && its->state == online::spy::Card::State::Match)
        if (const auto event = match::eventNamed(its->mode)) return view::eventName(t, *event);
    switch (f.doing) {
        case Friend::Doing::Offline: return t["party_offline"];
        case Friend::Doing::Online: return t["party_online"];
        case Friend::Doing::Lobby: return t["party_lobby"];
        case Friend::Doing::Match: return t["party_match"];
        case Friend::Doing::Party: return t["party_elsewhere"];
    }
    return {};
}

std::string PartyPage::status(const Mate& m) const {
    const auto& t = c.texts;
    const bool leads = m.name == d.company.mates.front().name;
    switch (m.stand) {
        case Mate::Stand::Here: return leads ? t["party_leads"] : std::string();
        case Mate::Stand::Busy: return t["party_match"];
        case Mate::Stand::Stays: return t["party_stays"];
        case Mate::Stand::Cannot: return t["party_cannot"];
    }
    return {};
}

uint8_t PartyPage::face() const {
    if (!count(side_)) return d.avatar.value_or(avatars::kUsual);
    return side_ == Side::Party ? d.company.mates[line(side_)].avatar : d.company.friends[line(side_)].avatar;
}

std::vector<std::string> PartyPage::about() const {
    if (!count(side_)) return {};
    if (side_ == Side::Party) {
        const Mate& m = d.company.mates[line(side_)];
        return {m.name, status(m)};
    }
    const Friend& f = d.company.friends[line(side_)];
    const std::string game = plays(f), says = status(f);
    if (game.starts_with(says)) return {f.name, game};
    return {f.name, says, game};
}

// A small panel as in the lobby: the driver that somebody has as a picture, or whatever else it is
void PartyPage::drawParty(Canvas& canvas) const {
    const auto& mates = d.company.mates;
    canvas.area(48, 136, 280, kPanelsTop + kPanelsHigh + 2, 0xff393840);
    for (size_t i = 0; i < mates.size(); i++) {
        const Mate& m = mates[i];
        const Box all = panel(i), box{all.x + 1.5f, all.y + 1.5f, all.w - 3, all.h - 3};
        SeatCard card;
        card.name = m.name, card.host = !i, card.status = status(m), card.says = m.stand != Mate::Stand::Here;
        const int driver = avatars::of(m.avatar).driver;
        ListedCharacter face;
        if (driver >= 0 && static_cast<size_t>(driver) < c.lists.characters.size()) face = c.lists.characters[static_cast<size_t>(driver)];
        else face.head = avatarPicture(c.lists, m.avatar);
        face.shortName = i ? card.status : std::string();  // the leader has the crown; which driver it is says nothing about the next match
        card.driver = &face;
        SeatKind kind = kindOf(box, canvas.pixels(), canvas.touching);
        if (face.box.empty() && kind == SeatKind::Full) kind = SeatKind::Portrait;
        if (columns() > 2) kind = SeatKind::Icon;  // with room for the name
        drawSeat(canvas, c.lists, card, box, kind);
        if (card.says) canvas.area(box.x, box.y, box.x + box.w, box.y + box.h, 0x60000000);
        if (side_ != Side::Party || i != line(side_)) continue;
        for (const auto& [l, up, r, down] : {std::array{all.x, all.y, all.x + all.w, box.y + 1}, std::array{all.x, box.y + box.h - 1, all.x + all.w, all.y + all.h}, std::array{all.x, all.y, box.x + 1, all.y + all.h},
                                             std::array{box.x + box.w - 1, all.y, all.x + all.w, all.y + all.h}})
            canvas.area(l, up, r, down, colour::kGreen);
    }
}

void PartyPage::drawFriends(Canvas& canvas) const {
    const auto& all = d.company.friends;
    const auto light = static_cast<float>(0.75 + 0.25 * std::sin(c.now() * 6));
    const bool here = side_ == Side::Friends;
    if (all.empty()) {
        if (!d.company.account) return;
        Button add(c, c.texts["party_add"], kChoices, kTop);
        add.place(), add.selected = here;
        return add.draw(canvas, c.now());
    }
    for (int i = first_; i < std::min(static_cast<int>(all.size()), first_ + kLines); i++) {
        const Friend& f = all[static_cast<size_t>(i)];
        const bool chosen = here && i == static_cast<int>(line(side_)), there = f.doing != Friend::Doing::Offline;
        const bool wants = f.invites || f.bond == Friend::Bond::Asks;
        const float y = kTop + kPitch * static_cast<float>(i - first_), dx = chosen ? 4 : 0, dy = chosen ? 16 : 11;
        canvas.picture(chosen ? "eveset-longbutton-on" : "eveset-longbutton-off", kLeft, y, kLeft + kWide, y + 64);
        drawAvatar(canvas, c.lists, f.avatar, kLeft + 23 + dx, y + dy + 1, kFace, there ? colour::kWhite : colour::kDisabled);
        const Argb ink = chosen ? colour::kWhite : there ? colour::kGreen : colour::kDisabled;
        const float from = kLeft + 23 + kFace + 5 + dx, room = kLeft + kWide - 22 - from, part = room * 0.54f;
        canvas.text(f.name, ink, from, y + dy, {.scale = 0.75f, .small = true, .maxWidth = part - 8});
        canvas.text(status(f), wants && !chosen ? colour::kWhite : ink, from + part + (room - part) / 2, y + dy + 2, {.scale = 0.65f, .centred = true, .small = true, .maxWidth = room - part});
        if (chosen) canvas.button(Menu::Accept, kLeft + kWide + 16, y + 32, light * 16);
    }
    constexpr float kBeside = 627, kQuarter = 1.5707964f;
    const PictureLook look{.part = {0.21875f, 0.203125f, 0.765625f, 0.875f}, .turn = kQuarter};
    if (first_ > 0) canvas.turned("eveset-arrow-on", kBeside, kTop + 32, light * 13, light * 13, look);
    if (first_ + kLines < static_cast<int>(all.size())) canvas.turned("eveset-arrow-on", kBeside, kTop + (kLines - 1) * kPitch + 32, -light * 13, light * 13, look);
}

void PartyPage::drawMenu(Canvas& canvas) const {
    const auto all = menu();
    for (size_t i = 0; i < all.size(); i++) {
        Button one(c, all[i], kChoices, kChoicesTop + kPitch * static_cast<float>(i));
        one.place(), one.selected = static_cast<int>(i) == action_;
        one.draw(canvas, c.now());
    }
    constexpr float kLarge = 104, kMiddle = (kBoardLeft + kBoardRight) / 2;
    drawAvatar(canvas, c.lists, face(), kMiddle - kLarge / 2, kBoardTop, kLarge);
    std::string words;
    for (const auto& one : sure_ ? std::vector{c.texts[sure_->word] + ":", sure_->wish.name} : about())
        if (!one.empty()) words += (words.empty() ? "" : "\n") + one;
    boardWords(canvas, words, kBoardTop + kLarge + 8, kBoardBottom, 1, colour::kGreen, true);
}

void PartyPage::draw(Canvas& canvas) const {
    const auto& t = c.texts;
    const auto& company = d.company;
    touched_ = canvas.touching;
    canvas.wall();
    if (typing_) {
        girder_.draw(canvas, c.now() - opened_, t["party_add"]);
        drawHint(canvas, c.now(), 56, 414, 1, t["back"], Pad::B);
        if (canvas.touching) drawTouchBack(canvas, t);
        canvas.area(kKeysLeft - 15, kKeysTop - 16, kKeysLeft + 276, kKeysTop + keyboard_.height() + 16, colour::kPanel);
        canvas.area(kKeysLeft - 8, kKeysTop - 5, kKeysLeft + 269, kKeysTop + keyboard_.height() + 8, 0xffc0c0c0);
        keyboard_.draw(canvas, kKeysLeft, kKeysTop, t["spy_name"]);
        return keyboard_.drawFoot(canvas, t["party_befriend"]);
    }
    const bool menu = menu_ && count(side_) && !actions().empty();
    if (!menu) drawFriends(canvas);
    canvas.area(32, 120, 280, 380, colour::kPanel);
    canvas.area(48, 136, 280, 380, colour::kDarkGreen);
    if (menu) drawMenu(canvas);
    else {
        const std::string news = c.now() < noted_ + kNote ? partyNote(t, company) : std::string();
        if (company.mates.empty()) {
            const std::string& hint = t[d.lost ? "spy_lost" : !company.account ? "party_account" : company.parties && !(side_ == Side::Friends && company.friends.empty()) ? "party_none" : "party_no_friends"];
            boardWords(canvas, hint, kBoardTop, kUnder - 8, 1);
        } else drawParty(canvas);
        if (!news.empty()) boardWords(canvas, news, kUnder - 4, kBoardBottom, 0.8125f, colour::kWhite);
        else boardLines(canvas, about(), kUnder, 19);
        if (side_ == Side::Party && !company.mates.empty()) canvas.button(Menu::Accept, 262, 362, 11 + 3 * static_cast<float>(std::sin(c.now() * 6)));
        if (side_ == Side::Party && company.mates.empty())  // also without anybody one can be there
            for (const auto& [l, up, r, down] : {std::array{48.0f, 136.0f, 280.0f, 138.0f}, std::array{48.0f, 378.0f, 280.0f, 380.0f}, std::array{48.0f, 136.0f, 50.0f, 380.0f}, std::array{278.0f, 136.0f, 280.0f, 380.0f}})
                canvas.area(l, up, r, down, colour::kGreen);
    }
    Girder girder;
    girder.framed = girder.face = true, girder.icon = avatarPicture(c.lists, face());
    std::string title = t[company.parties ? "party" : "party_friends"];
    if (company.parties && !company.mates.empty()) title += "  " + std::to_string(company.mates.size()) + "/" + std::to_string(online::spy::kPartyPlaces);
    girder.draw(canvas, c.now() - opened_, title);
    if (!company.friends.empty()) {
        const auto now = std::ranges::count_if(company.friends, [](const Friend& f) { return f.doing != Friend::Doing::Offline; });
        note(canvas, t["party_online"], 492, 31, 132), note(canvas, std::to_string(now) + "/" + std::to_string(company.friends.size()), 492, 55, 132);
    }
    drawHint(canvas, c.now(), 60, kFoot, 1, t["back"], Pad::B);
    if (canvas.touching) drawTouchBack(canvas, t);
    if (menu || !company.account) return;
    if (canvas.touching) drawTouchPlate(canvas, t["party_add"], 40, kFoot, 150);
    else note(canvas, "{again} " + t["party_add"], kAddLeft, kFoot + 10, kAddRight - kAddLeft);
}

void PartySign::step(Context& context, const Directory& directory, bool read) {
    const auto& company = directory.company;
    const double now = context.now();
    const auto show = [&](std::string text, uint8_t avatar) {
        if (now >= until_) since_ = now;
        says_ = std::move(text), avatar_ = avatar, until_ = now + (avatar ? kInvites : kNote);
    };
    if (!std::exchange(began_, true)) notes_ = company.notes;
    if (company.notes != notes_) {
        notes_ = company.notes;
        if (company.notes && !read) show(partyNote(context.texts, company), 0);
    }
    const Friend* f = company.inviting();
    if (!f) {
        if (std::exchange(from_, 0) && avatar_) until_ = std::min(until_, now + kMoves);  // answered
    } else if (std::exchange(from_, f->id) != f->id) {
        if (!read) show(Texts::fill(context.texts["party_invites"], {f->name}), f->avatar);
        context.sounds.play("interfaceaccept");
    }
}

void PartySign::draw(Canvas& canvas, const Context& context, const Directory& directory, bool large) {
    left_ = right_ = 0;
    const auto& t = context.texts;
    const double now = context.now();
    if (now < until_) {
        const float out = static_cast<float>(std::clamp(std::min(now - since_, until_ - now) / kMoves, 0.0, 1.0));
        const std::string line = avatar_ ? says_ + "   {friends}" : says_;
        const float face = avatar_ ? 34.0f : 0.0f;
        const float wide = std::min(460.0f, canvas.textSize(line, 0.8f, true)[0] + face + 24);
        left_ = 320 - wide / 2, right_ = 320 + wide / 2, bottom_ = canvas.top() + 44 * out, top_ = bottom_ - 38;
        canvas.area(left_ - 3, top_ - 3, right_ + 3, bottom_ + 3, 0xff393840);
        plate(canvas, left_, top_, right_, bottom_, avatar_ != 0);
        if (avatar_) drawAvatar(canvas, context.lists, avatar_, left_ + 6, top_ + 4, 30);
        note(canvas, line, left_ + 8 + face, top_ + 8, wide - 16 - face, 0.8f);
        return;
    }
    const auto& company = directory.company;
    if (!large || !company.account) return;
    std::string line = "{friends}";
    if (company.inviting()) line += " " + t["party_invites_you"];
    else line += " " + (company.mates.empty() ? t["party_friends"] : t["party"] + " " + std::to_string(company.mates.size()));
    const float wide = canvas.textSize(line, 0.75f, true)[0] + 16;
    right_ = canvas.right() - 8, left_ = right_ - wide, top_ = canvas.top() + 8, bottom_ = top_ + 26;
    canvas.area(left_, top_, right_, bottom_, company.inviting() ? colour::kGreen : colour::kPanel);
    canvas.area(left_ + 1, top_ + 1, right_ - 1, bottom_ - 1, colour::kDarkGreen);
    note(canvas, line, left_ + 8, top_ + 3, wide - 16);
}

}  // namespace rerun::shell

#pragma once
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "online/service.h"
#include "online/spy/browser.h"
#include "online/spy/desk.h"
#include "online/spy/party.h"
#include "shell/achievements.h"
#include "shell/profile.h"

namespace rerun::shell {

// The network owner publishes snapshots here and handles blocking work away from the drawing thread.
// A successful host or join supplies the service on a later poll. No directory is needed for a private pair.
struct Directory {
    online::lobby::Settings defaults;
    std::vector<online::spy::Listing> games;
    std::function<void()> refresh, leave, resume, signOut;
    std::function<void(std::string, std::string, bool, bool)> signIn;
    std::string user, edition, issue, profile;
    std::string account;  // whose key this machine keeps, also before the browser is open and without a network
    std::string installed;  // the content of this machine, whatever its own rooms use
    struct Progress { Record record; Book book; };
    std::function<void(Progress)> sync;
    std::optional<Progress> received;
    bool syncing = false, signedIn = false;
    // Of the account (desk.h). Nothing here waits: what was asked for arrives with a later poll
    std::function<void(online::spy::Doing)> doing;
    std::function<void()> lookUp;  // own and the friends' cards, for a page that shows them; as often as wished
    std::function<void(online::spy::Privacy)> setPrivacy;
    std::function<void(uint8_t)> setAvatar;
    std::optional<online::spy::Card> own;
    std::map<int64_t, online::spy::Card> cards;  // of the friends, by their account
    std::optional<online::spy::Privacy> privacy;
    std::optional<uint8_t> avatar;  // the account's
    bool guestAllowed = false;
    std::function<void()> guest;
    std::function<void(online::lobby::Settings, std::string)> host;
    std::function<void(online::spy::Listing, std::string)> join;
    online::Service* connected = nullptr;
    bool busy = false, phone = false;
    bool lost = false;  // no connection, and there is a kept sign-in to try again with
    std::string error;
    // Friends and the party, on every page of the menus
    online::spy::Company company;
    std::function<void(online::spy::Wish)> wish;
    // What the server says to everybody (online/spy/news.h), with the moments in place of the seconds
    struct News {
        std::string text, newest;
        std::optional<std::chrono::steady_clock::time_point> restart, update;  // update: from then on it refuses this version
    } news;
    std::function<void(bool match)> readNews;  // while it is on the screen; as often as wished
    bool elsewhere = false;  // a match here without others: nobody calls us out of it
    bool called = false;   // the party's leader has a lobby for us; whoever opens its page takes this back
    bool friendsWanted = false;  // their page is to open
    bool available() const { return refresh && host && join && leave; }
};

}  // namespace rerun::shell

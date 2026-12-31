#pragma once
// The profile that belongs to the player's WarriorSpy account. What it has reached and its picture are the same on every machine of the player:
// whatever was won without a network goes to the account as soon as one is there, and what was won elsewhere comes in.
#include <optional>
#include <string>

#include "shell/directory.h"
#include "shell/page.h"

namespace rerun::shell {

class Linked {
public:
    Linked(Context& context, Directory& directory) : c(context), d(directory) {}
    ~Linked() { keep(); }
    Linked(const Linked&) = delete;
    Linked& operator=(const Linked&) = delete;

    // Once in each step of the menus. `make`: an account without a profile on this machine gets one
    void step(bool make);
    // Null without an account. It is the profile of the pad where the player sits, if he has signed in there, too
    Profile* profile();
    void changed() { dirty_ = true; }  // the profile or its book
    static int64_t today();            // for the book: seconds since 1970

private:
    void find(const std::string& account, bool make);
    void keep();
    void receive();
    void picture();
    void send();
    Profile* seat();  // of a pad

    Context& c;
    Directory& d;
    std::string account_, name_;
    Profile own_;
    bool atSeat_ = false, dirty_ = false, missing_ = false, waits_ = false;
    std::optional<Directory::Progress> told_, sent_;  // what the account has, and what is on its way
    long again_ = 0, pictureAgain_ = 0;
    uint8_t chosen_ = 0;
};

}  // namespace rerun::shell

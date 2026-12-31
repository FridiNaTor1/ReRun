#pragma once
// WarriorSpy's two pages with lines as in single player's options: how to sign in, and what belongs to one's own account.
#include <array>
#include <functional>
#include <vector>

#include "shell/directory.h"
#include "shell/hands.h"
#include "shell/items.h"

namespace rerun::shell {

class SignInPage : public ListPage {
public:
    enum class Ask : uint8_t { None, Leave, SignIn, Create, Guest, Discord };
    SignInPage(Context& context, Directory& directory);
    Ask step(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before);
    bool stays() const { return stays_; }  // signed in, also the next time

protected:
    void onPress(size_t player, bool accept) override;
    void drawBoard(Canvas& canvas, double now) const override;

private:
    Directory& d_;
    std::vector<Storage::Entry> profiles_;  // one of them goes with the account
    bool stays_ = false;
    Ask ask_ = Ask::None;
};

class OwnPage : public ListPage {
public:
    enum class Ask : uint8_t { None, Leave, SignOut, Changed, Discord };  // Changed: the profile
    // `profile`: the account's; a guest has none
    OwnPage(Context& context, Directory& directory, std::function<Profile*()> profile);
    Ask step(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before);

protected:
    void onPress(size_t player, bool accept) override;
    void drawBoard(Canvas& canvas, double now) const override;

private:
    void show();

    Directory& d_;
    std::function<Profile*()> profile_;
    Choice *avatar_, *privacy_;
    Ask ask_ = Ask::None;
};

}  // namespace rerun::shell

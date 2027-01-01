#pragma once
// A kept match in place of the menus: who watches it can stop it, go on at another pace, go to any other moment and look on with any of the
// players. It is played again as it was (play/replayer.h); nothing of it counts for anybody, and no second recording comes of it.
//
// Here is what the buttons do, which step is shown when, and the bar with all that; the pictures and the sound are run.cpp's.
#include <array>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>

#include "match/replay_file.h"
#include "play/replayer.h"
#include "shell/canvas.h"
#include "shell/editions.h"
#include "shell/page.h"
#include "shell/presses.h"
#include "shell/winner.h"

namespace rerun::shell {

std::string refusalWords(const Texts& texts, Refusal refusal, std::string_view edition);

class Theatre {
public:
    // Reads the file and the level, and plays through what has to be checked, all beside the menus
    // `waits`: for what comes from there, so that every run gives the same pictures; else it goes on when it is there
    Theatre(Context& context, const Editions& editions, const std::filesystem::path& file, bool waits = false);
    ~Theatre();

    // 1/30 s of the menus
    void step(std::array<Hands, kSeats> hands);
    bool over() const { return over_; }                 // back to the page that led here
    Refusal refused() const { return refused_; }        // then it never began
    const std::string& edition() const { return edition_; }

    // Before the first picture
    bool opens() const { return !ready_; }              // ends in a step() and nowhere else, however early the other thread is ready
    float opened() const;                               // 0 to 1
    const match::ReplayAbout* about() const { return replay_ ? &replay_->about : nullptr; }

    // The level is there, perhaps not the first one: to be called before the next picture when it is another than before
    const std::shared_ptr<const LevelData>& level() const { return level_; }
    const std::shared_ptr<const Disc>& disc() const { return disc_; }
    const match::MatchSetup& setup() const { return replay_->about.setup; }

    // The time goes on, to this part of a step of the menus. Each step of the match that comes up goes to `shows`: `cut`: it does not follow the one
    // before; `drawn`: it is one of the two that the next picture lies between
    struct Next {
        play::Moment& moment;
        bool cut, drawn;
    };
    void move(float until, const std::function<void(const Next&)>& shows);
    float between() const { return static_cast<float>(at_); }  // of the last two, 0 to 1
    play::Moment* moment() const { return moment_; }
    size_t watched() const { return player_; }
    bool above() const { return view_ == View::Above; }
    bool takeCut() { return std::exchange(cut_, false); }      // it is looked at from elsewhere now
    bool quiet() const { return pauses_ || speed() > 2; }      // no effects
    bool pauses() const { return pauses_; }
    bool even() const { return !pauses_ && speed() == 1; }     // as it was played
    WinnersScene* scene() { return scene_.get(); }
    void wake();                                               // the bar comes back
    void pause() { pauses_ = true, wake(); }                   // another window has the keyboard

    std::function<Canvas()> arenaCanvas;  // for the winner's scene: with the arena's pictures
    void draw(Canvas& canvas, double now) const;
    Shown shown() const { return {{1, static_cast<int>(opens()), static_cast<int>(scene_ != nullptr), static_cast<int>(word_)}, false}; }

private:
    enum class View : uint8_t { Near, Usual, Far, Above };
    enum class Word : uint8_t { None, Strayed, Ends };
    enum class Part : uint8_t { None, Pause, Back, On, Slower, Faster, Before, After, Look, Leave, Track, Bar };
    struct Coming {
        std::shared_ptr<const Disc> disc;
        std::shared_ptr<const LevelData> level;
        std::optional<match::Replay> replay;
        std::string error;
    };
    void open();                       // the next of `tries_`
    void opening();
    void refuse(Refusal why);
    void leave();
    void act(Part part);
    void jump(int seconds);
    void go(uint32_t step);
    void faster(int by);
    void look(int by);
    void turn();
    void catchUp();
    float speed() const;
    bool barred() const;               // the bar is to be seen
    Part partAt(float x, float y) const;
    void adopt(play::Moment& moment);  // as it is to be looked at
    void celebrate(play::Moment& moment);
    std::string name(size_t player) const;
    void drawBar(Canvas& canvas, double now) const;
    void drawWord(Canvas& canvas) const;

    Context& c;
    const Editions& editions_;
    const std::filesystem::path file_;
    const bool waits_;
    std::vector<std::pair<std::string, bool>> tries_;  // edition, and with the Xbox's arena
    size_t try_ = 0;
    std::string edition_;
    std::future<Coming> coming_;
    std::shared_ptr<const Disc> disc_;
    std::shared_ptr<const LevelData> level_;
    std::optional<match::Replay> replay_;
    std::unique_ptr<play::Replayer> replayer_;
    std::unique_ptr<WinnersScene> scene_;
    Refusal refused_ = Refusal::None;
    bool ready_ = false, over_ = false;

    std::array<Hands, kSeats> held_{};
    play::Moment* moment_ = nullptr;
    std::optional<world::SeenCamera> usual_;  // the watched player's own in moment_
    bool fresh_ = true;                       // the next one comes after a jump
    std::optional<uint32_t> aim_;             // the step that it jumps to
    double at_ = 1, done_ = 0;
    size_t speed_ = 2, player_ = 0;
    View view_ = View::Usual;
    bool pauses_ = false, cut_ = false;
    Word word_ = Word::None;
    double awakeTill_ = 0, aimedAt_ = 0;

    // Where the last picture had everything, for a finger and the mouse
    struct Place {
        Part part;
        float left, top, right, bottom;
    };
    mutable std::vector<Place> places_;
};

}  // namespace rerun::shell

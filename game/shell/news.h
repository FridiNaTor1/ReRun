#pragma once
// What the WarriorSpy server says to everybody (online/spy/news.h): on a sign above the online pages, and as a short note in a match
#include <array>
#include <deque>
#include <string>
#include <vector>

#include "shell/canvas.h"
#include "shell/directory.h"
#include "data/texts.h"

namespace rerun::shell {

// The server restarts, this version is refused: from an hour before. Empty most of the time
std::vector<std::string> warnings(const Texts& texts, const Directory::News& news);
bool outdated(const Directory::News& news);  // the server refuses this version now
std::string refusal(const Texts& texts, const Directory& directory);  // which version this is and which one it wants
std::string problem(const Texts& texts, const Directory& directory);  // `issue` in words, with what the news know about it

// The sign: what fits stands still, the rest runs through from the right
class NewsSign {
public:
    void draw(Canvas& canvas, const Texts& texts, const Directory::News& news, double now);

private:
    double since_ = 0;
    size_t lines_ = 0;
};

// Over a match: each warning when it comes, and again at some of its last minutes
class NewsNote {
public:
    void step(const Texts& texts, const Directory::News& news, double now);
    void draw(Canvas& canvas, double now) const;
    std::string words() const { return waiting_.empty() ? std::string() : waiting_.front(); }

private:
    std::deque<std::string> waiting_;  // the first is shown
    double since_ = -1;
    std::array<int, 2> told_{-1, -1};  // of the restart and the version: the last of the marks
};

constexpr Argb kAlarm = 0xffff7a50;  // on the green of the lobby

}  // namespace rerun::shell

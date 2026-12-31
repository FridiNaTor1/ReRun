#pragma once
// What was said in a lobby, on its board beside the keyboard. The room itself keeps only the last lines (lobby.cpp, kHistory);
// here is everything that this machine has heard since it came in.
#include <deque>
#include <string>
#include <vector>

#include "online/lobby/lobby.h"
#include "shell/canvas.h"

namespace rerun::shell {

class Talk {
public:
    using Line = online::lobby::Line;

    void hear(const std::vector<Line>& said);  // what the room has now
    void clear() { *this = {}; }
    void newest() { up_ = 0, unseen_ = false; }
    void scroll(int lines);  // to older ones, or below zero to newer ones
    void page(int way) { scroll(way * (kLines - 2)); }
    // A finger or the mouse on the board: its upper half leads to older lines
    bool tap(float x, float y);
    void draw(Canvas& canvas, float left, float right, const std::string& self, double now);

    size_t heard() const { return all_.size(); }
    int above() const { return up_; }  // lines between the lowest one shown and the newest
    int most() const { return std::max(0, static_cast<int>(rows_.size()) - kLines); }

    static constexpr float kTop = 94, kBottom = 400, kEach = 21;
    static constexpr int kLines = 14;

private:
    struct Row {
        size_t line;  // counted from the first that was ever heard
        bool goesOn;  // not the first of its line
        std::string words;
    };
    void write(const Canvas& canvas, size_t line);
    std::vector<Line> last_;
    std::deque<Line> all_;
    size_t gone_ = 0, written_ = 0;  // how many the board has forgotten, and up to which one the rows go
    std::deque<Row> rows_;
    float left_ = 0, right_ = 0, wide_ = 0;
    bool original_ = false;  // with whose letters the rows were measured
    int up_ = 0;
    bool unseen_ = false;  // something new is below what is shown
};

}  // namespace rerun::shell

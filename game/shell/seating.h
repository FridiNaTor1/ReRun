#pragma once
// The panels of the online character page. Up to four stand as on the original's page. More of them share one grid over the whole page, which
// grows out of the panels of who plays at this machine: those stay large in their place, all the others are cells around them.
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "shell/canvas.h"
#include "shell/lists.h"

namespace rerun::shell {

struct Box {
    float x = 0, y = 0, w = 0, h = 0;
    bool operator==(const Box&) const = default;
};

struct Seating {
    std::vector<Box> seats;  // who plays here first, then the others, from the cells beside them outwards
    std::vector<Box> spare;  // cells without anybody
    // The grid; without rows it is the original's page
    int rows = 0;
    float left = 0, top = 0, wide = 0, high = 0;  // where a column begins, and one cell
    struct Block {
        int column, row, columns, rows;
        bool operator==(const Block&) const = default;
    };
    std::vector<Block> own;  // in cells
    float beam() const;  // how wide the steel between two cells is
    bool sameGrid(const Seating& other) const {
        return rows == other.rows && left == other.left && top == other.top && wide == other.wide && high == other.high && own == other.own;
    }
};

// `left`, `right`: the edges of the screen; `bottom`: where the grid has to end
Seating seating(size_t own, size_t others, float left, float right, float bottom);
// The panels of all, so that every team stands together, the own ones beside the panels of the `own` who play here. `teams`: of all in the order
// of `seats`, 0 for who has none yet and takes what is left
std::vector<Box> grouped(const Seating& seating, size_t own, std::span<const uint8_t> teams);
// The next panel in this direction (x or y is -1 or 1), or `from` when there is none
size_t beside(std::span<const Box> seats, size_t from, int x, int y);

void drawGrid(Canvas& canvas, const Seating& seating, float light);

struct SeatCard {
    std::string name, status;            // `status`: what is said in place of the driver
    const ListedCharacter* driver = nullptr;
    int pad = -1;                        // of who plays here
    uint8_t avatar = 0;                  // 0: not known
    bool ready = false, host = false;
    bool says = false;                   // `status` goes before the driver's name, too
    std::string sign;                    // of the team, and its colour; empty: none yet
    Argb team = 0;
};
enum class SeatKind : uint8_t { Full, Portrait, Icon };
SeatKind kindOf(const Box& box, float pixels, bool touch);  // by what can still be read; `pixels` of the screen to a unit
// What a driver stands on, over the whole of `box`. Returns the place of the original's panel, 264 by 196, on its lower edge
Canvas drawGround(Canvas& canvas, bool driver, const Box& box, bool faded);
void drawSeat(Canvas& canvas, const Lists& lists, const SeatCard& card, const Box& box, SeatKind kind);
void drawTeam(Canvas& canvas, const SeatCard& card, const Box& box, SeatKind kind);  // over it: the frame in the team's colour, and the sign

// The seconds to the start, over the whole page: each falls in as at the start of a match, stands and falls out again, so that the choice behind stays in sight
void drawCountdown(Canvas& canvas, float seconds);

}  // namespace rerun::shell

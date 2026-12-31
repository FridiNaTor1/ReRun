#pragma once
// What the winner's scene (0x75000) shows of a match that stands still: its camera and the table of the cars. How it looks is the shell's (shell/winner.h)
#include <optional>

#include "world/picture.h"
#include "world/winners_camera.h"

namespace rerun::world {

class Ending {
public:
    // From the camera of this player, else from the last one's as in the original
    explicit Ending(const World& world, std::optional<size_t> from = {});

    // Once for every step of the world after its end, with the picture of it
    void step(Picture& picture, bool atTable);
    // Ours: the scene is about another car than the one that has won this match, the winner of a tournament
    void showOf(size_t standing);

    // The winner of a tournament may be a wreck when somebody else ends the last level, and in a world that stands still it would stay one: whole
    // again where it would have come back. Only in a world that nothing is compared with any more
    static void standAgain(World& world, size_t standing);

private:
    void lookAt(size_t standing);
    void fill(const Picture& picture, SeenEnd& end) const;
    const World& world_;
    std::optional<size_t> from_, shown_;
    WinController::Scene scene_;
    std::optional<WinnersCamera> camera_;
    bool stands_ = false;
    uint32_t stood_ = 0;
};

}  // namespace rerun::world

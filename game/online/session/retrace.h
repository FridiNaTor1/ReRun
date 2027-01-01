#pragma once
// A kept match played again, step by step as it went: the halts, the drivers that changed and what a host of another version has corrected come
// at their steps. It can go back to a step that was kept (world/memory.h). Beside the match itself there is nothing here: play/replayer.h
// works it out ahead and gives it to whoever looks.
#include <memory>
#include <optional>

#include "match/deed.h"
#include "match/replay_file.h"
#include "online/session/effects.h"
#include "world/ending.h"
#include "world/memory.h"
#include "world/picture.h"

namespace rerun::online::session {

class Retrace {
public:
    // Both outlive this. Throws FormatError when no match can be made of it with this level
    Retrace(const LevelData& level, const match::Replay& replay);

    // The next one; nothing after the last. What it has left to hear goes into `effects`
    void step(Effects* effects = nullptr);
    uint32_t steps() const { return steps_; }
    bool over() const { return memory_->world().result.over; }
    bool done() const { return over() || steps_ >= replay_.match.steps; }
    // The second in which it first went another way than when it was played
    std::optional<uint32_t> strayed() const { return strayed_; }

    // Of the winner's scene, once it is over. No step of the match
    void celebrate(world::Picture& picture, bool atTable, Effects* effects = nullptr);
    bool celebrates() const { return ending_ != nullptr; }

    void see(world::Picture& out) const { memory_->see(out); }
    const world::World& world() const { return memory_->world(); }
    world::Memory& memory() { return *memory_; }

    void keep(size_t slot) { memory_->keep(slot); }
    void back(size_t slot, uint32_t steps);  // that were done when it was kept

private:
    void correct(bool late);
    const match::Replay& replay_;
    std::unique_ptr<world::Memory> memory_;
    std::unique_ptr<world::Ending> ending_;
    std::vector<match::PlayerInput> last_;
    uint32_t steps_ = 0;
    size_t halt_ = 0, correction_ = 0;
    std::optional<uint32_t> strayed_;
};

}  // namespace rerun::online::session

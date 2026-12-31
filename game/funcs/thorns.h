#pragma once
// dp_thorn, dp_thornHandler: what is stuck on a thorn loses its air and flies about like a balloon
#include <vector>

#include "world/note.h"
#include "world/pack.h"

namespace rerun::world {

// 0x28c4ac: it flies about like that; whatever it touches meanwhile lets it through
struct Punctured final : Note {
    bool on = false;  // +c
    void state(StateHash& h) const override { h.add(on); }
};

// One in an arena, which moves all that its thorns have punctured
class ThornHandler final : public Func {
public:
    using Func::Func;
    struct Balloon {
        Ref<Pack> pack;        // +14
        physics::f32 until;    // +18
        physics::V3 hole;      // +1c: the way the air goes, as seen from it
        physics::V3 about;     // +20: it circles around this
        physics::V3 seenAlong; // +24: how its camera looked at it
    };
    std::vector<Balloon> balloons;  // the original keeps five lists

    bool has(const Pack& pack) const;
    void add(Balloon balloon);  // `until` is filled in
    float seconds() const;      // m1_flyTime
    float away() const;         // m1_flyCenterOffset

    void loaded() override;
    void packActive(bool active) override;
    void step() override;
    void drop() override { balloons.clear(), Func::drop(); }
    void state(StateHash&) const override;

private:
    void fly(const Balloon& balloon);
    void smoke();
    void end(Pack& pack);
};

}  // namespace rerun::world

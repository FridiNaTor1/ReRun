// Notes on its pack what may happen to it.
#include "funcs/marks.h"
#include "funcs/moves.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    // +34 to +3d
    bool fly = false, swim = false, jump = false, sink = false, burn = false, tunnel = false, burning = false, frozen = false, flattened = false;
    bool tunnellers = false, whole = false;
    void load(Fields& f) override {
        f("m1_canFly", fly);
        f("m1_canJump", jump);
        if (f.has("m1_canSwim")) f("m1_canSwim", swim);
        f("m1_canSink", sink);
        f("m1_canBurn", burn);
        f("m1_canTunnel", tunnel);
        f("m1_isBurning", burning);
        f("m1_isFrozen", frozen);
        f("m1_isFlattened", flattened);
        f("m1_allowTunnellers", tunnellers);
        f("m1_shatterShouldIgnore", whole);
    }
};

struct MetadataFlagger final : Func {
    using Func::Func;
    void packActive(bool active) override {  // 0xfe1b0
        if (!active) return;
        const auto& s = static_cast<const Shared&>(*shared);
        Notes& notes = pack()->notes;
        if (s.fly) notes.get<CanFly>().on = true;
        if (s.jump) notes.get<CanJump>().on = true;
        if (s.swim && world.setup.rules.overdrive()) notes.get<CanSwim>().on = true;
        if (s.sink) notes.get<CanSink>().on = true;
        if (s.burn) notes.get<CanBurn>().on = true;
        if (s.tunnel) notes.get<CanTunnel>().on = true;
        if (s.burning) notes.get<IsBurning>().on = true;
        if (s.frozen) notes.get<IsFrozen>().on = true;
        if (s.flattened) notes.get<IsFlattened>().on = true;
        if (s.tunnellers) notes.get<AllowsTunnellers>().on = true;
        if (s.whole) notes.get<DoesNotShatter>().on = true;
    }
};

}  // namespace

RERUN_FUNC(jh_MetadataFlagger, Shared, MetadataFlagger);

}  // namespace rerun::world

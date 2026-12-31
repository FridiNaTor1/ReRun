#pragma once
// The match that nobody plays, after the title (0x197aa0, 0x1966e0): a camera that goes from car to car, to where most happens. The
// original has more of it, for a show: with `tcrAttractMode` off every pad could take over one of the cars, up to four views at once.
// The disc's program has it on, and nothing turns it off.
#include <vector>

#include "world/camera.h"
#include "world/object.h"

namespace rerun::world {

class Demonstration final : public Object {
public:
    using Object::Object;

    static void begin(World& world);  // 0x197aa0, in the first step instead of the opening

    void drop() override;
    void state(StateHash&) const override;

private:
    void step();    // 0x1966e0
    Pack* choose();  // 0x1958d0

    std::vector<Ref<Pack>> cars_;  // +5c
    Ref<Camera> camera_;           // +08
    uint8_t action_ = 0;           // +0d: what the driver did a step ago
    float next_ = 0, stays_ = 0;   // +10: then another car; +14: until then it looks into the driver's face
};

}  // namespace rerun::world

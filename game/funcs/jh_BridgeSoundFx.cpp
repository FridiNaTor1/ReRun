// The boards of a bridge sound when a car comes onto them (0xbc680, 0xbc880): every second step it looks which ones cars stand on, and sends its
// messages from the middle of each new one.
#include <algorithm>
#include <vector>

#include "funcs/arena.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t sensor = 0;    // +34: below 0 any shape will do
    MessageList messages;  // +38
    void load(Fields& f) override {
        f("m1_sensorId", sensor);
        f("m1_msgs", messages);
    }
};

struct BridgeSoundFx final : Func {
    using Func::Func;
    struct Board {
        Weak<Frame> frame;
        const physics::Shape* shape;
        bool operator==(const Board& b) const { return frame.get() == b.frame.get() && shape == b.shape; }
    };
    std::vector<Board> before, now;  // +14, +18

    void drop() override { before.clear(), now.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        for (const auto* list : {&before, &now}) {
            h.add(static_cast<uint32_t>(list->size()));
            for (const Board& b : *list) h.add(b.frame ? b.frame->id : 0u), h.add(b.shape->points.front());
        }
    }

    physics::Answer contact(const physics::Contact& c) override {
        const auto& data = static_cast<const Shared&>(*shared);
        if (world.ticks() & 7 || !funcs::sensorHears(data.sensor, c)) return physics::Answer::Go;
        if (c.other->pack->owner->rootPack()->kind() == 6) now.push_back({c.frame->owner, c.form});
        return physics::Answer::Go;
    }

    void step() override {
        if (world.ticks() & 7) return;
        const auto isIn = [](const std::vector<Board>& list, const Board& b) { return std::find(list.begin(), list.end(), b) != list.end(); };
        for (const Board& b : now) {
            if (isIn(before, b)) continue;
            before.push_back(b);
            Delivery from;
            from.place.position = middleOf(*b.frame->body, *b.shape);
            world.send(static_cast<Shared&>(*shared).messages, this, b.frame.get(), &from);
        }
        std::erase_if(before, [&](const Board& b) { return !isIn(now, b); });
        now.clear();
    }
};

}  // namespace

RERUN_FUNC(jh_BridgeSoundFx, Shared, BridgeSoundFx);

}  // namespace rerun::world

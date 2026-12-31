#pragma once
// dp_CustomCar (0x286c08): what the file says of a car besides how it drives
#include "world/pack.h"

namespace rerun::funcs {

struct CustomCarShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    world::MessageList pieces, chips;        // +34, +3c: rtm_spawn, only for their batches and places
    std::string flash;                       // +44
    world::Ref<world::Object> bang;          // +4c
    std::string trail, puff, otherPuff;      // +54, +5c, +64; the last is never used
    std::string fire;                        // +6c
    world::Ref<world::Object> icon;          // +74
    std::string weapon, runner;              // +7c, +84
    physics::V3 colour;                               // +8c
    float shoulders = 0;                     // +98
    bool boss = false;                       // +9c
    void load(world::Fields& f) override;
};

}  // namespace rerun::funcs

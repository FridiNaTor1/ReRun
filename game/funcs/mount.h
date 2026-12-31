#pragma once
// A place on a car or another thing where a pack can hang (rtf_mount, 0x2b2168): the driver's seat, places for weapons, arms
#include "world/pack.h"

namespace rerun::funcs {

class Mount final : public world::Func {
public:
    using Func::Func;

    struct Shared : world::SharedFunc {
        using SharedFunc::SharedFunc;
        // +35: which one of a car's places. 5 and 6: its sides, for arms; 11: for the vacuum; a driver's seat and a car's weapons have others
        uint8_t place = 0;
        uint8_t hold = 0;  // +36: takes only packs with the same number at SharedPack::hold; 2: drivers
        void load(world::Fields&) override;
    };
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    void hang(world::Pack& what);  // 0x1b74e0: as soon as the running part of the step is over
};

// 0x1b7640: where `what` goes on this pack and all that hangs on it; null when it has no such place. A pack with hold 0 first throws off
// those that hang there with 0, whether there is a place for it or not
Mount* findMount(world::Pack& on, const world::Pack& what);

}  // namespace rerun::funcs

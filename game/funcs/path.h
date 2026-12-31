#pragma once
// Ways through an arena: rtf_check_point is a gate on them, rtf_path the curve from one gate to the next. Races, computer drivers, trains
// and wandering things follow them.
#include <array>
#include <vector>

#include "physics/space.h"
#include "world/pack.h"

namespace rerun::world {

class Path;

class SharedCheckPoint : public SharedFunc {
public:
    using SharedFunc::SharedFunc;
    float halfWidth = 0;             // +34
    float free = 0;                  // +38: so far from the edge the computer's cars keep
    float height = 0;                // +3c
    float pull = 0;                  // +40: how far the curves keep its direction, and how fast the computer's cars go there
    std::array<uint8_t, 4> flags{};  // +44; [0]: a race goes through it
    MessageList messages;            // +48
    void load(Fields&) override;
};

class CheckPoint : public Func {
public:
    using Func::Func;
    MessageList messages;                // +14
    std::vector<Weak<Object>> pathsOut;  // +18: that begin or end here
    void load(Fields&) override;
    void drop() override { pathsOut.clear(), Func::drop(); }
    const SharedCheckPoint& data() const { return static_cast<const SharedCheckPoint&>(*shared); }
};

// A curve of the third degree through two points with a direction in each (0x1e7a10)
struct Curve {
    std::array<physics::V3, 4> c;
    Curve(const physics::V3& from, const physics::V3& to, const physics::V3& way0, const physics::V3& way1);
    void at(float part, physics::V3& place, physics::V3& way) const;  // 0x1e70b0
    physics::V3 place(float part) const;                              // 0x1e7240: not to the last bit the same
    struct Spot {
        physics::V3 place;
        physics::f32 part;
    };
    Spot nearest(const physics::V3& point, int pieces) const;  // 0x1e7f40: looks for it once in each piece
};

class SharedPath final : public SharedFunc {
public:
    using SharedFunc::SharedFunc;
    // +34; [0]: only from `from` to `to`; [1] 3: nobody who looks for a way finds it; [2]: straight; [3]: what a driver needs for it, bits of funcs::may()
    std::array<uint8_t, 4> flags{};
    uint32_t cost = 0;               // +38: for whoever looks for a way to somewhere
    void load(Fields&) override;
};

class Path final : public Func {
public:
    using Func::Func;
    float length = 0;           // +14: 1 is 64 units
    float along = 0;            // +18: as a part of a road: how long it is there
    uint8_t road = 0;           // +1c: not 0: a part of this road (0x1ccb90)
    uint8_t roadPart = 0;       // +1d: set when roads are made
    uint8_t roadBegins = 0;     // +1e
    uint8_t number1f = 0;       // +1f
    Weak<CheckPoint> from, to;  // +20, +24
    void load(Fields&) override;
    void runs(bool on) override;
    void drop() override { from = {}, to = {}, Func::drop(); }
    void state(StateHash&) const override;
    const SharedPath& data() const { return static_cast<const SharedPath&>(*shared); }

    Curve curve() const;                                       // 0x1bc4d0
    std::array<physics::V3, 2> curveWays() const;              // 0x1bc120: its directions at both ends
    physics::AxesPlace place(float part) const;                // 0x1bc250: x along it, z up
};

// PS2 0x1c66a0. The opening follows every section. The lap counts only mandatory gates.
std::vector<Ref<Path>> raceRoute(CheckPoint& start, std::vector<Ref<CheckPoint>>* gates = nullptr);

// 0x1be5f0: the place `at` (counted as Path::length) of the way that begins on this pack, at its first gate that has only one path, which leads away
// from it; and `way`, how it goes on there for 1 more. False before the beginning and after the end, where the first or last curve just goes on; without
// such a gate all is 0
bool placeOnWay(const Pack& pack, float at, physics::V3& place, physics::V3& way);

}  // namespace rerun::world

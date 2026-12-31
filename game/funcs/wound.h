#pragma once
// Life and points under Overdrive rules. Addresses are the HD version's (PS3, Europe).
#include <functional>
#include <optional>
#include <span>

#include "match/match.h"
#include "physics/space.h"
#include "world/pack.h"

namespace rerun::funcs {

struct Blow {
    double amount = 0;               // before scaling for the victim, negative repairs
    int points = 0;                  // a wreck counts 10 instead
    world::Pack* by = nullptr;
    world::Object* weapon = nullptr;
    bool keepAlive = false;          // +5, leave at least 1/4096
    bool wreck = false;              // +4 type 4, keeps its own points
    std::optional<physics::Pose> at{};  // where it meets the pack, z along its way: a shield shows a star there
};

// 0x3202f4. The adjustments are the signed words of the players taking part.
float eventDifficulty(match::Difficulty level, std::span<const int32_t> adjustments = {});
float vulnerability(const world::Pack& pack, const world::Pack* by = nullptr);  // 0x21c490
int creditedPoints(const world::Pack& by, int points);  // 0x21cc90

void wreckEvent(world::Pack& pack, world::Pack* by);
// Called once on the last hit to a car, before its parts are released. True replaces the usual debris and event.
using Finish = std::function<bool()>;

// 0x21c840. False: that was its end
bool wound(world::Pack& pack, const Blow& blow, const Finish& finish = {});

// PS2 0x16e8d0. The contact point selects the panel that comes loose.
void contactWound(world::Pack& pack, Blow blow, const physics::Pose& at);

// HD 0x26a828. A blow that dents or flattens along the incoming direction for a time.
bool impact(world::Pack& pack, const Blow& blow, const physics::V3& way, float strength, float seconds, const Finish& finish = {});

// Pass the Xbox blade only for weapons that can cut a wreck in two.
struct Blade {
    world::Frame* frame = nullptr;
    physics::V3 normal;
    std::string_view halves;
    float drag = 0;
};

// 0x244a98: with something sharp, `into` it at a place; then sparks. Where it lives on it is pushed that way until it is `push` faster than `from`.
// False as above
bool slash(world::Pack& pack, const Blow& blow, const physics::V3& at, const physics::V3& into, double push = 0, const world::Frame* from = nullptr,
           const Blade& blade = {});

// HD 0x244270. Only emit clouds for known shock strengths. The laser can also burn a wreck.
bool jolt(world::Pack& pack, const Blow& blow, const physics::V3& at, std::optional<double> left = {}, const Finish& finish = {});

// 0x278b38: pushes a pack at a point along `way` until it is so much faster that way than `from`; nothing when it is already
void pushAhead(world::Pack& pack, const physics::V3& at, const physics::V3& way, double faster, const world::Frame& from);

}  // namespace rerun::funcs

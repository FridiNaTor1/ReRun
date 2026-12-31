#include "world/match_pack.h"

#include <span>
#include <string_view>

#include "io/text.h"
#include "physics/body_data.h"
#include "physics/soft_body.h"
#include "pita/pack.h"
#include "world/pack.h"

namespace rerun::world {
namespace {

using physics::PackData;

// Numbers of the arena packs in the original and in the later games, from Xbox USA and Europe (equal), HD USA and Europe (equal) and
// PS2 Europe. In every match all discs have the original's or HD's, whichever the rules ask for.
enum class Item : uint8_t { Scale, Back, Hazard, Brittle, Strength, Team, Kind, Mobility, Asleep, Mass, Inertia, Gravity, Spring, Gain, Signal, Joint, Bends };
struct Number {
    std::string_view pack;  // without the two letters that the later games changed
    Item item;
    double xbox, hd, ps2;
    uint8_t frame = 0;
};

constexpr auto row(std::string_view pack, Item item, double xbox, double hd) { return Number{pack, item, xbox, hd, hd}; }
constexpr auto of(uint8_t frame, Number n) {
    n.frame = frame;
    return n;
}

using enum Item;
constexpr Number kNumbers[] = {
    // Scale: thirty-seconds of the damage by an impact, only under Overdrive. The Xbox files have no such number
    row("DS2KAKOCorralfencepieceA", Scale, 32, 128), row("DS4TireClumpA", Scale, 32, 128), row("DS4TireClumpB", Scale, 32, 128),
    row("DS4CubeClumpA", Scale, 32, 128), row("DS4CubeClumpB", Scale, 32, 128), row("TR3treestraightA1", Scale, 32, 64),
    row("TR3treestraightC1", Scale, 32, 64), row("TR1FgargoylearchAA", Scale, 32, 64), row("TR1FgargoylearchBB", Scale, 32, 64),
    row("SP3KalientubeA", Scale, 32, 200), row("SP3KalientubeB", Scale, 32, 200), row("SP3KalientubeC", Scale, 32, 200),
    row("SP3KalientubeF", Scale, 32, 200), row("SP3AlienTubeD", Scale, 32, 200), row("SP3AlienTubeE", Scale, 32, 200),
    {"DirArrowR", Scale, 32, 32, 255},
    // Seconds after which it is whole again; 0: never
    row("DS1StalagmiteTopB", Back, 16, 0), row("DS1StalagmiteTopC", Back, 16, 0), row("DSTarget", Back, 6, 2),
    row("JG2PushBlockFree0", Back, 8, 0), row("JG3Chokerocka", Back, 16, 0), row("JG3Chokerockb", Back, 16, 0),
    row("JG3Chokerockc", Back, 16, 0), row("JG3Chokerockd", Back, 16, 0), row("JG3CaveRockA", Back, 16, 0),
    row("JG3CaveRockC", Back, 16, 0), row("JG3volcanodriveable", Back, 24, 0), row("TR1Vine3", Back, 3, 0),
    row("SP3AlienTubeD", Back, 12, 24), {"DirArrowR", Back, 12, 12, 4},
    // What the computer's cars keep away from, and the places of a new start
    row("TRFRockPileALarge", Hazard, 0, 2), row("TRFRockPileBLarge", Hazard, 0, 2), {"DirArrowR", Hazard, 1, 1, 0},
    row("GenericCheckpointGate", Hazard, 0, 2),
    // What a computer's car counts it for, of scenery that only one of the courses has
    row("SP3Plug", Strength, 1, 0), row("SP3RaceRampF", Strength, 1, 0), row("TR3RampExt", Strength, 1, 0), row("JG3pillar", Strength, 1, 0),
    row("SP2TunnelBumpSmoother", Strength, 1, 0), row("BlastDoorSensor", Strength, 1, 0),
    {"DS2TntF", Brittle, 1, 1, 5}, {"DS2TntB", Brittle, 1, 1, 5}, row("JG3CaveRockB", Brittle, 0, 2),
    {"DirArrowR", Team, 22, 22, 16}, row("GenericCheckpointGate", Team, 0, 16), row("SP1KRadarsmall", Team, 0, 16),
    // 1 the ground, 3 scenery, 5 loose things: what blasts, gloves, sensors and the freeze ray take it for
    row("DS4KBCarCrusher4", Kind, 5, 1), row("TR1FgargoylearchAA", Kind, 1, 3), row("TR1FgargoylearchBB", Kind, 1, 3),
    {"SP1KRocket", Kind, 1, 3, 1}, {"DirArrowR", Kind, 5, 5, 3},
    // The pairs of things that touch go by this
    row("DS2TntShack", Mobility, 2, 3), row("JG3CaveRockA", Mobility, 2, 3), row("SP2UFO0", Mobility, 2, 0),
    row("WeaponFactoryJG", Mobility, 3, 2), row("JG3CaveRockA", Asleep, 1, 0), row("SP1KRadarsmall", Bends, 0, 1),
    {"DS2TntShack", Mass, 128, 128, 1024}, {"DS2TntShack", Inertia, 88.6809998f, 88.6809998f, 709.447998f}, {"DS2TntShack", Gravity, 5, 5, 1},
    // The Xbox files have another sheep; its weight comes with its body (match_flock.cpp)
    {"Sheep", Mass, 128, 128, 32}, {"Sheep", Inertia, 88.6809998f, 88.6809998f, 22.1702499f}, of(1, {"Sheep", Joint, 3, 3, 8}),
    row("JG3CaveRockA", Mass, 512, 128), row("JG3CaveRockA", Inertia, 1838.16345f, 88.6809998f), row("JG3CaveRockA", Gravity, 2, 1),
    row("JG3CaveRockB", Mass, 512, 2048), row("JG3CaveRockB", Inertia, 1541.30127f, 17125.5742f), row("JG3CaveRockB", Gravity, 2, 5),
    row("JG3CaveRockB", Joint, 6, 0), row("WeaponFactorySP", Joint, 2, 6), of(2, row("TR3Catapult", Spring, 50, 10)), of(2, row("TR3Catapult", Gain, 11, 19)),
    of(2, row("TR3Catapult2", Spring, 50, 10)), of(2, row("TR3Catapult2", Gain, 11, 19)),
    of(2, row("TR3KGBallista12", Signal, 3, 0)),
};

// Calls `set` with each number of this pack that its disc has otherwise than the match
template <class Set>
void each(const pita::Pack& pack, bool overdrive, Set set) {
    if (pack.name.size() < 3) return;
    const auto name = std::string_view(pack.name).substr(2);
    for (const auto& n : kNumbers) {
        const double own = pack.layout == pita::Layout::Xbox ? n.xbox : pack.layout == pita::Layout::Overdrive ? n.ps2 : n.hd;
        const double wanted = overdrive ? n.hd : n.xbox;
        if (own != wanted && sameText(name, n.pack)) set(n, own, wanted);
    }
}

// A mod's value stays, and so does that of a piece that was cut from the pack
template <class T>
void change(T& value, double own, double wanted) {
    if (value == static_cast<T>(own)) value = static_cast<T>(wanted);
}

}  // namespace

void matchPack(SharedPack& pack, bool overdrive) {
    each(pack.data, overdrive, [&](const Number& n, double own, double wanted) {
        switch (n.item) {
            case Scale: change(pack.damageScale, own, wanted); break;
            case Back: change(pack.comesBackAfter, own, wanted); break;
            case Hazard: change(pack.hazard, own, wanted); break;
            case Brittle: change(pack.brittle, own, wanted); break;
            case Strength: change(pack.strength, own, wanted); break;
            case Team: change(pack.team, own, wanted); break;
            case Kind: change(pack.kind, own, wanted); break;
            case Asleep: change(pack.startsAsleep, own, wanted); break;
            default: break;
        }
    });
}

void matchNumbers(PackData& body, bool overdrive) {
    if (!body.source) return;
    each(*body.source, overdrive, [&](const Number& n, double own, double wanted) {
        const auto same = [](auto value, double to) { return static_cast<float>(double(value)) == static_cast<float>(to); };
        if (n.item == Kind) {
            if (body.kind == static_cast<physics::PackKind>(own)) body.kind = static_cast<physics::PackKind>(wanted);
            return;
        }
        if (n.item == Mobility) {
            if (body.mobility == static_cast<physics::Mobility>(own)) body.mobility = static_cast<physics::Mobility>(wanted);
            return;
        }
        if (n.item == Asleep) return change(body.startsAsleep, own, wanted);
        if (n.frame >= body.frames.size()) return;
        auto& f = body.frames[n.frame];
        const auto set = [&](physics::f32& value) {
            if (same(value, own)) value = wanted;
        };
        switch (n.item) {
            case Mass: set(f.mass), f.inverseMass = 1.0 / f.mass; break;
            case Inertia: set(f.inertia.x), set(f.inertia.y), set(f.inertia.z); break;
            case Gravity: set(f.gravity); break;
            case Spring: set(f.spring); break;
            case Gain: set(f.gain); break;
            case Signal: change(f.signal, own, wanted); break;
            case Joint:
                if (f.joint != static_cast<physics::JointKind>(own)) break;
                f.joint = static_cast<physics::JointKind>(wanted);
                if (f.joint == physics::JointKind::Slide) {
                    f.flags &= static_cast<uint8_t>(~physics::FrameData::kNoEnds);
                    f.alongX = body.source->layout != pita::Layout::Xbox;
                }
                break;
            case Bends:
                if (bool(f.flags & physics::kMayBend) == bool(own)) f.flags ^= physics::kMayBend;
                break;
            default: break;
        }
    });
}

}  // namespace rerun::world

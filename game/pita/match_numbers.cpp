// Values of functions that the arena packs and a few blasts have otherwise in the original than in the later games. Read from Xbox USA
// and Europe (equal) and HD USA and Europe (equal). PS2 follows HD but for the values in its own column. A match by the original rules
// has the original's, one by Overdrive has HD's.
#include "pita/match_numbers.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "io/text.h"

namespace rerun::pita {
namespace {

struct Number {
    std::string_view pack, type, field;  // the pack without the two letters that the later games changed
    double xbox, hd, ps2 = std::numeric_limits<double>::quiet_NaN();
};

constexpr Number kNumbers[] = {
    {"DS2TntShack", "jh_Exploder", "m1_canChainReact", 1, 1, 0},
    {"DS2TntShack", "jh_Exploder", "m1_sleepTime", 3, 3, 1},
    {"DS2SparkEmitter", "jh_SparkEmitter", "m1_resetTime", 30, 30, 16},
    {"DSTarget", "dwTargetMessenger", "m1_disableTime", 4, 2},
    {"DSTarget", "dwDetachable", "detachLifeTime", 8, 4},
    {"DS4LandBridge1", "jh_SimpleLauncher", "m1_pushForce", 55, 75},
    {"DS4LandBridge1", "jh_SimpleLauncher", "m1_cancelCollisionsTime", 1, 0.25},
    {"DS4LandBridge1", "jh_SimpleLauncher", "m1_disableControlTime", 2, 0.25},
    {"SP1MeteorShower", "jh_MeteorShower", "m1_startRadius", 3, 4},
    {"SP1MeteorShower", "jh_MeteorShower", "m1_distance", 60, 32},
    {"SP1MeteorShower", "jh_MeteorShower", "m1_endRadius", 20, 4},
    {"SP1Teleporter", "jh_TeleportPod", "m1_forceExitDir", 0, 1},
    {"SP1TeleporterShort", "jh_TeleportPod", "m1_forceExitDir", 0, 1},
    {"flagSensor", "rh_flagSensor", "l1_disableCollisionsTime", 3, 0},
    {"flagSensor1", "rh_flagSensor", "l1_disableCollisionsTime", 3, 0},
    // The original has packs of their own for the course, the later games use those of the other events
    {"JG3FlameFissure6Race", "jh_FlameFissure", "m1_startTime", 60, 20},
    {"JG3FlameFissure6Race", "jh_FlameFissure", "m1_startTimeOffset", 15, 5},
    {"JG3FlameFissure6Race", "jh_FlameFissure", "m1_adjacentStartTime", 0.2, 0.1},
    {"JG3FlameFissure7Race", "jh_FlameFissure", "m1_startTime", 36, 12},
    {"JG3FlameFissure7Race", "jh_FlameFissure", "m1_startTimeOffset", 15, 5},
    {"JG3FlameFissure7Race", "jh_FlameFissure", "m1_adjacentStartTime", 0.2, 0.1},
    {"JG3FlameFissure8Race", "jh_FlameFissure", "m1_startTime", 30, 10},
    {"JG3FlameFissure8Race", "jh_FlameFissure", "m1_startTimeOffset", 7.5, 2.5},
    {"JG3FlameFissure8Race", "jh_FlameFissure", "m1_adjacentStartTime", 0.1, 0.05},
    {"JG3FlameFissure9Race", "jh_FlameFissure", "m1_startTime", 105, 35},
    {"JG3FlameFissure9Race", "jh_FlameFissure", "m1_startTimeOffset", 60, 20},
    {"JG3FlameFissure9Race", "jh_FlameFissure", "m1_adjacentStartTime", 0.1, 0.05},
};

// Blasts that a disc lacks are made from another of its blasts (madeBatches), all of these values apply
constexpr Number kTntShack[] = {
    {{}, {}, "m1_force", 300000, 0},          {{}, {}, "m1_radius", 50, 0},      {{}, {}, "m1_killRadius", 40, 0},
    {{}, {}, "m1_reorient", 0, 0},            {{}, {}, "m1_growTime", 0.5, 0},   {{}, {}, "m1_killScoreId", 42, 0},
    {{}, {}, "m1_doRayTrace", 0, 0},          {{}, {}, "m1_ownerImmuneToForce", 0, 0},
    {{}, {}, "m1_ownerImmuneToKill", 0, 0},
};
constexpr Number kTnt[] = {
    {{}, {}, "m1_force", 150000, 25000},      {{}, {}, "m1_radius", 15, 15},     {{}, {}, "m1_killRadius", 8, 8},
    {{}, {}, "m1_reorient", 0, 0},            {{}, {}, "m1_growTime", 0.2, 0.2}, {{}, {}, "m1_killScoreId", 42, 42},
    {{}, {}, "m1_doRayTrace", 0, 0},          {{}, {}, "m1_ownerImmuneToForce", 0, 0},
    {{}, {}, "m1_ownerImmuneToKill", 1, 1},
};

double read(const Value& value) {
    if (const auto* f = std::get_if<float>(&value.data)) return *f;
    if (const auto* i = std::get_if<int32_t>(&value.data)) return *i;
    if (const auto* b = std::get_if<bool>(&value.data)) return *b;
    throw FormatError("unexpected kind of " + std::string(value.name));
}
void write(Value& value, double to) {
    if (std::holds_alternative<float>(value.data)) value.data = static_cast<float>(to);
    else if (std::holds_alternative<int32_t>(value.data)) value.data = static_cast<int32_t>(to);
    else value.data = to != 0;
}
bool same(double a, double b) { return static_cast<float>(a) == static_cast<float>(b); }

}  // namespace

std::span<const MadeBatch> madeBatches() {
    static constexpr MadeBatch made[] = {
        {"jh_ExplosionTntShack", "dw_ExplosionNuclear", "jhExplosionTntShack"},
        {"jh_ExplosionTnt", "dw_ExplosionGrenade", "jhExplosionTnt"},  // HD has it, PS2 does not
    };
    return made;
}

bool matchNumbers(std::string_view type, std::vector<Value>& values, bool overdriveRules, std::string_view pack, Layout layout) {
    bool changed = false;
    const auto find = [&](std::string_view field) { return std::ranges::find(values, field, &Value::name); };
    const auto set = [&](Value& value, double to) {
        if (!same(read(value), to)) write(value, to), changed = true;
    };
    if (type == "jh_Liquid") {  // every water of the later games slows by the same half
        if (layout == Layout::Xbox && overdriveRules)
            for (const auto* field : {"m1_linearDamping", "m1_angularDamping"})
                if (const auto it = find(field); it != values.end()) it->data = Vec3{0.5f, 0.5f, 0.5f}, changed = true;
        return changed;
    }
    const auto explodesAs = [&](const char* blast) {
        const auto it = find("m1_explosionPid");
        if (it == values.end()) throw FormatError("no blast in an exploder");
        it->data = std::string(blast), changed = true;
    };
    if (type == "jh_Exploder" && sameText(pack, "cfDS2TntShack") && overdriveRules) {
        // The later shack goes off like the nuclear mine, the original's has a wide blast of its own
        explodesAs("jh_ExplosionNuclear");
    }
    if (type == "jh_Exploder" && sameText(pack, "dwDS2TntShack") && !overdriveRules) explodesAs("jh_ExplosionTntShack");
    if (type == "jh_Explosion" && layout != Layout::Xbox) {
        const bool shack = sameText(pack, "jhExplosionTntShack");
        if (!shack && !sameText(pack, "jhExplosionTnt")) return changed;
        for (const auto& n : shack ? std::span<const Number>(kTntShack) : std::span<const Number>(kTnt)) {
            const auto it = find(n.field);
            if (it == values.end()) throw FormatError("unexpected blast");
            set(*it, overdriveRules ? n.hd : n.xbox);
        }
        if (const auto it = find("m1_killRumble"); it != values.end()) it->data = shack ? Vec3{0.9f, 0.9f, 0.25f} : Vec3{};
        if (const auto it = find("m1_forceRumble"); it != values.end()) it->data = shack ? Vec3{0.5f, 0.2f, 0.25f} : Vec3{};
        return true;
    }
    for (const auto& n : kNumbers) {
        if (n.type != type || pack.size() < 2 || !sameText(pack.substr(2), n.pack)) continue;
        const auto it = find(n.field);
        if (it == values.end()) continue;
        const double own = layout == Layout::Xbox ? n.xbox : layout == Layout::Overdrive && !std::isnan(n.ps2) ? n.ps2 : n.hd;
        if (!same(read(*it), own)) continue;  // a mod's
        set(*it, overdriveRules ? n.hd : n.xbox);
    }
    return changed;
}

}  // namespace rerun::pita

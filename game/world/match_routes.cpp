#include "world/match_layout.h"
#include "world/match_routes.h"

#include <algorithm>
#include <bit>
#include <ranges>

#include "funcs/path.h"
#include "io/text.h"
#include "world/state_hash.h"
#include "world/world.h"

namespace rerun::world {
namespace {

// The PS2 exporter rounded some components differently. Also, one JG2
// gate moved and its neighbour turned. Count differences in the stored
// float words so the curves agree down to the low bit.
float shifted(float value, int delta) {
    return std::bit_cast<float>(std::bit_cast<uint32_t>(value) + static_cast<uint32_t>(delta));
}

void gate(Pack& pack, size_t i, uint64_t before, int w, int x, int y, int z, int dx = 0, int dy = 0) {
    if (i >= pack.funcs.size()) return;
    auto* point = as<CheckPoint>(pack.funcs[i].get());
    if (!point) return;
    auto& place = point->shared->place;
    StateHash h;
    h.add(place);
    if (h.value() != before) return;
    auto& q = place.turn;
    q = {shifted(q.w.value(), w), shifted(q.x.value(), x), shifted(q.y.value(), y), shifted(q.z.value(), z)};
    place.position.x += dx;
    place.position.y += dy;
}

void length(Pack& pack, size_t i, uint64_t before, int delta) {
    if (i >= pack.funcs.size()) return;
    auto* path = as<Path>(pack.funcs[i].get());
    if (!path) return;
    StateHash h;
    h.add(path->shared->place);
    h.add(path->length);
    if (h.value() == before) path->length = shifted(path->length, delta);
}

// The two intermediate points count only on the lap course.
void mandatory(Pack& pack, size_t i, uint64_t before, bool overdrive) {
    if (i >= pack.funcs.size()) return;
    auto* point = as<CheckPoint>(pack.funcs[i].get());
    if (!point) return;
    StateHash h;
    h.add(point->shared->place);
    if (h.value() == before) static_cast<SharedCheckPoint&>(*point->shared).flags[0] = overdrive;
}

struct Move {
    int position[3], turn[4];
};

void movePoint(CheckPoint& point, const Move& change, bool later) {
    auto& pose = point.shared->place;
    const auto move = [later](physics::f32 v, int by) { return shifted(v.value(), later ? by : -by); };
    for (int j = 0; j < 3; ++j) pose.position[j] = move(pose.position[j], change.position[j]);
    auto& q = pose.turn;
    const auto& d = change.turn;
    q = {move(q.w, d[0]), move(q.x, d[1]), move(q.y, d[2]), move(q.z, d[3])};
}

// A change to the same graph. Apply the PS2-to-HD differences first,
// then the HD-to-Xbox differences if playing by the original rules.
struct PointChange { size_t index; Move change; };
struct LengthChange { size_t index; int change; };

void adjustCourse(const std::vector<CheckPoint*>& points, const std::vector<Path*>& links,
                  std::span<const PointChange> turns, std::span<const LengthChange> lengths, bool forward) {
    for (const auto& turn : turns) movePoint(*points.at(turn.index), turn.change, forward);
    for (const auto& length : lengths) {
        auto& value = links.at(length.index)->length;
        value = shifted(value, forward ? length.change : -length.change);
    }
}

// The PS2 side roads in DS2 bypass two junctions, and the later race
// has an extra bend. Reuse the factory and frame of a nearby function.
template<class T, class Shared>
T* extend(Pack& pack, T& like) {
    Ref<Shared> data = new Shared(pack.world);
    data->made = like.shared->made;
    Ref<T> f = new T(pack.world);
    f->shared = data;
    f->frame = like.frame;
    pack.funcs.push_back(f);
    return f.get();
}

// In Gate Relay the three-way circuit becomes two pairs, each
// with a separate camera bend in each direction. The fourth camera
// can share its model with the first, but needs private points.
void lapCamera(Pack& pack, size_t id) {
    struct Shot {
        physics::Pose point[3];
        float length[2];
    };
    constexpr Shot shots[] = {
        {{
            {{151.182007, -266.768005, 8}, {0.172921985, 0.0725878775, -0.0127798552, 0.98217392}},
            {{50, -230, 24}, {0.27933985, 0.00263142935, -0.000765540288, 0.960188389}},
            {{-2.78999996, -168.897003, 9}, {0.414325923, -0.0833898708, 0.0381564982, 0.905496716}},
        }, {2.56053233f, 2.00608182f}},
        {{
            {{-299.946075, -206.674271, 5.73975372}, {0.855475605, 0.031373024, -0.0521902591, 0.514250398}},
            {{-230, -75, 24}, {0.914942265, -0.00705624139, 0.0160118248, 0.403205335}},
            {{-153.071976, -46.0229301, -1.88124084}, {0.972403228, -0.027215587, 0.149459153, 0.177068606}},
        }, {3.59197354f, 2.26976943f}},
        {{
            {{-2.78999996, -168.897003, 9}, {0.980430424, -0.014995601, -0.0825544819, -0.178090155}},
            {{80, -200, 24}, {0.960188389, 0.00076554023, 0.00263142935, -0.27933979}},
            {{151.182007, -266.768005, 8}, {0.9268139, 0.0298551172, 0.0754682869, -0.366645962}},
        }, {2.11962819f, 2.31078601f}},
        {{
            {{-153.071976, -46.0229301, -1.88124084}, {-0.428445488, 0.148292318, 0.0715129897, 0.888442338}},
            {{-200, -105, 24}, {-0.403205305, 0.0160118248, 0.00705623999, 0.914942265}},
            {{-299.946075, -206.674271, 5.73975372}, {-0.385855377, -0.058698833, -0.0246090982, 0.920361102}},
        }, {1.91099203f, 3.24330068f}},
    };
    const auto& shot = shots[id];
    const auto old = std::move(pack.funcs);
    pack.funcs.clear();
    auto* point = as<CheckPoint>(old.at(0).get());
    auto* road = as<Path>(old.at(4).get());
    if (!point || !road) throw FormatError("unexpected pod camera");
    CheckPoint* previous = nullptr;
    for (size_t i = 0; i < 3; ++i) {
        auto* next = extend<CheckPoint, SharedCheckPoint>(pack, *point);
        auto& g = static_cast<SharedCheckPoint&>(*next->shared);
        g.name = i == 0 ? "c00" : i == 1 ? "c1" : "c2";
        g.place = shot.point[i];
        g.halfWidth = 4;
        g.free = 2;
        g.height = 8;
        g.pull = 0.75f;
        g.flags = {1, 0, 0, 127};
        if (previous) {
            auto* link = extend<Path, SharedPath>(pack, *road);
            link->from = previous;
            link->to = next;
            link->length = shot.length[i - 1];
            link->along = id == 1 && i == 1 ? 240.188477f : 64;
            link->number1f = 2;
            auto& data = static_cast<SharedPath&>(*link->shared);
            data.cost = 100;
            data.flags = {0, 3, 0, 0};
            previous->pathsOut.emplace_back(link);
            next->pathsOut.emplace_back(link);
        }
        previous = next;
    }
    pack.setPlace({}, false);
}

void podCamera(Pack& pack, int id, bool later) {
    const auto layout = pack.shared->data.layout;
    const bool xbox = layout == pita::Layout::Xbox;
    std::vector<CheckPoint*> points;
    std::vector<Path*> links;
    for (const auto& f : pack.funcs) {
        if (auto* c = as<CheckPoint>(f.get())) points.push_back(c);
        if (auto* p = as<Path>(f.get())) links.push_back(p);
    }
    if (points.size() != 4 || links.size() != 3) return;
    if (id == 1) pack.setPlace({later ? physics::V3{} : physics::V3{59, 3013, 51} * 0.03125, {}}, false);
    if (id == 2) pack.setPlace({(later ? physics::V3{2043, -2350, 49} : physics::V3{2044, -2349, 49}) * 0.03125, {}}, false);
    if (id == 0) {
        if (xbox != later) return;
        constexpr PointChange turns[] = {
            {0, {{0, 0, 0}, {655794, -1291974, 1933356, -3075072}}},
            {1, {{-3100810, -656522, 4410864}, {0, -1, 1, 0}}},
            {2, {{0, 0, 0}, {-1960696, 14705108, 7221559, 5692427}}},
            {3, {{2128887364, -1361290, -2130080686}, {-4912416, 14670686, 1038563, 9090478}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 4751954}, {1, -227843}, {2, -1961748},
        };
        adjustCourse(points, links, turns, lengths, later);
        return;
    }
    if (id == 1) {
        if (layout == pita::Layout::Overdrive) {
            constexpr PointChange turns[] = {
                {3, {{0, 0, 0}, {-1, 2, 2, 2}}},
            };
            constexpr LengthChange lengths[] = {
                {1, -1}, {2, -3},
            };
            adjustCourse(points, links, turns, lengths, true);
        }
        if (xbox != later) return;
        constexpr PointChange turns[] = {
            {0, {{15878176, -2090284831, 19043787}, {-21949, -23346143, 3463880, -27934159}}},
            {1, {{-2134197228, -2126689806, 11113633}, {789597, -4982119, 1537974, -5116900}}},
            {2, {{-42932034, 2083285038, 1437277}, {1919717, 9274227, 13601277, -1973125}}},
            {3, {{-1072973, -6154470, 14114352}, {-2139806168, 2146183386, -2138756899, 2144502714}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 8444885}, {1, -3694842}, {2, 3039120},
        };
        adjustCourse(points, links, turns, lengths, later);
        return;
    }
    if (id == 2) {
        if (xbox != later) return;
        constexpr PointChange turns[] = {
            {0, {{0, 0, 0}, {0, 0, 1, 0}}},
            {1, {{0, 0, 0}, {1, 0, 3, 0}}},
            {2, {{0, 0, 0}, {0, 0, -1, 0}}},
            {3, {{0, 0, 0}, {1, 2, 3, 0}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 1896274}, {1, 501312}, {2, 1700172},
        };
        adjustCourse(points, links, turns, lengths, later);
        return;
    }
}

void rocketCourse(Pack& pack, bool later) {
    const auto layout = pack.shared->data.layout;
    const bool xbox = layout == pita::Layout::Xbox;
    std::vector<CheckPoint*> points;
    std::vector<Path*> links;
    for (const auto& f : pack.funcs) {
        if (auto* c = as<CheckPoint>(f.get())) points.push_back(c);
        if (auto* p = as<Path>(f.get())) links.push_back(p);
    }
    if (sameText(pack.shared->name(), "dwSP2CheckpointsFlagShmack")) {
        if (points.size() != 13 || links.size() != 14) return;
        if (layout == pita::Layout::Overdrive) {
            constexpr PointChange turns[] = {
                {3, {{0, 0, 0}, {1, -1, -1, -1}}},
                {6, {{0, 0, 0}, {0, 0, 1, 0}}},
                {7, {{0, 0, 0}, {-1, 0, 2, 1}}},
            };
            constexpr LengthChange lengths[] = {
                {12, 1},
            };
            adjustCourse(points, links, turns, lengths, true);
        }
        if (xbox != later) return;
        constexpr PointChange turns[] = {
            {0, {{0, 0, 0}, {0, -1, -1, 0}}},
            {1, {{0, 0, 0}, {-1, -1, -1, 0}}},
            {3, {{0, 0, 0}, {1, -1, -1, 0}}},
            {4, {{0, 0, 0}, {0, 0, 1, 1}}},
            {5, {{0, 0, 0}, {0, -1, 0, 2}}},
            {6, {{0, 0, 0}, {1, 2, 0, 0}}},
            {7, {{0, 0, 0}, {0, -1, 2, 4}}},
            {8, {{0, 0, 0}, {2, 0, 1, 1}}},
            {9, {{0, 0, 0}, {1, -1, 0, 0}}},
            {11, {{0, 0, 0}, {0, 0, 0, 2}}},
            {12, {{0, 0, 0}, {1, -2, -2, 1}}},
        };
        constexpr LengthChange lengths[] = {
            {12, 1},
        };
        adjustCourse(points, links, turns, lengths, later);
        return;
    }
    if (sameText(pack.shared->name(), "dwSP2UFOCirclePathLow")) {
        if (points.size() != 5 || links.size() != 5) return;
        auto pose = pack.body->place;
        pose.position.z = (later ? -441 : -440) / 32.0;
        pack.setPlace(pose, false);
        if (layout == pita::Layout::Overdrive) {
            constexpr PointChange turns[] = {
                {1, {{0, 0, 0}, {0, 1, 0, 0}}},
                {2, {{0, 0, 0}, {-1, 2, 1, 2}}},
                {3, {{0, 0, 0}, {0, 0, -1, 0}}},
            };
            constexpr LengthChange lengths[] = {
                {0, 1}, {1, 7},
            };
            adjustCourse(points, links, turns, lengths, true);
        }
        if (xbox != later) return;
        constexpr PointChange turns[] = {
            {0, {{0, 0, 0}, {0, 0, 0, 1}}},
            {1, {{0, 0, 0}, {0, 0, 0, 2}}},
            {2, {{0, 0, 0}, {-1, 2, 0, 2}}},
            {3, {{0, 0, 0}, {0, -2, -2, 1}}},
            {4, {{0, 0, 0}, {0, 1, 0, 2}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 2609669}, {1, 403896}, {2, 451906}, {3, 722737}, {4, 3378608},
        };
        adjustCourse(points, links, turns, lengths, later);
        return;
    }
    if (sameText(pack.shared->name(), "dwSP2UFOCirclePathHigh")) {
        if (points.size() != 5 || links.size() != 5) return;
        auto pose = pack.body->place;
        pose.position = (later ? physics::V3{-535, -494, 1819} : physics::V3{-534, -493, 1820}) * 0.03125;
        pack.setPlace(pose, false);
        if (layout == pita::Layout::Overdrive) {
            constexpr PointChange turns[] = {
                {1, {{0, 0, 0}, {1, 0, 0, 0}}},
            };
            adjustCourse(points, links, turns, {}, true);
        }
        if (xbox != later) return;
        constexpr PointChange turns[] = {
            {0, {{90, 0, 0}, {0, 0, 0, 0}}},
            {1, {{0, 0, 0}, {13, -9, 71, -62}}},
            {2, {{-90, -176, 0}, {0, 1, 4, 1}}},
            {3, {{0, 0, 0}, {-160, 42, -118, 6}}},
            {4, {{0, 0, 0}, {-20, -3, -40, 13}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 1082841}, {1, 477315}, {2, 1049211}, {3, 1187273}, {4, 1507984},
        };
        adjustCourse(points, links, turns, lengths, later);
        return;
    }
    if (points.size() != (xbox ? 9u : 14u) || links.size() != (xbox ? 10u : 15u)) return;
    const auto& finish = *points[xbox ? 8 : 0]->shared;
    if (finish.className() != "race_rookie" || finish.place.position.x != (xbox ? -133 : -112.434776f)) return;
    if (layout == pita::Layout::Overdrive) {
        constexpr PointChange turns[] = {
            {0, {{0, 0, 0}, {683595, -488952, 724775, -461172}}},
            {3, {{0, 131072, 0}, {-37278, 15045421, -36814, 15023660}}},
            {7, {{0, 0, 0}, {2135702757, 9785, 2135284911, 17425}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 418549}, {1, -1}, {2, 407487}, {3, 69643}, {6, -343572}, {7, -452123},
            {8, 392067}, {9, -3},
        };
        adjustCourse(points, links, turns, lengths, true);
        for (auto i : {3, 7}) static_cast<SharedCheckPoint&>(*points[i]->shared).halfWidth = 4;
        if (later) return;
    }

    // The two island gates c007 and c001 are now first and fourth.
    constexpr size_t order[] = {7, 10, 8, 6, 9, 13, 4, 2, 0};
    if (!later) {
        const auto lap = points;
        for (size_t i = 0; i < std::size(order); ++i) points[i] = lap[order[i]];
        points.resize(std::size(order));
        links.resize(10);
        std::erase_if(pack.funcs, [&](const Ref<Func>& f) {
            if (auto* c = as<CheckPoint>(f.get())) return std::ranges::find(points, c) == points.end();
            if (auto* p = as<Path>(f.get())) return std::ranges::find(links, p) == links.end();
            return false;
        });
    }
    constexpr PointChange turns[] = {
        {0, {{-2124647298, 18934233, 5348279}, {-48910756, 19661812, -69338793, 40870854}}},
        {1, {{-1834803, 295759, -4159952}, {2134301510, 30732974, 7107992, -2135642746}}},
        {2, {{-28040, -2277687, 8413}, {2244580, -8798756, 2145236233, 2143148605}}},
        {3, {{-288551, -594409, 107509}, {-2129926751, 2121747707, 16383934, -24664359}}},
        {4, {{558473, -570796, 1228951}, {-10909967, -2137401505, 2138602660, 8261161}}},
        {5, {{-418897, -357770, 1969392}, {-729503, 1509070, 472995, 21463}}},
        {6, {{-575855, -11211900, -2431244}, {-2137631418, 13211786, -2123716734, -650953}}},
        {7, {{-2127441984, 5368366, 458735}, {-2096386027, -48722206, 2140889862, 2124055707}}},
        {8, {{-2367845, -2142700811, -2181445}, {-2238982, -1151519574, -1155709176, -2145575439}}},
    };
    constexpr LengthChange lengths[] = {
        {0, -2513233}, {1, 21177101}, {2, 8937426}, {3, 9500977}, {4, -19249465}, {5, 17518929},
        {6, 6702658}, {7, -2144462}, {8, -3723639}, {9, -6725688},
    };
    adjustCourse(points, links, turns, lengths, later);
    if (later) {
        const auto original = points;
        points.assign(14, nullptr);
        for (size_t i = 0; i < original.size(); ++i) points[order[i]] = original[i];
        constexpr physics::Pose bends[] = {
            {{-122.583328, -43.8762512, 24.0087299}, {0.88131094, 0.00262565073, 0.00489734206, -0.472504109}},
            {{71.9840775, -104.627968, 22.4806232}, {0.997533858, 0.000538249849, -0.00769653777, 0.0697615668}},
            {{-69.2834625, 109.401611, 22.6645184}, {-0.29881227, -0.000715624075, -0.000224074785, 0.954311609}},
            {{386.25058, 97.4904099, -17.0642128}, {-0.300183266, 0.0730246678, 0.0230550244, 0.950802743}},
            {{104.003311, 103.10627, 25.7078762}, {0.33096993, 0.00388875464, -0.0013639431, 0.943632305}},
        };
        size_t bend = 0;
        for (auto& point : points) {
            if (point) continue;
            point = extend<CheckPoint, SharedCheckPoint>(pack, *original.front());
            point->shared->place = bends[bend++];
        }
        constexpr float extra[] = {1.39405811f, 1.46928501f, 1.86607838f, 3.46033502f, 3.68020082f};
        for (auto length : extra) {
            auto* path = extend<Path, SharedPath>(pack, *links.front());
            path->number1f = 2;
            path->length = length;
            links.push_back(path);
        }
    }
    constexpr int numbering[] = {7, 8, 9, 10, 11, 6, 12, 5, 13, 0, 1, 2, 4, 3};
    constexpr int widths[] = {18, 8, 12, 8, 12, 6, 8, 20, 8}, free[] = {2, 6, 2, 4, 2, 2, 1, 2, 5};
    constexpr float pull[] = {1, 0.675f, 0.675f, 1.125f, 0.75f, 1, 1, 1, 0.75f};
    for (size_t i = 0; i < points.size(); ++i) {
        auto& g = static_cast<SharedCheckPoint&>(*points[i]->shared);
        const int n = later ? numbering[i] : static_cast<int>(i) - (i > 3);
        g.name = !later && i == 4 ? "c003 ~| " : (n < 10 ? "c00" : "c0") + std::to_string(n);
        const bool gate = later ? i == 0 || i == 3 || i == 7 || i == 8 || i == 10 : i == 1 || i == 8;
        g.halfWidth = later ? (i == 0 ? 8 : 4) : widths[i];
        g.free = later ? (i == 0 ? 6 : 2) : free[i];
        g.height = 8;
        g.pull = later ? 0.75f : pull[i];
        g.flags = {static_cast<uint8_t>(gate), 0, 0, static_cast<uint8_t>(later ? 127 : 0)};
        points[i]->pathsOut.clear();
    }
    constexpr size_t from[] = {0, 1, 2, 3, 3, 4, 5, 6, 7, 8}, to[] = {6, 2, 3, 4, 5, 1, 6, 7, 8, 0};
    constexpr size_t lapFrom[] = {0, 1, 2, 3, 11, 13, 5, 7, 12, 6, 8, 9, 10, 4, 11};
    constexpr size_t lapTo[] = {1, 2, 3, 4, 6, 4, 0, 5, 7, 8, 9, 10, 11, 12, 13};
    for (size_t i = 0; i < links.size(); ++i) {
        auto& link = *links[i];
        link.from = points[later ? lapFrom[i] : from[i]];
        link.to = points[later ? lapTo[i] : to[i]];
        link.along = !later && i == 2 ? 32.3823509f : 64;
        auto& data = static_cast<SharedPath&>(*link.shared);
        data.cost = 100;
        const bool straight = later ? (i >= 3 && i <= 5) || i == 12 || i == 14 : i < 8;
        data.flags = {0, 0, static_cast<uint8_t>(straight), 0};
        link.from->pathsOut.emplace_back(&link);
        link.to->pathsOut.emplace_back(&link);
    }
    // The order of roads at the tunnel fork breaks ties.
    const auto shift = [&](size_t i, size_t by) {
        auto& roads = points[i]->pathsOut;
        std::rotate(roads.begin(), roads.begin() + by, roads.end());
    };
    if (later) {
        for (auto i : {4, 5, 6, 7, 11, 12, 13}) shift(i, 1);
    } else {
        shift(3, 2);
        shift(6, 1);
    }
}

void spaceRace(Pack& pack, bool later) {
    const auto layout = pack.shared->data.layout;
    const bool xbox = layout == pita::Layout::Xbox;
    std::vector<CheckPoint*> points;
    std::vector<Path*> links;
    for (const auto& f : pack.funcs) {
        if (auto* c = as<CheckPoint>(f.get())) points.push_back(c);
        if (auto* p = as<Path>(f.get())) links.push_back(p);
    }
    if (sameText(pack.shared->name(), "jhRingBounceBackPath")) {
        if (points.size() != 7 || links.size() != 7) return;
        if (xbox != later) return;
        constexpr PointChange turns[] = {
            {1, {{0, 0, 0}, {0, 0, -1, -2}}},
            {2, {{0, 0, 0}, {0, -1, 0, -1}}},
            {3, {{0, 0, 0}, {0, 0, 1, 0}}},
            {4, {{0, 0, 0}, {0, 1, 2, 1}}},
            {5, {{0, 0, 0}, {0, 0, 0, 1}}},
            {6, {{0, 0, 0}, {0, 3, 2, 1}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 254741}, {1, 229413}, {2, 271932}, {3, 217064}, {4, 233251}, {5, 377307},
            {6, 336051},
        };
        adjustCourse(points, links, turns, lengths, later);
        return;
    }
    if (sameText(pack.shared->name(), "dwSP1Checkpoints1")) {
        if (points.size() != 7 || links.size() != 9) return;
        if (layout == pita::Layout::Overdrive) {
            constexpr PointChange turns[] = {
                {5, {{0, 0, 0}, {-1, -2, -3, -1}}},
            };
            adjustCourse(points, links, turns, {}, true);
        }
        if (xbox != later) return;
        constexpr PointChange turns[] = {
            {0, {{524288, -786432, 0}, {17208981, -2393764, -2104412329, -109349}}},
            {1, {{-343900, -2817646, -6460272}, {-2363798, 0, 0, 3844630}}},
            {2, {{-1310720, -1835008, 0}, {2565405, -834154, 2634545, -1320581}}},
            {3, {{0, 0, 0}, {-1, 0, 0, 0}}},
            {4, {{0, -361944, 0}, {-255603, 0, 0, 20846654}}},
            {5, {{458752, 393216, 14680064}, {171919, 836148, 1487032, -32532}}},
            {6, {{-196608, -196608, 0}, {0, 0, 0, 0}}},
        };
        constexpr LengthChange lengths[] = {
            {1, 623661}, {2, 282677}, {5, 839267}, {7, 4139921}, {8, -899956},
        };
        adjustCourse(points, links, turns, lengths, later);
        static_cast<SharedCheckPoint&>(*points[0]->shared).halfWidth = later ? 12 : 8;
        auto& fork = static_cast<SharedCheckPoint&>(*points[1]->shared);
        fork.halfWidth = later ? 32 : 48;
        fork.free = later ? 8 : 2;
        static_cast<SharedCheckPoint&>(*points[2]->shared).halfWidth = later ? 24 : 40;
        static_cast<SharedCheckPoint&>(*points[6]->shared).halfWidth = later ? 8 : 12;
        return;
    }
    if (points.size() != (xbox ? 8u : 7u) || links.size() != points.size()) return;
    const auto& finish = *points.front()->shared;
    if (finish.className() != "race_rookie" || finish.place.position.x != (xbox ? -86.8000031f : -88.2778397f)) return;
    if (layout == pita::Layout::Overdrive) {
        constexpr PointChange turns[] = {
            {2, {{0, 0, 0}, {-1, 1, 1, 1}}},
            {3, {{0, 0, 0}, {-1, 0, 0, 0}}},
            {4, {{0, 0, 0}, {0, 0, 0, -2}}},
            {5, {{0, 0, 0}, {1, 1, 0, 0}}},
            {6, {{0, 0, 0}, {-2, 0, 0, -1}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 2}, {3, -3},
        };
        adjustCourse(points, links, turns, lengths, true);
        if (later) return;
    }
    // c000 and c003 carry the two original gate subscriptions.
    // On the lap these become c002 (finish) and c005.
    constexpr size_t order[] = {0, 1, 3, 4, 6, 2, 5};
    if (!later) {
        const auto lap = points;
        for (size_t i = 0; i < lap.size(); ++i) points[i] = lap[order[i]];
    }
    constexpr PointChange turns[] = {
        {0, {{193703, -29294, -2780466}, {-93953, -19529514, -20774703, 1539859}}},
        {1, {{1631417, -3209647, 1849923}, {-40085, -30894755, -31716014, 315759}}},
        {2, {{5743630, -11649299, 5657741}, {-3656264, -2128306590, -2145322941, 14555947}}},
        {3, {{74215, -7833382, 2112657656}, {720150, -998980677, -992244596, -450007}}},
        {4, {{-17281027, 2334720, -8246596}, {2131190826, 997819374, 972308841, 1856698}}},
        {5, {{1913796, -54593500, -1935396}, {6617750, -1179991753, 970421724, -4607040}}},
        {6, {{-7483224, 5788052, 1785920}, {2147149233, -15630220, 2131711837, 56753}}},
    };
    constexpr LengthChange lengths[] = {
        {0, 5731848}, {1, 19344916}, {2, 4512228}, {3, -314334}, {4, 22798654}, {5, 6693687},
        {6, 23031295},
    };
    adjustCourse(points, links, turns, lengths, later);
    if (later) {
        std::erase_if(pack.funcs, [&](const Ref<Func>& f) { return f.get() == points.back() || f.get() == links.back(); });
        const auto original = points;
        points.pop_back();
        links.pop_back();
        for (size_t i = 0; i < points.size(); ++i) points[order[i]] = original[i];
    } else {
        // The original also has a separate road to the scoring platform.
        auto* end = extend<CheckPoint, SharedCheckPoint>(pack, *points.back());
        end->shared->place = {{-296.895996, -202.794006, 6}, {-0.325149298, 0.00514526712, 0.00176913757, 0.945647061}};
        points.push_back(end);
        auto* road = extend<Path, SharedPath>(pack, *links.back());
        road->along = 64;
        road->number1f = 2;
        road->length = 2.87179875f;
        links.push_back(road);
    }
    constexpr int numbering[] = {2, 3, 1, 4, 5, 0, 6};
    constexpr int widths[] = {8, 8, 14, 8, 8, 8, 4, 12};
    for (size_t i = 0; i < points.size(); ++i) {
        auto& g = static_cast<SharedCheckPoint&>(*points[i]->shared);
        g.name = !later && i >= 6 ? "c10" + std::to_string(i - 6) : "c00" + std::to_string(later ? numbering[i] : i);
        const bool gate = later ? i != 3 : i == 0 || i == 3;
        g.halfWidth = later ? (gate ? 8 : 12) : widths[i];
        g.free = later ? (gate ? 6 : 10) : gate ? 8 : 2;
        g.height = 8;
        g.pull = later ? (i == 0 ? 1 : 0.75f) : i == 1 || i == 2 ? 1.25f : 1;
        g.flags = {static_cast<uint8_t>(gate), 0, 0, static_cast<uint8_t>(later ? 127 : 0)};
        points[i]->pathsOut.clear();
    }
    constexpr size_t from[] = {0, 1, 1, 2, 3, 4, 5, 6}, to[] = {1, 2, 5, 3, 4, 2, 0, 7};
    constexpr size_t lapFrom[] = {4, 0, 1, 3, 2, 5, 6}, lapTo[] = {6, 1, 3, 4, 0, 2, 5};
    constexpr int cost[] = {100, 300, 100, 175, 50, 150, 50, 100};
    for (size_t i = 0; i < links.size(); ++i) {
        auto& link = *links[i];
        link.from = points[later ? lapFrom[i] : from[i]];
        link.to = points[later ? lapTo[i] : to[i]];
        auto& data = static_cast<SharedPath&>(*link.shared);
        data.cost = later ? 100 : cost[i];
        data.flags = {0, 0, static_cast<uint8_t>(!later && i != 0 && i != 4 && i != 6), 0};
        link.from->pathsOut.emplace_back(&link);
        link.to->pathsOut.emplace_back(&link);
    }
    if (later) {
        for (auto i : {0, 1, 2, 4, 5, 6}) std::ranges::reverse(points[i]->pathsOut);
    } else {
        for (auto i : {0, 3, 5}) std::ranges::reverse(points[i]->pathsOut);
        auto& fork = points[1]->pathsOut;
        std::rotate(fork.begin(), fork.begin() + 1, fork.end());
        auto& bend = points[2]->pathsOut;
        std::swap(bend[1], bend[2]);
    }
}

// The junkyard lap runs around the outside. The original course
// cuts across the middle with four roads at c004.
void junkyard(Pack& pack, bool later) {
    const auto layout = pack.shared->data.layout;
    const bool xbox = layout == pita::Layout::Xbox;
    std::vector<CheckPoint*> points;
    std::vector<Path*> links;
    for (const auto& f : pack.funcs) {
        if (auto* c = as<CheckPoint>(f.get())) points.push_back(c);
        if (auto* p = as<Path>(f.get())) links.push_back(p);
    }
    if (sameText(pack.shared->name(), "dwDS4CheckPointsFlagShmack0")) {
        if (points.size() != 13 || links.size() != 19 || links[1]->data().cost != 5000) return;
        // The bridge tangent and lookahead use four lengths on HD
        // and six on Xbox. PS2 already uses four.
        if (xbox == later) links[1]->length = later ? 4 : 6;
        if (layout != pita::Layout::Overdrive || later) {
            constexpr LengthChange lengths[] = {{0, 1}, {7, -2}};
            adjustCourse(points, links, {}, lengths, later);
        }
        return;
    }
    if (sameText(pack.shared->name(), "jhWireBridgeBoundaryReboundPath")) {
        if (xbox != later || points.size() != 21 || links.size() != 27) return;
        constexpr LengthChange lengths[] = {
            {0, 6679250}, {1, 6282691}, {2, 996352}, {3, 1272919}, {5, 1030610}, {7, 713679},
            {9, 333974}, {11, 783133}, {12, 528991}, {13, 4913530}, {14, 4053097}, {15, 3649144},
            {16, 3927357}, {17, 2401468}, {18, 935198}, {19, 263319}, {20, 5697050}, {22, 1286515},
            {24, 1926435}, {25, 2962322}, {26, 355554},
        };
        adjustCourse(points, links, {}, lengths, later);
        return;
    }
    if (points.size() != (xbox ? 6u : 17u) || links.size() != (xbox ? 7u : 17u)) return;
    const auto& finish = *points[xbox ? 2 : 0]->shared;
    if (finish.className() != "race_rookie" || finish.place.position.x != (xbox ? -49.8f : -95.003952f)) return;
    if (layout == pita::Layout::Overdrive) {
        constexpr LengthChange lengths[] = {{1, 1}, {2, -2}, {13, 1}};
        adjustCourse(points, links, {}, lengths, true);
        if (later) return;
    }

    // Keep the two original crossings and their subscriptions.
    // The finish becomes c000. The other gate becomes c4.
    constexpr size_t order[] = {8, 15, 0, 13, 6, 5};
    if (!later) {
        const auto lap = points;
        for (size_t i = 0; i < std::size(order); ++i) points[i] = lap[order[i]];
        points.resize(std::size(order));
        links.resize(7);
        std::erase_if(pack.funcs, [&](const Ref<Func>& f) {
            if (auto* c = as<CheckPoint>(f.get())) return std::ranges::find(points, c) == points.end();
            if (auto* p = as<Path>(f.get())) return std::ranges::find(links, p) == links.end();
            return false;
        });
    }
    constexpr PointChange turns[] = {
        {0, {{1912044, -584025, 1336174}, {354898, -44200153, -43364969, -467626}}},
        {1, {{1852104, 4136640, 2115948}, {2146840550, -10673645, 2135452482, 115752}}},
        {2, {{7786195, -17270475, 1202563}, {-3352080, -17875556, 2115890587, -2136963723}}},
        {3, {{-2146558794, 3716560, 57657}, {2099417299, -2135545071, -52746910, 17445235}}},
        {4, {{843949, 17041416, -3232717}, {-2129503627, 2119977027, -1676025, -7600590}}},
        {5, {{-1145436, -12013128, -2235100}, {-167107, 1021007456, -1117899261, 552239}}},
    };
    constexpr LengthChange lengths[] = {
        {0, 676389}, {1, 5677107}, {2, -14074956}, {3, 6441907}, {4, -8107118}, {5, 3811423}, {6, 2189124},
    };
    adjustCourse(points, links, turns, lengths, later);
    if (later) {
        const auto original = points;
        points.assign(17, nullptr);
        for (size_t i = 0; i < original.size(); ++i) points[order[i]] = original[i];
        constexpr physics::Pose bends[] = {
            {{-68.1709824, 60.3091698, -5.04118061}, {0.883015156, 0.000267167663, -0.000502644107, 0.469344109}},
            {{-33.8986244, 72.3268356, -4.99999714}, {0.998231828, -1.50092928e-05, -0.000252064754, -0.0594401024}},
            {{-16.6356087, 54.1499443, -5.01496887}, {0.951484084, -0.00729594612, -0.0226286799, -0.306777835}},
            {{38.8780365, 19.9529648, -0.732758284}, {0.990060627, -0.00788128376, -0.0619108453, -0.126035258}},
            {{109.561371, 91.1067963, 9.09360313}, {0.994986415, 0.000293494115, 0.00292119267, -0.0999669507}},
            {{133.872238, 20.4860153, 8.97657204}, {-0.494763732, -0.0220639054, -0.0125670172, 0.868656456}},
            {{78.0774384, -9.66455078, 3.60864019}, {-0.393054008, -0.0572511032, -0.0245287679, 0.91740346}},
            {{68.928688, -47.6748123, -2.8199048}, {0.611271083, 0.0413414091, 0.0320008136, -0.78969264}},
            {{59.9680481, -79.6086884, -3.97695875}, {-0.348396301, -0.00821473822, -0.00305341417, 0.937306404}},
            {{-41.7009735, -83.4601059, -4.67902184}, {0.188331068, -0.00575696956, 0.00110399106, 0.982088149}},
            {{-87.2966156, -47.3959427, -4.9632678}, {0.438846678, -0.000932542724, 0.0004554427, 0.898561358}},
        };
        size_t bend = 0;
        for (auto& point : points) {
            if (point) continue;
            point = extend<CheckPoint, SharedCheckPoint>(pack, *original.front());
            point->shared->place = bends[bend++];
        }
        constexpr float extra[] = {0.594878674f, 1.11614466f, 1.88452196f, 1.04703891f, 0.885576487f,
                                   1.03612244f, 1.25884485f, 0.786414385f, 0.807763755f, 0.684087574f};
        for (auto length : extra) {
            auto* path = extend<Path, SharedPath>(pack, *links.front());
            path->along = 64;
            path->number1f = 2;
            path->length = length;
            links.push_back(path);
        }
    }
    constexpr int widths[] = {5, 18, 8, 10, 10, 8};
    for (size_t i = 0; i < points.size(); ++i) {
        auto& g = static_cast<SharedCheckPoint&>(*points[i]->shared);
        g.name = later ? (i == 0 ? "c000" : i == 1 ? "c00" : "c" + std::to_string(i - 1)) : "c00" + std::to_string(i);
        const bool narrow = i == 6 || i == 7;
        const bool gate = later ? i == 0 || i == 2 || i == 5 || i == 8 || i == 12 : i == 2 || i == 5;
        g.halfWidth = later ? (narrow ? 6 : 8) : widths[i];
        g.free = later ? (narrow ? 4 : 6) : gate ? 6 : 2;
        g.height = 8;
        g.pull = later || gate ? 0.75f : 1;
        g.flags = {static_cast<uint8_t>(gate), 0, 0, static_cast<uint8_t>(later ? 127 : 0)};
        points[i]->pathsOut.clear();
    }
    constexpr size_t from[] = {0, 1, 1, 2, 4, 4, 5};
    constexpr size_t to[] = {4, 2, 4, 3, 3, 5, 0};
    for (size_t i = 0; i < links.size(); ++i) {
        auto& link = *links[i];
        link.from = points[later ? i : from[i]];
        link.to = points[later ? (i + 1) % points.size() : to[i]];
        auto& data = static_cast<SharedPath&>(*link.shared);
        data.cost = !later && i == 0 ? 75 : !later && i == 6 ? 65 : 100;
        data.flags = {0, 0, static_cast<uint8_t>(later ? i == 8 : i != 3 && i != 6), 0};
        link.from->pathsOut.emplace_back(&link);
        link.to->pathsOut.emplace_back(&link);
    }
    if (!later) {
        std::ranges::reverse(points[0]->pathsOut);
        std::ranges::reverse(points[5]->pathsOut);
        auto& cross = points[4]->pathsOut;
        std::rotate(cross.begin(), cross.end() - 1, cross.end());
    }
}


void crossroads(Pack& pack, std::vector<CheckPoint*>& points, std::vector<Path*>& links) {
    const auto add = [&](size_t i, physics::Pose pose, float width, float free) {
        auto* c = extend<CheckPoint, SharedCheckPoint>(pack, *points[0]);
        auto& g = static_cast<SharedCheckPoint&>(*c->shared);
        g.place = pose;
        g.halfWidth = width;
        g.free = free;
        g.height = 8;
        g.pull = 0.75f;
        g.flags[0] = 1;
        points.insert(points.begin() + i, c);
    };
    add(14, {{-30.1281509, -44.3321609, 2.3429184}, {0.152654573, -0.00212880014, 0.0127385324, 0.98819524}}, 24, 2);
    add(24, {{-14.8729744, 47.9818764, 2.31751251}, {0.912781775, 0.057294853, 0.137512699, -0.380311757}}, 8, 4);
    add(28, {{184, 126, 36}, {1, 0, 0, 0}}, 4, 2);
    add(29, {{193, 115, 43}, {1, 0, 0, 0}}, 4, 2);
    add(30, {{190, 121, 37.75}, {1, 0, 0, 0}}, 4, 2);
    for (size_t i = 0; i < points.size(); ++i) {
        const size_t number = i < 28 ? i : (i - 27) * 100;
        points[i]->shared->name = std::string(number < 10 ? "c00" : number < 100 ? "c0" : "c") + std::to_string(number);
    }
    const auto old = links;
    constexpr size_t order[] = {8, 34, 35, 36, 0, 1, 2, 3, 23, 5, 6, 7, 19, 9, 10, 11, 12, 13,
                                14, 15, 33, 17, 18, 32, 20, 21, 22, 31, 30, 25, 26, 27, 28, 29};
    links.resize(37);
    for (size_t i = 0; i < old.size(); ++i) links[order[i]] = old[i];
    // Split the three roads through the two restored junctions.
    const auto connect = [&](size_t i, size_t from, size_t to, float length) {
        auto* link = extend<Path, SharedPath>(pack, *links[0]);
        links[i] = link;
        auto& data = static_cast<SharedPath&>(*link->shared);
        data.flags[2] = 1;
        data.cost = 100;
        link->along = 64;
        link->number1f = 2;
        link->length = length;
        link->from = points[from];
        link->to = points[to];
    };
    connect(4, 3, 24, 0.928527594f);
    connect(16, 11, 14, 0.931074798f);
    connect(24, 14, 17, 1.23091817f);
    links[8]->to = points[24];
    links[19]->from = points[12];
    links[19]->to = points[14];
    links[23]->from = points[14];
    links[23]->to = points[9];
    const auto junction = [&](size_t i, std::initializer_list<size_t> paths) {
        points[i]->pathsOut.clear();
        for (auto j : paths) points[i]->pathsOut.emplace_back(links[j]);
    };
    junction(3, {1, 3, 4});
    junction(9, {7, 13, 23, 12});
    junction(11, {16, 15, 17, 12, 20});
    junction(14, {16, 24, 19, 23});
    junction(17, {24, 28});
    junction(24, {8, 4});
    constexpr PointChange turns[] = {
        {0, {{0, 0, 0}, {-1, 2, 1, 2}}},
        {2, {{0, 0, 0}, {-67040, 1796902, -603069, 395473}}},
        {3, {{0, 0, 0}, {-4646014, 43880203, 11155398, 20853116}}},
        {6, {{-1835008, -3103777, 0}, {-226648, -4151848, -21708893, 18279590}}},
        {9, {{0, 0, 0}, {1913356, -2147243278, 2138909913, 2119239438}}},
        {11, {{0, 0, 0}, {2129861054, 25416764, 2138495108, 28588000}}},
        {12, {{0, 0, 0}, {-382953, 41279081, -2124586258, -2129368035}}},
        {17, {{3140705, -2291015, -2039072}, {2144119690, 2131040350, -2143833066, 681371}}},
        {21, {{0, 0, 0}, {1645384, 2991573, 6877924, -1142880}}},
    };
    constexpr LengthChange lengths[] = {
        {2, 1990236}, {3, 1}, {7, -1991619}, {8, -7585577}, {19, -5241452}, {23, -6794339},
        {27, 1}, {28, -2752380}, {31, 192457},
    };
    adjustCourse(points, links, turns, lengths, true);
}

void railway(Pack& pack, bool later) {
    const bool ps2 = pack.shared->data.layout == pita::Layout::Overdrive;
    const bool xbox = pack.shared->data.layout == pita::Layout::Xbox;
    std::vector<CheckPoint*> points;
    std::vector<Path*> links;
    for (const auto& f : pack.funcs) {
        if (auto* c = as<CheckPoint>(f.get())) points.push_back(c);
        if (auto* p = as<Path>(f.get()); p && p->from && p->to) links.push_back(p);
    }
    const auto name = pack.shared->name();
    if (sameText(name, "dwBridgeTrainTracks0")) {
        if (points.size() != 4 || links.size() != 3 || points[0]->shared->place.position.x != 304.0f) return;
        if (xbox == later) {
            constexpr PointChange turns[] = {
                {2, {{0, 0, 0}, {0, 2, 1, 0}}},
            };
            constexpr LengthChange lengths[] = {
                {1, 149701},
            };
            adjustCourse(points, links, turns, lengths, later);
        }
        return;
    }
    if (sameText(name, "jhDS2TeleportCameraPath")) {
        if (points.size() != 8 || links.size() != 7 || points[0]->shared->place.position.x != -128.797928f) return;
        constexpr PointChange turns[] = {
            {4, {{0, 0, 0}, {1, 0, 0, 0}}},
        };
        if (ps2) {
            constexpr LengthChange lengths[] = {
                {3, 1},
            };
            adjustCourse(points, links, turns, lengths, true);
        }
        if (xbox == later) {
            constexpr LengthChange lengths[] = {
                {0, 306224}, {1, 428455}, {2, 1309827}, {3, 1004662}, {4, 942418}, {5, 361376},
                {6, 89854},
            };
            adjustCourse(points, links, turns, lengths, later);
        }
        return;
    }
    if (sameText(name, "jhDS2TntShackFusePath")) {
        if (points.size() != 14 || links.size() != 13 || points[0]->shared->place.position.x != 135.14917f) return;
        constexpr PointChange turns[] = {
            {13, {{0, 0, 0}, {1, -1, -1, -1}}},
        };
        if (ps2) {
            adjustCourse(points, links, turns, {}, true);
        }
        if (xbox == later) {
            constexpr LengthChange lengths[] = {
                {0, 46874}, {1, 312748}, {2, 581655}, {3, 399630}, {4, 275530}, {5, 535830},
                {6, 367326}, {7, 1161451}, {8, 581855}, {9, 892982}, {10, 639874}, {11, 637474},
                {12, 142288},
            };
            adjustCourse(points, links, turns, lengths, later);
        }
        return;
    }
    if (sameText(name, "cfDS2CheckPointsFlagShmack0")) {
        if (points.size() != (ps2 ? 26u : 31u) || links.size() != (ps2 ? 34u : 37u) || points[0]->shared->place.position.x != -144.0f) return;
        if (ps2) crossroads(pack, points, links);
        if (xbox == later) {
            constexpr PointChange turns[] = {
                {0, {{0, 0, 0}, {-1, 2, 1, 2}}},
                {3, {{0, 0, 0}, {-1, 1, 1, 1}}},
                {6, {{0, 0, 0}, {-1, 0, 0, 0}}},
                {24, {{0, 0, 0}, {1, -2, -1, -2}}},
            };
            constexpr LengthChange lengths[] = {
                {3, 1}, {27, 1}, {31, 1},
            };
            adjustCourse(points, links, turns, lengths, later);
        }
        return;
    }
    if (points.size() != (xbox ? 13u : 14u) || links.size() != points.size()) return;
    const auto& finish = *points[xbox ? 6 : 0]->shared;
    if (finish.className() != "race_rookie" || finish.place.position.x != (xbox ? -160.0f : -160.2f)) return;
    if (ps2) {
        constexpr PointChange turns[] = {
            {0, {{0, 0, 0}, {-1, 3, 1, 0}}},
            {13, {{0, 0, 0}, {16861801, -572481, 16864970, -823707}}},
        };
        constexpr LengthChange lengths[] = {
            {1, -74130}, {2, -1}, {7, 2}, {13, -2124304},
        };
        adjustCourse(points, links, turns, lengths, true);
        static_cast<SharedCheckPoint&>(*points[13]->shared).pull = 0.5f;
        if (later) return;
    }

    // Work in the original lap order. c006 is the finish, c004 in
    // the later lap. Its extra c000 lies between c013 and c001.
    constexpr size_t order[] = {9, 10, 11, 4, 6, 12, 0, 1, 2, 3, 5, 7, 8, 13};
    constexpr size_t outgoing[] = {9, 10, 13, 12, 0, 2, 11, 3, 4, 5, 6, 7, 8, 1};
    if (!later) {
        const auto lap = points;
        const auto roads = links;
        for (size_t i = 0; i < points.size(); ++i) points[i] = lap[order[i]], links[i] = roads[outgoing[i]];
        links.back()->from = {}, links.back()->to = {};
        std::erase_if(pack.funcs, [&](const Ref<Func>& f) { return f.get() == points.back(); });
        points.pop_back();
        links.pop_back();
    }
    constexpr PointChange turns[] = {
        {0, {{-16182379, -352532, 2141615560}, {5248646, 4226490, 10360830, -783894}}},
        {1, {{2122773838, 2407103, 2128200912}, {-2140428552, 2144588851, -2137772734, 2142511959}}},
        {2, {{2139347136, -2111606, 2110961472}, {28052300, -2122573672, 56907021, 2143567404}}},
        {3, {{-125520, -1924906, 2112240896}, {13629240, -4792461, 9888886, -1119387}}},
        {4, {{-993000, 2259965, 2099211648}, {-7689886, 1052602, -6670602, 422648}}},
        {5, {{570924, 4530954, 2120963408}, {-1226934, -1442829, -3598546, 1236754}}},
        {6, {{13107, -157286, 2129015245}, {-273802, 1002729640, 1019802798, 5316338}}},
        {7, {{-2653207, 6332708, 2111959680}, {-1199223, 2130879069, 2112859139, 17086132}}},
        {8, {{-2137320950, 37202425, 2111435264}, {1077454, -39135677, -551370, -37161785}}},
        {9, {{14131253, 2136959173, 2120247016}, {-1597748, -1002700754, 1129636971, 7545498}}},
        {10, {{267220, -611297, 2131235504}, {-3683449, 18209814, 3954159, 10405263}}},
        {11, {{-655, 0, 2137050318}, {-941301, 4460288, 2231372, 837415}}},
        {12, {{-5017922, 1371437, 2140561280}, {-5196155, -7813308, -13288044, 91808}}},
    };
    constexpr LengthChange lengths[] = {
        {0, 129455}, {1, 13045822}, {2, 7601766}, {3, 3055892}, {4, 6418902}, {5, 8001374},
        {6, 2926603}, {7, 7999142}, {8, 7525573}, {9, 6564240}, {10, 5062710}, {11, 14735644},
        {12, 887358},
    };
    adjustCourse(points, links, turns, lengths, later);
    if (later) {
        auto* point = extend<CheckPoint, SharedCheckPoint>(pack, *points.front());
        point->shared->place = {{-26.2700062, -15.2699127, 3.39543915}, {-0.318956763, -0.000959628029, -0.000322947366, 0.947768748}};
        auto* path = extend<Path, SharedPath>(pack, *links.front());
        path->along = 64;
        path->number1f = 2;
        path->length = 3.90420604f;
        std::rotate(points.begin(), points.begin() + 3, points.end());
        std::rotate(links.begin(), links.begin() + 3, links.end());
        points.insert(points.begin(), point);
        links.insert(links.begin(), path);
    }
    constexpr int widths[] = {12, 10, 7, 10, 10, 10, 8, 8, 6, 8, 8, 8, 12};
    constexpr float pull[] = {0.5f, 1, 0.75f, 0.75f, 1, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 1, 0.5f, 1};
    for (size_t i = 0; i < points.size(); ++i) {
        auto& g = static_cast<SharedCheckPoint&>(*points[i]->shared);
        g.name = (i < 10 ? "c00" : "c0") + std::to_string(i);
        const bool large = later ? i == 0 || i == 4 || i == 6 || i == 9 || i == 12 : i == 6 || i == 11;
        g.halfWidth = later ? (large ? 8 : 4) : static_cast<float>(widths[i]);
        g.free = large ? (later ? 8 : 10) : 2;
        g.height = later ? 8 : large ? 7 : i == 7 ? 5 : 6;
        g.pull = later ? pull[i] : large ? 0.75f : 1;
        g.flags = {static_cast<uint8_t>(large || (later && i == 1)), 0, 0, static_cast<uint8_t>(later ? 127 : 0)};
        auto& path = *links[i];
        path.from = points[i];
        path.to = points[(i + 1) % points.size()];
        auto& data = static_cast<SharedPath&>(*path.shared);
        data.cost = !later && i >= 7 && i <= 9 ? 200 : 100;
        data.flags = {0, 0, static_cast<uint8_t>(later ? i == 2 : i != 12), 0};
        auto& out = points[i]->pathsOut;
        out.clear();
        out.emplace_back(links[i ? i - 1 : links.size() - 1]);
        out.emplace_back(&path);
        if (later ? i == 1 || i == 5 || i == 8 : i != 6 && i != 10) std::swap(out[0], out[1]);
    }
}

void canyon(Pack& pack, bool later, bool race) {
    std::vector<CheckPoint*> points;
    std::vector<Path*> links, spare;
    for (const auto& f : pack.funcs) {
        if (auto* c = as<CheckPoint>(f.get())) points.push_back(c);
        if (auto* p = as<Path>(f.get())) (p->from && p->to ? links : spare).push_back(p);
    }
    const bool ps2 = pack.shared->data.layout == pita::Layout::Overdrive;
    const bool xbox = pack.shared->data.layout == pita::Layout::Xbox;
    const auto gate = [&](size_t i) -> SharedCheckPoint& { return static_cast<SharedCheckPoint&>(*points[i]->shared); };
    const auto path = [&](size_t i) -> SharedPath& { return static_cast<SharedPath&>(*links[i]->shared); };
    if (sameText(pack.shared->name(), "dwds1TornadoPath")) {
        if (points.size() != 15 || links.size() != 15 || points[0]->shared->place.position.x != -37.8307686f) return;
        constexpr PointChange turns[] = {
            {1, {{0, 0, 0}, {1, -1, -1, -1}}},
            {2, {{0, 0, 0}, {-1, 0, 0, 0}}},
            {3, {{0, 0, 0}, {-1, 0, 0, 0}}},
        };
        if (ps2) {
            constexpr LengthChange lengths[] = {
                {0, 2}, {1, -1}, {7, -1}, {9, 1}, {10, -2},
            };
            adjustCourse(points, links, turns, lengths, true);
        }
        if (xbox == later) {
            constexpr LengthChange lengths[] = {
                {0, 1257722}, {1, 4333606}, {2, 169614}, {3, 1692773}, {4, 3692953},
                {5, 2019217}, {6, 8264843}, {7, 353637}, {8, 663802}, {9, 7921196},
                {10, 12721262}, {11, 2752837}, {12, 1397628}, {13, 1293383}, {14, 1422801},
            };
            adjustCourse(points, links, turns, lengths, later);
        }
        return;
    }
    if (!race) {
        if (points.size() != 21 || links.size() != 24 || points[0]->shared->place.position.x != 136.514572f) return;
        if (ps2) {
            constexpr PointChange turns[] = {
                {5, {{0, 0, 0}, {0, 0, 0, 1}}},
                {6, {{0, 0, 0}, {-120283, -4657, -156607, 17814}}},
                {7, {{131072, 131072, 0}, {-3307, 20531, -71273, 1083}}},
                {8, {{0, 0, 0}, {1, 0, 0, 0}}},
                {12, {{0, 0, 0}, {1, 0, 0, 1}}},
            };
            constexpr LengthChange lengths[] = {
                {1, -1}, {3, -1}, {10, 223927}, {12, -153740},
            };
            adjustCourse(points, links, turns, lengths, true);
            gate(7).height = gate(8).height = 8;
            gate(8).halfWidth = 2;
        }
        if (xbox == later) {
            constexpr PointChange turns[] = {
                {7, {{0, 0, 0}, {1257392, 620826, 1091806, -386977}}},
                {8, {{-1048576, -131072, 0}, {0, 0, 0, 0}}},
                {9, {{326552, 12334284, -1675287}, {-1261605, -352935, -1915960, 330237}}},
                {10, {{0, 0, 0}, {937487, 8357674, 10260239, -922655}}},
            };
            constexpr LengthChange lengths[] = {
                {1, -1}, {3, -1}, {12, -1555696}, {13, -1302662}, {14, 2640548},
            };
            adjustCourse(points, links, turns, lengths, later);
            std::swap(gate(11).name, gate(12).name);
            path(12).flags[3] = later ? 0 : 8;
        }
        return;
    }
    if (points.size() != (xbox ? 8u : 5u) || links.size() != points.size() || (!xbox && spare.size() < 3)) return;
    const size_t finish = xbox ? 3 : 0;
    if (gate(finish).className() != "race_rookie" || gate(finish).place.position.x != -50.7000008f) return;
    if (ps2) {
        constexpr PointChange turns[] = {
            {1, {{0, 0, 0}, {0, 0, 0, 1}}},
            {2, {{0, 0, 0}, {0, 0, 0, 1}}},
            {3, {{0, 0, 0}, {1, 0, 1, 0}}},
            {4, {{0, 0, 0}, {1, 0, 0, 0}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 1645152}, {1, 1}, {2, -3},
        };
        adjustCourse(points, links, turns, lengths, true);
        path(0).flags[2] = 0;
        if (later) return;
    }
    // Match the finish and the four common bends in lap order.
    // The three other Xbox bends are c002, c005 and c007.
    constexpr size_t order[] = {3, 4, 6, 0, 1, 2, 5, 7};
    if (later) {
        const auto original = points;
        const auto roads = links;
        for (size_t i = 0; i < points.size(); ++i) points[i] = original[order[i]], links[i] = roads[order[i]];
        for (size_t i = 5; i < 8; ++i) {
            links[i]->from = {}, links[i]->to = {};
            std::erase_if(pack.funcs, [&](const Ref<Func>& f) { return f.get() == points[i]; });
        }
        points.resize(5);
        links.resize(5);
    }
    constexpr PointChange turns[] = {
        {0, {{0, 0, 0}, {56319, -9022615, 52465, -9069210}}},
        {1, {{7430323, -415379, -573952}, {-363774, 0, 0, -1979036287}}},
        {2, {{1001938, -2880432, -2291492}, {2945704, -1021018467, 1133744475, -1430687}}},
        {3, {{-2145598808, 100903, 366952}, {-15435164, 8533586, 2140858911, -2145}}},
        {4, {{6871684, -4770247, -1794572}, {603510, 1122976511, 1132042382, -129603}}},
    };
    constexpr LengthChange lengths[] = {
        {0, 6904789}, {1, 8362902}, {2, 18899336}, {3, 13322856}, {4, 8101783},
    };
    adjustCourse(points, links, turns, lengths, later);
    if (!later) {
        const auto add = [&](physics::Pose pose, float distance) {
            Ref<SharedCheckPoint> shared = new SharedCheckPoint(pack.world);
            shared->made = points[1]->shared->made;
            shared->place = pose;
            Ref<CheckPoint> point = new CheckPoint(pack.world);
            point->shared = shared;
            point->frame = points[1]->frame;
            pack.funcs.push_back(point);
            points.push_back(point.get());
            auto* link = spare.at(points.size() - 6);
            link->length = distance;
            links.push_back(link);
        };
        add({{-117.800003, -15.3000002, 14.7173557}, {0.703520358, 0.0304748751, 0.0302232336, -0.709377825}}, 1.74626207f);
        add({{96.9625854, 18.9879341, 14}, {0.750147343, 0.0302123502, -0.034355294, 0.659686267}}, 1.26735747f);
        add({{54.4903603, 115.306206, 27.7348785}, {0.193645105, 0.0374224521, -0.00739207771, 0.980329812}}, 0.925886691f);
        const auto lap = points;
        const auto roads = links;
        for (size_t i = 0; i < points.size(); ++i) points[order[i]] = lap[i], links[order[i]] = roads[i];
    }
    constexpr std::string_view names[] = {"c000", "c00", "c3", "c5", "c6"};
    constexpr int widths[] = {12, 12, 12, 8, 6, 12, 8, 5};
    for (size_t i = 0; i < points.size(); ++i) {
        auto& g = gate(i);
        g.name = later ? std::string(names[i]) : "c00" + std::to_string(i);
        g.halfWidth = later ? (i == 3 ? 6 : 8) : static_cast<float>(widths[i]);
        g.free = later ? (i < 2 ? 8 : i == 3 ? 4 : 6) : (i == 3 || i == 4 || i == 6 ? 6 : 2);
        g.height = 8;
        g.pull = later && i ? 0.75f : 1;
        g.flags = {static_cast<uint8_t>(later ? i != 3 : i == 3 || i == 6), static_cast<uint8_t>(later ? i == 0 : i == 3 || i == 4),
                   0, static_cast<uint8_t>(later ? 127 : 0)};
        auto& link = *links[i];
        link.from = points[i];
        link.to = points[(i + 1) % points.size()];
        path(i).cost = !later && i == 4 ? 300 : 100;
        path(i).flags = {0, 0, static_cast<uint8_t>(!later && (i == 3 || i == 6)), 0};
        auto& out = points[i]->pathsOut;
        out.clear();
        out.emplace_back(links[i ? i - 1 : links.size() - 1]);
        out.emplace_back(&link);
        if (later ? i == 0 : i == 2 || i == 3 || i == 5 || i == 7) std::swap(out[0], out[1]);
    }
}

// JG3 retains the same path graph. The first bend and the passage
// through the temple change the direction, width and pull of the gates.
void templeCourse(Pack& pack, bool later, bool race) {
    std::vector<CheckPoint*> points;
    std::vector<Path*> links;
    for (const auto& f : pack.funcs) {
        if (auto* c = as<CheckPoint>(f.get())) points.push_back(c);
        if (auto* p = as<Path>(f.get()); p && p->from && p->to) links.push_back(p);
    }
    const bool ps2 = pack.shared->data.layout == pita::Layout::Overdrive;
    if (!race) {
        if (points.size() != 18 || links.size() != 17 || (ps2 && !later)) return;
        if (points[0]->shared->place.position.x != -94) return;
        movePoint(*points[0], {{}, {-1, 0, 0, 0}}, later);
        movePoint(*points[2], {{}, {-1, 2, 2, 2}}, later);
        links.back()->length = shifted(links.back()->length, later ? 2 : -2);
        return;
    }
    if (points.size() != 8 || links.size() != 8 || points[4]->shared->className() != "race_rookie") return;
    if (points[0]->shared->place.position.x != 134 || points[1]->shared->place.position.y != 70) return;
    if (ps2) links[1]->length = shifted(links[1]->length, -1);
    if (ps2 && later) return;
    constexpr Move changes[] = {
        {{}, {5080148, -81604, 5292943, -100794}},
        {{213701, -2683432, -2112000288}, {-676331, 0, 0, 469761}},
        {{0, 0, 8564416}, {0, 0, 0, -2}},
        {{-524288, 0, 0}, {-269252, 0, 0, 19413169}},
        {{-1293410, 707655, -473816}, {-133, 0, 0, 795}},
        {{}, {-1496655, 1970166, -1507417, 1956099}},
    };
    for (size_t i = 0; i < std::size(changes); ++i) movePoint(*points[i + 1], changes[i], later);
    const auto gate = [&](size_t i) -> SharedCheckPoint& { return static_cast<SharedCheckPoint&>(*points[i]->shared); };
    gate(2).halfWidth = later ? 6 : 10;
    gate(2).free = later ? 12 : 8;
    gate(3).free = later ? 6 : 4;
    gate(3).pull = later ? 1.75f : 1.25f;
    gate(6).pull = later ? 0.25f : 0.75f;
    gate(7).pull = later ? 0.75f : 1;
    constexpr int lengths[] = {0, 9198052, -3978367, 0, -1465860, 7731713, 7150944, 1863542};
    for (size_t i = 0; i < links.size(); ++i)
        links[i]->length = shifted(links[i]->length, later ? lengths[i] : -lengths[i]);
    static_cast<SharedPath&>(*links[5]->shared).flags[2] = !later;
}

// JG1 has the same finish and five other checkpoints in both races.
// The lap route adds two turns. The finish keeps its messages and slot.
// Preserve the file's pathsOut order at junctions, including ties.
void ropeCourse(Pack& pack, bool later) {
    std::vector<CheckPoint*> points;
    std::vector<Path*> links;
    for (const auto& f : pack.funcs) {
        if (auto* c = as<CheckPoint>(f.get())) points.push_back(c);
        if (auto* p = as<Path>(f.get()); p && p->from && p->to) links.push_back(p);
    }
    if (points.size() != (later ? 6u : 8u) || links.size() != (later ? 7u : 8u) ||
        points[5]->shared->className() != "race_rookie") return;
    const auto& start = points[0]->shared->place.position;
    if (start.x != -92.8f || start.y != -13 || start.z != 10.78f) return;

    // HD minus Xbox in the stored words, including the sign bit.
    constexpr Move changes[] = {
        {{0, 0, 0}, {2620850, -4065508, 1926028, -3161238}},
        {{-3056574, 2990022, -6315024}, {-20633851, 23348469, -3855771, 7561556}},
        {{-12236813, 2024923, -656882}, {25569, -2128468817, 24807869, 2142730263}},
        {{-9147811, 13414251, -27950306}, {-2133459625, 0, 0, -11485925}},
        {{-1009233, -1146420, -42081792}, {755172, 2144749449, -2146599294, -3521783}},
    };
    for (size_t i = 0; i < std::size(changes); ++i) movePoint(*points[i], changes[i], later);
    auto& bend = static_cast<SharedCheckPoint&>(*points[1]->shared);
    bend.halfWidth = later ? 8 : 16;
    bend.free = later ? 6 : 2;
    bend.pull = later ? 1 : 0.75f;
    bend.flags[0] = later;

    if (later) {
        const auto add = [&](physics::Pose pose, float width, float free, bool required) {
            Ref<SharedCheckPoint> settings = new SharedCheckPoint(pack.world);
            settings->made = points.front()->shared->made;
            settings->place = pose;
            settings->halfWidth = width;
            settings->free = free;
            settings->height = 8;
            settings->pull = 1;
            settings->flags[0] = required;
            Ref<CheckPoint> point = new CheckPoint(pack.world);
            point->shared = settings;
            point->frame = points.front()->frame;
            pack.funcs.push_back(point);
            points.push_back(point.get());
        };
        add({{12.9243088, -46.7089577, -0.16513443}, {-0.163909346, -0.0117651718, -0.00195500324, 0.986403346}}, 24, 2, false);
        add({{110.029381, -52.417038, 8.8673439}, {0.505749464, 0.0142867332, 0.00837719068, -0.86252141}}, 8, 8, true);
        // The original has two more paths with neither end linked.
        for (const auto& f : pack.funcs)
            if (auto* p = as<Path>(f.get()); p && !p->from && !p->to) {
                links.push_back(p);
                break;
            }
        if (links.size() != 8) throw FormatError("JG1 is missing the spare path");
    } else {
        links.back()->from = {}, links.back()->to = {};
        std::erase_if(pack.funcs, [&](const Ref<Func>& f) { return f.get() == points[6] || f.get() == points[7]; });
        points.resize(6);
    }
    constexpr std::string_view names[] = {"c006", "c005", "c007", "c000", "c001", "c002", "c004", "c003"};
    for (size_t i = 0; i < points.size(); ++i) {
        points[i]->shared->name = later ? std::string(names[i]) : "c00" + std::to_string(i);
        static_cast<SharedCheckPoint&>(*points[i]->shared).flags[3] = later ? 127 : 0;
        points[i]->pathsOut.clear();
    }
    struct Link {
        int from, to;
        float length;
        uint32_t cost;
        uint8_t straight;
    };
    constexpr Link lap[] = {
        {0, 2, 1.79924929f, 270, 0}, {1, 0, 2.52818799f, 539, 0}, {2, 3, 0.794499218f, 270, 1},
        {3, 4, 1.94209898f, 241, 0}, {6, 1, 2.47082162f, 161, 0}, {4, 5, 1.11786985f, 241, 0},
        {5, 7, 2.98134995f, 161, 0}, {7, 6, 2.61800432f, 161, 0},
    };
    constexpr Link original[] = {
        {0, 2, 0.656884253f, 100, 1}, {1, 0, 1.59156466f, 100, 1}, {1, 3, 2.47563434f, 100, 1},
        {2, 3, 1.94769979f, 100, 1}, {3, 4, 1.84957337f, 75, 1}, {4, 5, 0.76783663f, 75, 1},
        {5, 3, 1.94363952f, 100, 0},
    };
    const std::span<const Link> course = later ? std::span<const Link>(lap) : std::span<const Link>(original);
    for (size_t i = 0; i < course.size(); ++i) {
        const auto& link = course[i];
        auto& path = *links[i];
        path.from = points[link.from];
        path.to = points[link.to];
        path.length = link.length;
        auto& data = static_cast<SharedPath&>(*path.shared);
        data.cost = link.cost;
        data.flags[0] = i == (later ? 2 : 3);
        data.flags[2] = link.straight;
    }
    const auto join = [&](size_t i, std::initializer_list<size_t> edges) {
        for (const auto edge : edges) points[i]->pathsOut.emplace_back(links[edge]);
    };
    join(0, {1, 0});
    if (later) {
        join(1, {1, 4});
        join(2, {0, 2});
        join(3, {3, 2});
        join(4, {3, 5});
        join(6, {7, 4});
        join(7, {7, 6});
    } else {
        join(1, {1, 2});
        join(2, {0, 3});
        join(3, {4, 3, 2, 6});
        join(4, {4, 5});
    }
    join(5, {5, 6});
}

// The later castle file has a shorter network through the walls.
// Two obsolete lap links are still present, with neither end set.
struct CastlePath { int from, to, cost; uint8_t first, second, third, mask = 0; };
struct CastleJunction { int a = -1, b = -1, c = -1, d = -1; };

void castleLinks(const std::vector<CheckPoint*>& points, const std::vector<Path*>& links,
                 std::span<const CastlePath> roads, std::span<const CastleJunction> joins) {
    for (size_t i = 0; i < links.size(); ++i) {
        auto& link = *links[i];
        const auto& edge = roads[i];
        link.from = edge.from < 0 ? nullptr : points.at(edge.from);
        link.to = edge.to < 0 ? nullptr : points.at(edge.to);
        link.along = 64;
        link.number1f = 2;
        auto& data = static_cast<SharedPath&>(*link.shared);
        data.cost = edge.cost;
        data.flags = {edge.first, edge.second, edge.third, edge.mask};
    }
    for (size_t i = 0; i < points.size(); ++i) {
        auto& list = points[i]->pathsOut;
        list.clear();
        const auto& j = joins[i];
        for (auto k : {j.a, j.b, j.c, j.d})
            if (k >= 0) list.emplace_back(links.at(k));
    }
}

void castle(Pack& pack, bool later, bool race) {
    const auto layout = pack.shared->data.layout;
    const bool xbox = layout == pita::Layout::Xbox;
    std::vector<CheckPoint*> points;
    std::vector<Path*> links;
    for (const auto& f : pack.funcs) {
        if (auto* c = as<CheckPoint>(f.get())) points.push_back(c);
        if (auto* p = as<Path>(f.get())) links.push_back(p);
    }
    const auto shrink = [&](size_t size) {
        while (links.size() > size) {
            auto* last = links.back();
            links.pop_back();
            std::erase_if(pack.funcs, [last](const Ref<Func>& f) { return f.get() == last; });
        }
    };
    if (race) {
        if (points.size() != 7 || links.size() != (xbox ? 7u : 9u) || points[0]->shared->className() != "race_rookie") return;
        if (layout == pita::Layout::Overdrive) {
            constexpr PointChange turns[] = {
                {6, {{0, 0, 0}, {-1, 1, 2, 1}}},
            };
            constexpr LengthChange lengths[] = {
                {7, 1},
            };
            adjustCourse(points, links, turns, lengths, true);
        }
        if (xbox != later) return;
        if (!later) {
            shrink(7);
            std::rotate(points.begin() + 2, points.end() - 1, points.end());
        }
        constexpr PointChange turns[] = {
            {0, {{0, 0, 0}, {3245960, -113894, 3084029, -139525}}},
            {1, {{-1041943, -1004772, -5841404}, {976565, -1127909587, 1017305910, -1323491}}},
            {2, {{-2123816749, -2665752, -14680064}, {-1234278, -2115515587, 16896972, -2133956378}}},
            {5, {{0, 0, 0}, {0, 1, 3, 0}}},
            {6, {{0, 0, 0}, {0, 2, 0, 0}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 1368280}, {1, 10658455}, {2, -2773297}, {3, -5036780}, {5, 916789},
        };
        adjustCourse(points, links, turns, lengths, later);
        if (later) {
            std::rotate(points.begin() + 2, points.begin() + 3, points.end());
            links.push_back(extend<Path, SharedPath>(pack, *links[0]));
            links.back()->length = 0.771758258f;
            links.push_back(extend<Path, SharedPath>(pack, *links[0]));
            links.back()->length = 0.771983385f;
        }
        auto& bend = static_cast<SharedCheckPoint&>(*points[later ? 6 : 2]->shared);
        bend.name = later ? "c003 | " : "c002";
        bend.halfWidth = later ? 8 : 14;
        bend.flags[0] = later;
        static_cast<SharedCheckPoint&>(*points[1]->shared).flags[0] = later;
        static_cast<SharedCheckPoint&>(*points[later ? 2 : 3]->shared).flags[0] = !later;
        constexpr CastlePath oldRoads[] = {
            {0, 1, 100, 0, 0, 0}, {1, 2, 200, 0, 0, 1}, {2, 3, 100, 0, 0, 1}, {3, 4, 100, 0, 0, 0},
            {4, 5, 100, 0, 0, 1}, {5, 6, 100, 0, 0, 0}, {6, 0, 100, 0, 0, 1},
        };
        constexpr CastleJunction oldOrder[] = {
            {6, 0}, {1, 0}, {1, 2}, {2, 3}, {3, 4}, {4, 5},
            {5, 6},
        };
        constexpr CastlePath newRoads[] = {
            {1, 2, 100, 0, 0, 0}, {0, 1, 100, 0, 0, 0}, {-1, -1, 200, 0, 0, 1}, {-1, -1, 100, 0, 0, 1},
            {3, 4, 30, 0, 0, 1}, {4, 5, 50, 0, 0, 0}, {5, 0, 50, 0, 0, 1}, {2, 6, 30, 0, 0, 0},
            {6, 3, 30, 0, 0, 0},
        };
        constexpr CastleJunction newOrder[] = {
            {6, 1}, {0, 1}, {0, 7}, {4, 8}, {4, 5}, {5, 6},
            {7, 8},
        };
        if (later) castleLinks(points, links, newRoads, newOrder);
        else castleLinks(points, links, oldRoads, oldOrder);
        return;
    }
    if (points.size() != (xbox ? 38u : 22u) || links.size() != (xbox ? 45u : 26u)) return;
    if (layout == pita::Layout::Overdrive) {
        constexpr PointChange turns[] = {
            {3, {{0, 0, 0}, {1, -1, 0, -1}}},
            {10, {{0, 0, 0}, {1, 0, 0, 0}}},
            {17, {{0, 0, 0}, {1, -1, -2, -1}}},
            {19, {{0, 0, 0}, {-1, 1, 1, 1}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 2}, {14, -1}, {15, -2},
        };
        adjustCourse(points, links, turns, lengths, true);
    }
    if (xbox != later) return;
    constexpr int missing[] = {3, 4, 8, 9, 10, 11, 13, 14, 16, 22, 24, 27, 28, 29, 31, 37};
    if (later) {
        shrink(26);
        for (auto i : std::ranges::reverse_view(missing)) {
            auto* drop = points[i];
            std::erase_if(pack.funcs, [drop](const Ref<Func>& f) { return f.get() == drop; });
            points.erase(points.begin() + i);
        }
    }
    constexpr PointChange turns[] = {
        {0, {{0, 0, 0}, {9914767, 1478499, 5130229, -33368}}},
        {2, {{0, 0, 0}, {-11267801, 11491635, -2810077, 2917053}}},
        {3, {{0, 0, 0}, {1, -1, 0, -1}}},
        {5, {{0, 0, 0}, {-1477874, 17512763, 20128782, 1314526}}},
        {6, {{-1310720, -786432, 0}, {6722698, -2132558994, -2124939773, -142043}}},
        {7, {{0, 0, 0}, {1881137, 551094, 7279560, -75160}}},
        {8, {{0, 0, 0}, {171841, -49170222, 2129129977, 2125242467}}},
        {9, {{0, 0, 0}, {-1357871, -2142964533, 3617880, 3096276}}},
        {10, {{0, 0, 0}, {1, 0, 0, 0}}},
        {11, {{0, 0, 0}, {939410, 12594320, 14547668, -925476}}},
        {12, {{0, 0, 0}, {1009800, -2142447064, 10856539, -11681323}}},
        {13, {{0, 0, 0}, {29400, -3064282, -5386128, -451183}}},
        {14, {{0, -5242880, -1967645462}, {-1527531, -31111229, -2961282, 1698899}}},
        {16, {{-131072, 2110447934, 163204072}, {46747, -2135309191, 9675601, -7955884}}},
        {17, {{0, 0, 0}, {-139087, 3382550, 2140665063, 3677377}}},
        {19, {{0, 0, 0}, {-2367278, -2134927675, -2144683932, -2093500186}}},
        {20, {{0, 0, 0}, {-300168, 1165591, -55178, 295786}}},
        {21, {{-131072, 1572864, 0}, {-1393907, 41627321, -1874930, 42595650}}},
    };
    constexpr LengthChange lengths[] = {
        {0, -13217213}, {1, -967217}, {2, -1995575}, {3, -2125056}, {4, 12240461}, {5, 3705823},
        {6, -2590553}, {7, 2835990}, {8, 8922889}, {9, -4455087}, {10, -2228814}, {11, -546330},
        {12, 5520425}, {13, 3231860}, {14, 8663690}, {15, 37660530}, {16, -12499167}, {17, 2883427},
        {18, -2953028}, {19, 271262}, {20, -3786842}, {21, -13790654}, {22, -4387314}, {23, 852359},
        {24, 9737678}, {25, 5402552},
    };
    adjustCourse(points, links, turns, lengths, later);
    auto& north = static_cast<SharedCheckPoint&>(*points[6]->shared);
    north.halfWidth = later ? 36 : 32;
    north.free = later ? 8 : 2;
    auto& south = static_cast<SharedCheckPoint&>(*points[21]->shared);
    south.halfWidth = later ? 16 : 12;
    south.free = later ? 4 : 2;
    if (!later) {
        struct Extra { physics::Pose pose; float width, free, height, pull; };
        constexpr Extra extra[] = {
            {{{39.6487122, 8.02370739, 0.0739622712}, {0.99721241, 0.00217596604, -0.0322708078, 0.0672403425}}, 1, 2, 2, 0.5f},
            {{{-7.11703682, 14.6402721, 0.0739553347}, {0.795911849, -0.00198917137, -0.00261512329, -0.605403602}}, 1, 2, 1, 0.5f},
            {{{69, 12, 1.99300003}, {0.996374667, 0.0171381142, -0.0165591687, -0.0816672891}}, 4, 2, 3, 1.5f},
            {{{15.5045166, 16.3466797, 1.99999964}, {0.91235733, 0.0240167789, -0.0155185917, 0.408394933}}, 2, 2, 8, 0.75f},
            {{{-69.4396439, -41.7864609, 0.875}, {0.417876691, 0.0162327345, 0.0473912731, 0.907121658}}, 6, 2, 2, 0.5f},
            {{{24.6279411, 14.30194, 2.00000048}, {0.78752172, 0.029849112, -0.142594621, 0.598819971}}, 3, 2, 8, 0.75f},
            {{{-85.8170853, 2.98122787, 0.795410156}, {0.791479886, 0.0410433374, 0.0050374805, 0.609794736}}, 6, 2, 2, 0.5f},
            {{{22.0157471, 41.4774933, 9.00000191}, {0.625163257, 0.0259718057, -0.0306158569, 0.779460728}}, 1.5f, 2, 8, 0.75f},
            {{{-67.7702103, 56.8869247, 6}, {0.758056223, 0.0551515073, 0.0646552444, -0.646628737}}, 6, 2, 2, 0.5f},
            {{{-78.8936386, 38.2162018, 2.7175293}, {0.530975521, -0.0242244788, -0.00902266335, -0.846992731}}, 3, 2, 2, 0.5f},
            {{{-85.7439651, 19.7362957, 8.0916748}, {0.583949685, -0.023459686, -0.0144418245, -0.811322153}}, 3, 2, 2, 0.5f},
            {{{-48.7139473, -40.3665733, 1.375}, {-0.123585053, -0.001745507, 0.00562602002, 0.992316484}}, 4, 2, 2, 0.5f},
            {{{0.460755348, -12.7144995, 0.260486037}, {0.930490673, -0.0482885502, -0.0422815867, 0.3606489}}, 2, 2, 8, 0.125f},
            {{{-92.0609741, -1.12588692, 5}, {0.779963017, -0.0133709637, 0.0311422683, -0.624907315}}, 3, 2, 2, 0.675000012f},
            {{{-68.8879547, -56.0343628, 5.61669922}, {0.93573457, -0.0349196829, -0.0152070131, -0.350642502}}, 3, 2, 2, 0.5f},
            {{{100.087936, -79.9091492, 2}, {-0.186297759, 0.0973548144, 0.0343273766, 0.977055192}}, 3, 2, 2, 0.5f},
        };
        for (size_t i = 0; i < std::size(missing); ++i) {
            auto* point = extend<CheckPoint, SharedCheckPoint>(pack, *points[0]);
            auto& g = static_cast<SharedCheckPoint&>(*point->shared);
            g.place = extra[i].pose;
            g.halfWidth = extra[i].width;
            g.free = extra[i].free;
            g.height = extra[i].height;
            g.pull = extra[i].pull;
            g.flags[0] = 1;
            points.insert(points.begin() + missing[i], point);
        }
        constexpr float extraLengths[] = {
        0.648431301f, 0.612295628f, 1.01317346f, 0.829254925f, 0.638384283f,
        1.15434992f, 1.25044823f, 0.916476071f, 0.585525572f, 0.696489573f,
        0.649384141f, 1.17036808f, 1.58513987f, 0.900942922f, 0.879042447f,
        0.417213768f, 0.484888315f, 0.912924826f, 0.659336388f,
        };
        for (auto value : extraLengths) {
            auto* link = extend<Path, SharedPath>(pack, *links[0]);
            link->length = value;
            links.push_back(link);
        }
    }
    constexpr int names[] = {21, 0, 1, 2, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 17, 18, 16, 5, 19, 20};
    for (size_t i = 0; i < points.size(); ++i) {
        const auto id = later ? names[i] : static_cast<int>(i);
        points[i]->shared->name = (id < 10 ? "c00" : "c0") + std::to_string(id);
    }
    constexpr CastlePath oldRoads[] = {
        {0, 1, 100, 0, 2, 1}, {1, 5, 100, 0, 2, 1}, {2, 6, 100, 0, 2, 1}, {2, 36, 100, 0, 0, 1},
        {2, 37, 100, 0, 2, 1}, {3, 8, 100, 1, 2, 1}, {4, 28, 100, 1, 2, 1}, {5, 26, 100, 1, 2, 1},
        {5, 33, 100, 0, 0, 1, 8}, {6, 26, 100, 0, 2, 1}, {7, 6, 100, 0, 2, 1}, {7, 26, 100, 0, 0, 1},
        {7, 30, 100, 0, 0, 1}, {8, 7, 100, 1, 2, 1}, {8, 25, 100, 0, 2, 1}, {9, 11, 100, 0, 2, 0},
        {10, 13, 100, 0, 2, 1}, {11, 14, 100, 0, 2, 1}, {12, 15, 100, 0, 0, 1}, {12, 25, 100, 0, 2, 1},
        {13, 17, 100, 0, 2, 1}, {14, 20, 100, 1, 2, 1}, {15, 20, 100, 0, 0, 1}, {16, 18, 100, 0, 2, 1},
        {16, 22, 100, 0, 2, 1}, {17, 18, 100, 0, 2, 1}, {17, 21, 100, 0, 2, 1}, {18, 19, 100, 0, 2, 1},
        {19, 20, 100, 0, 0, 1}, {21, 23, 100, 0, 0, 1}, {22, 24, 100, 0, 2, 1}, {23, 26, 100, 0, 0, 1},
        {23, 27, 100, 0, 0, 1}, {23, 28, 100, 0, 0, 1}, {24, 29, 100, 0, 2, 1}, {25, 30, 100, 0, 2, 1},
        {27, 10, 100, 0, 2, 1}, {28, 9, 100, 0, 2, 1, 1}, {29, 31, 100, 0, 2, 1}, {30, 32, 100, 0, 0, 1},
        {31, 34, 100, 0, 2, 1}, {32, 35, 100, 0, 2, 1}, {34, 33, 100, 0, 2, 1}, {35, 36, 100, 0, 2, 1},
        {37, 0, 100, 0, 2, 1},
    };
    constexpr CastleJunction oldOrder[] = {
        {44, 0}, {0, 1}, {3, 4, 2}, {5}, {6}, {1, 8, 7},
        {10, 2, 9}, {12, 11, 10, 13}, {13, 5, 14}, {15, 37}, {36, 16}, {17, 15},
        {18, 19}, {16, 20}, {17, 21}, {18, 22}, {24, 23}, {26, 25, 20},
        {25, 27, 23}, {27, 28}, {22, 21, 28}, {26, 29}, {24, 30}, {29, 31, 32, 33},
        {30, 34}, {35, 19, 14}, {31, 11, 9, 7}, {36, 32}, {37, 6, 33}, {34, 38},
        {12, 35, 39}, {38, 40}, {41, 39}, {42, 8}, {40, 42}, {41, 43},
        {3, 43}, {4, 44},
    };
    constexpr CastlePath newRoads[] = {
        {19, 18, 100, 0, 2, 1}, {17, 20, 100, 0, 2, 1}, {8, 9, 100, 0, 2, 1}, {16, 17, 100, 0, 0, 1},
        {6, 7, 100, 0, 0, 1}, {8, 12, 100, 0, 2, 1}, {20, 21, 100, 0, 2, 1}, {6, 14, 100, 0, 2, 1},
        {13, 15, 100, 0, 0, 1}, {2, 0, 100, 0, 0, 1}, {12, 13, 100, 0, 0, 1}, {10, 11, 100, 0, 0, 1},
        {5, 15, 100, 0, 0, 1}, {19, 12, 100, 1, 2, 1}, {7, 11, 100, 0, 0, 1}, {0, 1, 100, 0, 2, 1},
        {1, 3, 100, 0, 2, 1}, {2, 4, 100, 0, 2, 1}, {2, 21, 100, 0, 0, 1}, {5, 16, 100, 0, 0, 1},
        {9, 10, 100, 0, 2, 1}, {14, 16, 100, 0, 2, 1}, {3, 15, 100, 1, 2, 1}, {3, 18, 100, 0, 0, 1},
        {4, 15, 100, 0, 2, 1}, {5, 4, 100, 0, 2, 1},
    };
    constexpr CastleJunction newOrder[] = {
        {15, 9}, {15, 16}, {18, 17, 9}, {16, 23, 22}, {25, 17, 24}, {19, 12, 25},
        {4, 7}, {4, 14}, {5, 2}, {2, 20}, {20, 11}, {14, 11},
        {5, 10, 13}, {10, 8}, {21, 7}, {8, 12, 24, 22}, {19, 21, 3}, {1, 3},
        {0, 23}, {13, 0}, {1, 6}, {18, 6},
    };
    if (later) castleLinks(points, links, newRoads, newOrder);
    else castleLinks(points, links, oldRoads, oldOrder);
}

void graveyard(Pack& pack, bool later) {
    const auto layout = pack.shared->data.layout;
    const bool xbox = layout == pita::Layout::Xbox;
    std::vector<CheckPoint*> points;
    std::vector<Path*> links;
    for (const auto& f : pack.funcs) {
        if (auto* c = as<CheckPoint>(f.get())) points.push_back(c);
        if (auto* p = as<Path>(f.get())) links.push_back(p);
    }
    if (sameText(pack.shared->name(), "dwTR2CheckPointsFlag0")) {
        if (points.size() != 15 || links.size() != 19 || points[0]->shared->place.position.x != -159.301315f) return;
        if (layout == pita::Layout::Overdrive) {
            constexpr PointChange turns[] = {
                {0, {{0, 0, 0}, {1, -1, -1, -1}}},
                {1, {{0, 0, 0}, {1, -1, -2, -1}}},
                {9, {{0, 0, 0}, {-1, 0, 0, 0}}},
            };
            constexpr LengthChange lengths[] = {
                {3, -1}, {16, -1},
            };
            adjustCourse(points, links, turns, lengths, true);
        }
        if (xbox != later) return;
        constexpr PointChange turns[] = {
            {0, {{0, 0, 0}, {1, -1, -1, -1}}},
            {1, {{0, 0, 0}, {1, -1, -2, -1}}},
            {2, {{0, 0, 0}, {315257, 502376, 194990, -13338}}},
            {5, {{0, 0, 0}, {-313073, -463510, -1103537, 41926}}},
            {8, {{-262144, 0, 0}, {0, 0, 0, 0}}},
            {9, {{0, 0, 0}, {-1, 0, 0, 0}}},
        };
        constexpr LengthChange lengths[] = {
            {3, -1}, {10, -480750}, {13, -311706}, {16, -1},
        };
        adjustCourse(points, links, turns, lengths, later);
        auto& bend = static_cast<SharedCheckPoint&>(*points[8]->shared);
        bend.halfWidth = later ? 28 : 39;
        bend.free = later ? 3 : 2;
        return;
    }
    if (sameText(pack.shared->name(), "jhTR2WispPath")) {
        if (points.size() != 10 || links.size() != 10 || points[0]->shared->place.position.x != 195.578003f) return;
        if (layout == pita::Layout::Overdrive) {
            constexpr PointChange turns[] = {
                {9, {{0, 0, 0}, {1, 0, 0, 0}}},
            };
            constexpr LengthChange lengths[] = {
                {1, -1}, {5, 2}, {9, -1},
            };
            adjustCourse(points, links, turns, lengths, true);
        }
        if (xbox != later) return;
        constexpr PointChange turns[] = {
            {9, {{0, 0, 0}, {1, 0, 0, 0}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 12743431}, {1, 10138914}, {2, 5437680}, {3, 6891959}, {5, 10378422}, {6, 509466},
            {7, 1925437}, {8, 4038458}, {9, -1},
        };
        adjustCourse(points, links, turns, lengths, later);
        return;
    }
    if (points.size() != (xbox ? 9u : 10u) || links.size() != 10 || points[0]->shared->className() != "race_rookie")
        return;
    if (layout == pita::Layout::Overdrive) {
        constexpr PointChange turns[] = {
            {7, {{0, 0, 0}, {0, -1, -2, -1}}},
        };
        constexpr LengthChange lengths[] = {
            {4, -1},
        };
        adjustCourse(points, links, turns, lengths, true);
    }
    if (xbox != later) return;
    // The finish moves to the opposite end. The new lap bypasses
    // the fork and takes two bends through the south side.
    if (!later) {
        auto* last = points.back();
        std::erase_if(pack.funcs, [last](const Ref<Func>& f) { return f.get() == last; });
        points.pop_back();
    }
    constexpr PointChange turns[] = {
        {0, {{-2145144013, -2145701069, 1572864}, {2139934892, 0, 0, 5188082}}},
        {1, {{-2844262, 3093299, -1}, {0, -97, -3, 0}}},
        {2, {{431480, 1897406, 12057232}, {22410, 0, 0, -35913333}}},
        {4, {{2145144013, 2145701069, -1572864}, {-2141498069, 0, 0, -5392330}}},
        {5, {{-3457756, -4368231, 2124243124}, {22476199, -1116318532, 1021903623, -1609790}}},
        {6, {{-2503475, -7942963, 3588224}, {3399560, 1114972434, -1019233230, -647102}}},
        {7, {{-2144521420, -2673869, -2135921368}, {-4177340, 1024452818, -1123914102, -2139844864}}},
        {8, {{2123650734, -2130055252, 2139239044}, {-2145267219, -1027703825, 1148949685, -7048}}},
    };
    constexpr LengthChange lengths[] = {
        {0, 5746201}, {1, -5975552}, {2, -10444575}, {3, 7499673}, {4, -9748283}, {5, 6291456},
        {6, -8970884}, {7, 14044701}, {8, 7854241}, {9, 7961852},
    };
    adjustCourse(points, links, turns, lengths, later);
    if (later) {
        auto* last = extend<CheckPoint, SharedCheckPoint>(pack, *points[1]);
        last->shared->place = {{-100.533096, -67.327179, 0.0816764832}, {0.127927512, 0, 0, 0.991783559}};
        points.push_back(last);
    }
    constexpr int names[] = {5, 2, 3, 4, 1, 6, 7, 0, 8, 9};
    constexpr double original[] = {7.5, 18, 16, 12, 8, 8, 4, 4, 10};
    constexpr double lap[] = {7.5, 10, 8, 12, 8, 4, 4, 10, 18, 8};
    constexpr int open[] = {2, 2, 2, 2, 2, 1, 2, 8, 2};
    constexpr int circuit[] = {2, 2, 6, 2, 6, 2, 8, 2, 2, 6};
    for (size_t i = 0; i < points.size(); ++i) {
        auto& g = static_cast<SharedCheckPoint&>(*points[i]->shared);
        g.name = "c00" + std::to_string(later ? names[i] : i);
        g.halfWidth = later ? lap[i] : original[i];
        g.free = later ? circuit[i] : open[i];
        g.height = 8;
        g.pull = later && (i < 5 || i == 7 || i == 8) ? 1 : 0.75f;
        g.flags[0] = i == 0 || i == 4 || (later && (i == 2 || i == 9));
        g.flags[1] = later ? i == 6 : i == 5 || i == 7;
        points[i]->pathsOut.clear();
    }
    struct Edge { int from, to, cost; uint8_t flag; };
    constexpr Edge roads[] = {
        {0, 1, 100, 0}, {1, 2, 100, 1}, {1, 7, 100, 0}, {1, 8, 50, 1}, {2, 3, 100, 0},
        {3, 4, 100, 0}, {4, 5, 100, 0}, {5, 6, 100, 0}, {6, 7, 100, 1}, {8, 0, 75, 0},
    };
    constexpr Edge loop[] = {
        {0, 5, 100, 0}, {1, 2, 241, 0}, {6, 8, 100, 0}, {2, 3, 280, 0}, {9, 7, 100, 0},
        {4, 1, 100, 0}, {5, 6, 190, 1}, {8, 9, 100, 0}, {3, 0, 100, 0}, {7, 4, 100, 0},
    };
    for (size_t i = 0; i < links.size(); ++i) {
        auto& path = *links[i];
        const auto& e = later ? loop[i] : roads[i];
        path.from = points[e.from];
        path.to = points[e.to];
        path.along = i == (later ? 6u : 8u) ? 108.837776f : 64;
        auto& data = static_cast<SharedPath&>(*path.shared);
        data.cost = e.cost;
        data.flags = {0, 0, e.flag, 0};
    }
    const auto join = [&](size_t i, std::initializer_list<size_t> paths) {
        for (auto j : paths) points[i]->pathsOut.emplace_back(links[j]);
    };
    if (later) {
        join(0, {8, 0});
        join(1, {1, 5});
        join(2, {1, 3});
        join(3, {3, 8});
        join(4, {9, 5});
        join(5, {0, 6});
        join(6, {6, 2});
        join(7, {4, 9});
        join(8, {7, 2});
        join(9, {4, 7});
    } else {
        join(0, {9, 0});
        join(1, {3, 1, 0, 2});
        join(2, {1, 4});
        join(3, {5, 4});
        join(4, {5, 6});
        join(5, {6, 7});
        join(6, {7, 8});
        join(7, {2, 8});
        join(8, {9, 3});
    }
}

void mansionGrid(Pack& pack, std::vector<CheckPoint*>& points, std::vector<Path*>& links, bool later) {
    const auto layout = pack.shared->data.layout;
    const bool xbox = layout == pita::Layout::Xbox;
    if (points.size() != (xbox ? 31u : 22u) || links.size() != 21 || points[0]->shared->place.position.x != -101.900002f) return;
    if (layout == pita::Layout::Overdrive) {
        constexpr PointChange turns[] = {
            {4, {{0, 0, 0}, {1, 0, 0, 0}}},
            {10, {{0, 0, 0}, {-1, 0, 0, 0}}},
        };
        constexpr LengthChange lengths[] = {
            {4, 1}, {17, -1}, {20, 1},
        };
        adjustCourse(points, links, turns, lengths, true);
        if (later) return;
    }
    // The later file leaves out nine isolated points. Every road
    // keeps its endpoints. Apply length changes in the later order.
    constexpr size_t omit[] = {17, 18, 19, 20, 21, 22, 23, 28, 30};
    if (later) {
        for (auto i : omit) if (!points[i]->pathsOut.empty()) return;
        for (auto i : std::ranges::reverse_view(omit)) {
            auto* point = points[i];
            std::erase_if(pack.funcs, [point](const Ref<Func>& f) { return point == f.get(); });
            points.erase(points.begin() + i);
        }
        const auto old = links;
        constexpr size_t order[] = {20, 18, 19, 15, 17, 16, 14, 13, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
        for (size_t i = 0; i < links.size(); ++i) links[i] = old[order[i]];
    }
    constexpr PointChange turns[] = {
        {4, {{0, 0, 0}, {1, 0, 0, 0}}},
        {10, {{0, 0, 0}, {89834, 7975592, -7994903, 167238}}},
        {11, {{0, 0, 0}, {-5306, -2110912163, -2110928543, -5403}}},
        {16, {{0, 0, -1572864}, {0, 0, 0, 0}}},
    };
    constexpr LengthChange lengths[] = {
        {1, 50265}, {4, 1}, {17, -1}, {20, -239528},
    };
    adjustCourse(points, links, turns, lengths, later);
    if (!later) {
        constexpr physics::Pose extra[] = {
            {{140, 61, 3.75}, {1, 0, 0, 0}},
            {{219, -10.9999981, 11.75}, {1, 0, 0, 0}},
            {{184, 126, 35.9999962}, {1, 0, 0, 0}},
            {{193, 115, 42.9999962}, {1, 0, 0, 0}},
            {{158, 147, 39.4999962}, {1, 0, 0, 0}},
            {{190, 121, 37.7499962}, {1, 0, 0, 0}},
            {{163, 140, 45.9999962}, {1, 0, 0, 0}},
            {{149, 158, 27.4999962}, {1, 0, 0, 0}},
            {{136, 160, 27.9999962}, {1, 0, 0, 0}},
        };
        for (size_t j = 0; j < std::size(omit); ++j) {
            auto* point = extend<CheckPoint, SharedCheckPoint>(pack, *points[0]);
            auto& g = static_cast<SharedCheckPoint&>(*point->shared);
            g.place = extra[j];
            g.halfWidth = j == 0 ? 24 : j == 1 ? 32 : j >= 7 ? 8 : 4;
            g.free = 2;
            g.height = 8;
            g.pull = 0.75f;
            g.flags[0] = 1;
            points.insert(points.begin() + omit[j], point);
        }
    }
    constexpr std::string_view names[] = {
        "c003", "c004", "c005", "c007", "c011", "c002", "c010", "c012", "c013", "c014", "c015",
        "c017", "c018", "c000", "c001", "c006", "c016", "c008", "c009", "c800", "c900", "c1100",
    };
    for (size_t i = 0; i < points.size(); ++i) {
        auto& name = points[i]->shared->name;
        size_t id = i > 4 ? i - 1 : i;
        if (later) name = names[i];
        else if (i == 5) name = "c04 | ";
        else name = (id < 10 ? "c0" : "c") + std::to_string(id);
    }
}

void mansion(Pack& pack, bool later) {
    const auto layout = pack.shared->data.layout;
    const bool xbox = layout == pita::Layout::Xbox;
    std::vector<CheckPoint*> points;
    std::vector<Path*> links;
    for (const auto& f : pack.funcs) {
        if (auto* c = as<CheckPoint>(f.get())) points.push_back(c);
        if (auto* p = as<Path>(f.get())) links.push_back(p);
    }
    if (sameText(pack.shared->name(), "cfTR1CheckPointsFlagShmack")) return mansionGrid(pack, points, links, later);
    if (sameText(pack.shared->name(), "jhTR1ReboundPath")) {
        if (points.size() != 21 || links.size() != 26 || points[0]->shared->place.position.x != -92.1599426f) return;
        if (layout == pita::Layout::Overdrive) {
            constexpr LengthChange lengths[] = {
                {18, -1}, {24, 2},
            };
            adjustCourse(points, links, {}, lengths, true);
        }
        if (xbox != later) return;
        constexpr LengthChange lengths[] = {
            {0, 605305}, {1, 2383775}, {2, 1658325}, {3, 6486633}, {5, 303685}, {11, 961900},
            {14, 3273846}, {15, 3898472}, {17, 3439052}, {18, 3773879}, {19, 543046}, {24, 2},
        };
        adjustCourse(points, links, {}, lengths, later);
        return;
    }
    if (points.size() != 10 || links.size() != (xbox ? 12u : 11u) || xbox != later) return;
    const auto& finish = *points[xbox ? 9 : 0]->shared;
    if (finish.className() != "race_rookie" || finish.place.position.x != -118.712997f) return;

    // Keep the finish and far gate. The new third checkpoint
    // counts twice, on the outward and return legs.
    constexpr size_t order[] = {9, 6, 7, 3, 8, 5, 4, 2, 1, 0};
    const auto saved = points;
    for (size_t i = 0; i < points.size(); ++i) {
        if (!later) points[i] = saved[order[i]];
    }
    if (later) {
        auto* last = links.back();
        links.pop_back();
        std::erase_if(pack.funcs, [last](const Ref<Func>& f) { return f.get() == last; });
    }
    constexpr PointChange turns[] = {
        {0, {{-489396, 2141600255, -18919660}, {2020942, -23948384, -21920871, -80105}}},
        {1, {{1036838, -11897406, 846668}, {-2480386, 1120136056, 1112460811, 4178798}}},
        {2, {{-25559, -221285, -517493}, {-3252194, -1172769492, -1188697789, 531314}}},
        {3, {{450456, 70123, 1385208}, {205487862, 2113479967, -1949745988, 2115839493}}},
        {4, {{-494738, -2142830080, -1250318}, {11959487, 17316627, 2131422762, -4100922}}},
        {5, {{2510896, 889297, 438237}, {-2125194655, -45692862, 20655274, 2102796349}}},
        {6, {{4165832, 17046654, 1742046}, {-2131169167, 2133622275, 19048908, -16454367}}},
        {7, {{2127553979, 2143226975, 26043168}, {-2133827694, -2123562987, 52042730, -15344898}}},
        {8, {{-818035, -346308, -1091570176}, {1120430, 17253884, -2124949044, -19047657}}},
    };
    constexpr LengthChange lengths[] = {
        {0, -5552005}, {1, 6769351}, {2, 13365604}, {3, 942150}, {4, 4924832}, {5, 10837455},
        {6, 2139978}, {7, 8901043}, {8, 1448546}, {9, 4550506}, {10, 319459},
    };
    adjustCourse(points, links, turns, lengths, later);
    if (later) {
        for (size_t i = 0; i < points.size(); ++i) points[order[i]] = saved[i];
    } else {
        auto* last = extend<Path, SharedPath>(pack, *links[0]);
        last->number1f = 2;
        last->along = 64;
        last->length = 0.63222146f;
        links.push_back(last);
    }
    constexpr int widths[] = {12, 18, 9, 10, 12, 10, 12, 8, 10, 8};
    constexpr float free[] = {2, 2, 3, 4, 2, 0.5f, 1, 2, 2, 2};
    constexpr int names[] = {5, 2, 3, 8, 6, 7, 9, 0, 1, 4};
    for (size_t i = 0; i < points.size(); ++i) {
        auto& g = static_cast<SharedCheckPoint&>(*points[i]->shared);
        g.name = "c00" + std::to_string(later ? names[i] : i);
        g.halfWidth = later ? (i == 8 ? 6 : 8) : widths[i];
        g.free = later ? (i == 8 ? 4 : i == 9 ? 8 : 6) : free[i];
        g.pull = later && i ? 0.75f : 1;
        g.flags[0] = later ? i == 0 || i == 2 || i == 7 : i == 2 || i == 9;
        g.flags[1] = !later && (i == 3 || i == 5 || i == 6);
        points[i]->pathsOut.clear();
    }
    struct Connection { int from, to, flag; };
    constexpr Connection original[] = {
        {0, 6, 1}, {0, 7, 1}, {0, 8, 1}, {1, 2, 0}, {1, 3, 1}, {2, 4, 0}, {3, 5, 1}, {4, 3, 1}, {5, 6, 1}, {5, 6, 1}, {7, 9, 0}, {9, 8, 0},
    };
    constexpr Connection lap[] = {
        {0, 1, 0}, {8, 3, 1}, {3, 6, 0}, {2, 4, 0}, {4, 5, 0}, {7, 8, 0}, {5, 3, 1}, {1, 2, 0}, {2, 9, 1}, {9, 0, 0}, {6, 7, 0},
    };
    for (size_t i = 0; i < links.size(); ++i) {
        const auto edge = later ? lap[i] : original[i];
        auto& link = *links[i];
        link.from = points[edge.from];
        link.to = points[edge.to];
        auto& data = static_cast<SharedPath&>(*link.shared);
        data.cost = 100;
        data.flags = {0, 0, static_cast<uint8_t>(edge.flag), 0};
    }
    const auto join = [&](size_t i, std::initializer_list<size_t> paths) {
        for (auto j : paths) points[i]->pathsOut.emplace_back(links[j]);
    };
    if (later) {
        join(0, {0, 9});
        join(1, {0, 7});
        join(2, {8, 3, 7});
        join(3, {1, 6, 2});
        join(4, {3, 4});
        join(5, {4, 6});
        join(6, {10, 2});
        join(7, {10, 5});
        join(8, {1, 5});
        join(9, {8, 9});
    } else {
        join(0, {1, 2, 0});
        join(1, {3, 4});
        join(2, {3, 5});
        join(3, {4, 6, 7});
        join(4, {5, 7});
        join(5, {6, 8, 9});
        join(6, {8, 9, 0});
        join(7, {10, 1});
        join(8, {11, 2});
        join(9, {11, 10});
    }
}

void launchRoutes(Pack& pack, bool later) {
    const auto layout = pack.shared->data.layout;
    const bool xbox = layout == pita::Layout::Xbox;
    std::vector<CheckPoint*> points;
    std::vector<Path*> links;
    for (const auto& f : pack.funcs) {
        if (auto* c = as<CheckPoint>(f.get())) points.push_back(c);
        if (auto* p = as<Path>(f.get())) links.push_back(p);
    }
    if (points.size() == 12 && links.size() == 13) {
        if (points[0]->shared->place.position.x != -66.4522705f) return;
        if (layout == pita::Layout::Overdrive) {
            constexpr LengthChange lengths[] = {
                {12, -1},
            };
            adjustCourse(points, links, {}, lengths, true);
        }
        if (xbox != later) return;
        constexpr PointChange turns[] = {
            {0, {{0, 0, 0}, {1271936, -10534836, -2313559, -6901545}}},
            {8, {{0, 0, 0}, {-2702522, -2447101, -4854702, 679261}}},
            {9, {{2893854, 7118966, 453510}, {2135958768, -51885609, -65409332, -2144581498}}},
            {10, {{3689517, 2146376601, -5242882}, {-2181667, -2129944, -5913483, 1481790}}},
            {11, {{3574167, 1921082, 835408}, {4217023, -9915482, -1879498, -2407291}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 724973}, {1, 602454}, {2, 543514}, {3, 1641295}, {4, 907349}, {5, 1073501},
            {6, 1944525}, {7, 3867064}, {8, 7085153}, {9, 2106441}, {10, -890270}, {11, -890270},
            {12, 7032809},
        };
        adjustCourse(points, links, turns, lengths, later);
        return;
    }
    if (points.size() != (xbox ? 4u : 7u) || points.size() != links.size()) return;
    const auto& finish = *points[xbox ? 1 : 0]->shared;
    if (finish.className() != "race_rookie" || finish.place.position.x != (xbox ? 71.9000015f : 0.182137966f)) return;
    if (layout == pita::Layout::Overdrive) {
        constexpr LengthChange lengths[] = {
            {0, -2}, {1, 1}, {5, -1},
        };
        adjustCourse(points, links, {}, lengths, true);
        if (later) return;
    }

    // The first gate still owns the race. The other becomes the
    // third counting gate of the lap, past the launch pad.
    constexpr size_t order[] = {1, 0, 4, 2};
    if (!later) {
        const auto lap = points;
        for (size_t i = 0; i < std::size(order); ++i) points[i] = lap[order[i]];
        points.resize(4);
        links.resize(4);
        std::erase_if(pack.funcs, [&](const Ref<Func>& f) {
            if (auto* c = as<CheckPoint>(f.get())) return std::ranges::find(points, c) == points.end();
            if (auto* p = as<Path>(f.get())) return std::ranges::find(links, p) == links.end();
            return false;
        });
    }
    constexpr PointChange turns[] = {
        {0, {{4964150, -7702299, 2014258436}, {-175926, -114102935, -115247941, 291021}}},
        {1, {{-72698477, -2142307158, 1069820416}, {-2129046228, -63732799, 2134672444, -32609948}}},
        {2, {{27990540, 11154572, 2040510464}, {6151131, 5199957, 18271649, -6268260}}},
        {3, {{10914868, 2127474885, 2132803584}, {-1810791, -1272339830, 880391556, 5926475}}},
    };
    constexpr LengthChange lengths[] = {
        {0, -6372419}, {1, 1117429}, {2, -8636853}, {3, -2245446},
    };
    adjustCourse(points, links, turns, lengths, later);

    if (later) {
        const auto old = points;
        points.assign(7, nullptr);
        for (size_t i = 0; i < old.size(); ++i) points[order[i]] = old[i];
        constexpr physics::Pose bends[] = {
            {{75.864418, -52.5489845, 0.357547313}, {-0.375769347, 0.0182492863, 0.00740150409, 0.926503956}},
            {{-1.48864746, -98.7063599, 5.00004339}, {4.47035617e-08, -0.00171775487, 1.05217666e-11, 0.99999851}},
            {{-95.8392944, -53.8029022, 3.81469727e-05}, {0.324509352, -1.40939136e-07, 4.83528027e-08, 0.945882499}},
        };
        size_t bend = 0;
        for (auto& point : points) {
            if (point) continue;
            point = extend<CheckPoint, SharedCheckPoint>(pack, *old.front());
            point->shared->place = bends[bend++];
        }
        constexpr float extra[] = {2.19313884f, 1.54729557f, 2.57082582f};
        for (auto length : extra) {
            auto* link = extend<Path, SharedPath>(pack, *links.front());
            link->length = length;
            link->number1f = 2;
            links.push_back(link);
        }
    }
    constexpr int numbering[] = {3, 4, 1, 5, 2, 6, 0};
    constexpr int widths[] = {8, 8, 4, 16, 6, 8, 10};
    for (size_t i = 0; i < points.size(); ++i) {
        auto& g = static_cast<SharedCheckPoint&>(*points[i]->shared);
        g.name = "c00" + std::to_string(later ? numbering[i] : i);
        const bool gate = later ? i == 0 || i == 2 || i == 5 : i == 1 || i == 3;
        g.halfWidth = later ? widths[i] : gate ? 8 : 12;
        g.free = later ? widths[i] - 2 : gate ? 8 : 2;
        g.height = 8;
        g.pull = 0.75f;
        g.flags = {static_cast<uint8_t>(gate), 0, 0, static_cast<uint8_t>(later ? 127 : 0)};
        points[i]->pathsOut.clear();
    }
    constexpr size_t from[] = {0, 1, 6, 5, 3, 2, 4}, to[] = {1, 3, 2, 6, 5, 4, 0};
    for (size_t i = 0; i < links.size(); ++i) {
        auto& link = *links[i];
        link.from = points[later ? from[i] : i];
        link.to = points[later ? to[i] : (i + 1) % 4];
        link.along = later ? 64 : i == 1 ? 114.553894f : i == 3 ? 120 : 64;
        auto& data = static_cast<SharedPath&>(*link.shared);
        data.cost = 100;
        data.flags = {static_cast<uint8_t>(later && (i == 3 || i == 4)), 0, 0, 0};
        link.from->pathsOut.emplace_back(&link);
        link.to->pathsOut.emplace_back(&link);
    }
    constexpr int original[] = {0, 1, 3}, lap[] = {3, 4, 5};
    for (auto i : later ? std::span(lap) : std::span(original)) std::ranges::reverse(points[i]->pathsOut);
}

// srSP3CheckpointsFlag replaces the general grid for this event.
// Reuse the Xbox gates and paths. The two courses share sixteen
// positions, fourteen complete links and the flag spawn controller.
void spaceRoutes(Pack& pack, bool xbox, bool later) {
    auto& nodes = pack.funcs;
    if (nodes.size() != (xbox ? 65 : 53)) return;
    // HD instance order. On Xbox 1 to 28 are checkpoints, the rest paths.
    constexpr size_t source[] = {
        0, 32, 2, 3, 4, 5, 59, 7, 60, 9, 10, 11, 37, 54, 14, 45, 16, 17, 18, 19, 20, 21, 22, 23, 24, 47, 61,
        27, 28, 30, 31, 29, 33, 55, 35, 62, 1, 38, 64, 40, 41, 42, 43, 44, 6, 58, 57, 48, 56, 50, 51, 52, 53,
    };
    for (size_t i = 1; i < std::size(source); ++i) {
        Func* f = nodes[xbox ? source[i] : i].get();
        if (source[i] <= 28 ? !as<CheckPoint>(f) : !as<Path>(f)) return;
    }
    const auto gateAt = [&](size_t i) -> SharedCheckPoint& { return static_cast<SharedCheckPoint&>(*nodes[i]->shared); };
    const auto move = [&](size_t i, int w, int x, int y, int z) {
        auto& q = gateAt(i).place.turn;
        q = {shifted(q.w.value(), w), shifted(q.x.value(), x), shifted(q.y.value(), y), shifted(q.z.value(), z)};
    };
    if (!xbox && pack.shared->data.layout == pita::Layout::Overdrive) {
        move(14, -1, 1, 1, 1);
        move(44, -1, 1, 2, 1);
        for (size_t i : {12u, 13u, 37u}) {
            auto& distance = static_cast<Path&>(*nodes[i]).length;
            distance = shifted(distance, i == 13 ? -2 : -1);
        }
        for (const auto& f : nodes)
            if (as<CheckPoint>(f.get())) static_cast<SharedCheckPoint&>(*f->shared).flags[3] = 127;
        if (later) return;
    }
    if (!later) {
        // Put the twenty-two shared points and thirty shared roads
        // back into the original grid. Only six of each are missing.
        std::vector<CheckPoint*> points(28);
        std::vector<Path*> links(36);
        for (size_t i = 1; i < std::size(source); ++i) {
            if (source[i] <= 28) points[source[i] - 1] = as<CheckPoint>(nodes[i].get());
            else links[source[i] - 29] = as<Path>(nodes[i].get());
        }
        for (auto& point : points)
            if (!point) point = extend<CheckPoint, SharedCheckPoint>(pack, *points[1]);
        for (auto& path : links)
            if (!path) {
                path = extend<Path, SharedPath>(pack, *links[3]);
                path->number1f = 2;
                path->along = 64;
            }
        constexpr PointChange back[] = {
            {0, {{-2144583038, -3861941, 40}, {-7059416, -1194212312, 948236424, 12724418}}},
            {1, {{0, 0, 0}, {708907, 2103852981, -4269231, 2108125548}}},
            {2, {{0, 0, 0}, {-857437, -2129891, -2917482, 408234}}},
            {3, {{0, 0, 0}, {2118455084, 2144125266, -61464620, 29852686}}},
            {4, {{0, 0, 0}, {-1216138, 1064077, -564244, 204261}}},
            {5, {{-2146664856, 2127923600, -16}, {984547, -8729654, -6527945, -1226442}}},
            {6, {{6955928, 797582, 16584224}, {-8017930, -1979388867, -2005400340, 18030282}}},
            {9, {{0, 0, 0}, {2728202, -24583575, -18108070, -3395938}}},
            {13, {{0, 0, 0}, {-1, 1, 1, 1}}},
            {16, {{0, 0, 0}, {-2127371339, -13391434, -2141359055, -242278}}},
            {17, {{0, 0, 0}, {1032695, -4320868, 20833, -4260044}}},
            {18, {{2009, -877400, 21}, {0, 0, 0, 0}}},
            {19, {{0, 0, 0}, {-1834363, 9038250, 3567026, 3192806}}},
            {22, {{0, 0, 0}, {5368059, 16169633, 22319451, -1237016}}},
            {23, {{0, 0, 0}, {-3321396, -2131569, -8490905, 2686957}}},
            {26, {{-2135665302, 2135883878, -40}, {-848378, 89299519, 52924927, 34733590}}},
            {27, {{-2084015174, -2124189600, -16777144}, {-24279911, -1184925595, 939095192, -2085697032}}},
        };
        constexpr LengthChange lengths[] = {
            {0, 8423414}, {3, 6544140}, {6, -310832}, {8, -1938413}, {9, -1412221}, {15, -1169717},
            {16, -10223077}, {18, -7732384}, {24, -255117}, {25, 6927628}, {30, 7923480}, {31, 7824860},
            {32, 14804058}, {33, 18817258}, {35, 18066036},
        };
        adjustCourse(points, links, back, lengths, false);
        const auto gate = [&](size_t i) -> SharedCheckPoint& { return static_cast<SharedCheckPoint&>(*points[i]->shared); };
        points[7]->shared->place = {{126.663002, 0.229000092, 5}, {0.5950827, -7.25781248e-08, 5.37413172e-08, 0.803664505}};
        points[11]->shared->place = {{-67.9045486, -37.25243, 35}, {0.987100124, -0.0061282469, 0.155164137, 0.0389857665}};
        points[12]->shared->place = {{7.86000013, -34.8230019, 40}, {0.962213099, 0, 0, 0.272297651}};
        points[14]->shared->place = {{77.6708984, 52.3134346, 35}, {0.903931737, -0.0617210902, 0.13965638, 0.399492294}};
        points[24]->shared->place = {{12.8975582, -7.1659708, 20}, {0.865314364, 0, 0, 0.501229584}};
        points[25]->shared->place = {{-12.7814007, -7.68304729, 20}, {0.482979685, 0, 0, 0.875631571}};
        links[5]->length = 0.768076479f;
        links[7]->length = 1.26155579f;
        links[10]->length = 1.34215689f;
        links[17]->length = 0.690218925f;
        links[20]->length = 0.642216146f;
        links[34]->length = 1.34120166f;
        gate(0).halfWidth = 2;
        gate(3).halfWidth = 6;
        gate(3).free = 2;
        gate(5).halfWidth = 2;
        gate(5).free = 2;
        gate(7).halfWidth = 4;
        gate(7).free = 2;
        gate(7).height = 8;
        gate(7).pull = 0.75f;
        gate(11).halfWidth = 4;
        gate(11).free = 2;
        gate(11).height = 8;
        gate(11).pull = 0.75f;
        gate(12).halfWidth = 4;
        gate(12).free = 2;
        gate(12).height = 8;
        gate(12).pull = 0.75f;
        gate(14).halfWidth = 4;
        gate(14).free = 2;
        gate(14).height = 8;
        gate(14).pull = 0.75f;
        gate(24).halfWidth = 4;
        gate(24).free = 2;
        gate(24).height = 5;
        gate(24).pull = 0.75f;
        gate(25).halfWidth = 4;
        gate(25).free = 2;
        gate(25).height = 5;
        gate(25).pull = 0.75f;
        gate(26).halfWidth = 2;
        gate(26).free = 2;
        gate(27).halfWidth = 4;
        gate(27).free = 2;
        gate(27).height = 5;
        for (size_t i = 0; i < points.size(); ++i) {
            gate(i).name = (i < 10 ? "c00" : "c0") + std::to_string(i);
            gate(i).flags = {1, 0, 0, 0};
            points[i]->pathsOut.clear();
        }
        constexpr uint8_t from[] = {0, 1, 2, 2, 3, 3, 4, 5, 5, 6, 7, 8, 9, 10, 10, 10, 11, 11, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 23, 23, 24, 25, 26, 27};
        constexpr uint8_t to[] = {5, 20, 8, 27, 19, 26, 18, 7, 17, 17, 16, 9, 13, 13, 17, 18, 12, 13, 14, 15, 16, 19, 20, 21, 22, 6, 23, 4, 20, 8, 24, 25, 1, 2, 0, 1};
        for (size_t i = 0; i < links.size(); ++i) {
            auto& link = *links[i];
            link.from = points[from[i]];
            link.to = points[to[i]];
            auto& data = static_cast<SharedPath&>(*link.shared);
            data.cost = 100;
            data.flags = {0, 2, 1, 0};
        }
        const auto path = [&](size_t i) -> SharedPath& { return static_cast<SharedPath&>(*links[i]->shared); };
        for (int i : {6, 9, 11, 12, 19, 21, 23, 24, 25, 27, 28, 29}) path(i).flags[1] = 0;
        for (int i : {4, 8, 16, 18, 20, 22}) path(i).flags[0] = 1;
        for (int i : {0, 5, 7, 10, 16, 17, 18, 20, 34}) path(i).flags[3] = 1;
        const auto join = [&](size_t i, std::initializer_list<size_t> roads) {
            for (const auto road : roads) points[i]->pathsOut.emplace_back(links[road]);
        };
        join(0, {0, 34});
        join(1, {1, 32, 35});
        join(2, {2, 3, 33});
        join(3, {5, 4});
        join(4, {27, 6});
        join(5, {7, 0, 8});
        join(6, {25, 9});
        join(7, {7, 10});
        join(8, {29, 11, 2});
        join(9, {11, 12});
        join(10, {13, 14, 15});
        join(11, {16, 17});
        join(12, {18, 16});
        join(13, {13, 19, 12, 17});
        join(14, {18, 20});
        join(15, {19, 21});
        join(16, {10, 20, 22});
        join(17, {14, 23, 9, 8});
        join(18, {15, 24, 6});
        join(19, {26, 21, 25, 4});
        join(20, {28, 27, 22, 1});
        join(21, {28, 23});
        join(22, {29, 24});
        join(23, {26, 30, 31});
        join(24, {30, 32});
        join(25, {31, 33});
        join(26, {5, 34});
        join(27, {3, 35});
        return;
    }
    std::vector<Ref<Func>> grid;
    grid.reserve(std::size(source));
    for (const auto i : source) grid.push_back(nodes[i]);
    nodes.swap(grid);
    constexpr int numbers[] = {14, 13, 7, 17, 4, 18, 20, 5, 3, 8, 11, 9, 19, 10, 15, 12, 6, 16, 2, 21, 0, 1};
    size_t next = 0;
    for (const auto& f : nodes)
        if (auto* c = as<CheckPoint>(f.get())) {
            const int number = numbers[next++];
            c->shared->name = (number < 10 ? "c00" : "c0") + std::to_string(number);
            static_cast<SharedCheckPoint&>(*c->shared).flags = {1, 0, 0, 127};
            c->pathsOut.clear();
        }
    // Changes to the stored rotations in float words.
    move(2, 708907, 2103852981, -4269231, 2108125548);
    move(3, -857437, -2129891, -2917482, 408234);
    move(4, 2118455084, 2144125266, -61464620, 29852686);
    move(5, -1216138, 1064077, -564244, 204261);
    move(10, 2728202, -24583575, -18108070, -3395938);
    move(14, -1, 1, 1, 1);
    move(17, -2127371339, -13391434, -2141359055, -242278);
    move(18, 1032695, -4320868, 20833, -4260044);
    move(20, -1834363, 9038250, 3567026, 3192806);
    move(23, 5368059, 16169633, 22319451, -1237016);
    move(24, -3321396, -2131569, -8490905, 2686957);
    gateAt(4).halfWidth = 8;
    gateAt(4).free = 7;
    gateAt(7).place.position = {44.5347595, -82.7100677, 3.95398712};
    gateAt(7).place.turn = {0.502418756, -0.0217941292, 0.0126695875, 0.864256799};
    gateAt(19).place.position = {-2.20799994, 70, 2.02999997};
    gateAt(27).place.position = {-82.3108215, 45.939888, 4.99998093};
    gateAt(27).place.turn = {0.949281335, -0.00749049941, 0.0226799063, 0.313519418};
    gateAt(27).halfWidth = 5;
    gateAt(27).free = 4;
    gateAt(28).place.position = {-65.3081512, -104.330376, 5.00003433};
    gateAt(28).place.turn = {0.138196155, -0.000213117877, 2.97374063e-05, 0.990404844};
    gateAt(28).halfWidth = 6;
    gateAt(28).height = 8;
    gateAt(28).free = 5;
    gateAt(36).place.position = {-111.700523, -63.2087555, 5.00001907};
    gateAt(36).place.turn = {0.53530395, -0.000100024336, 6.33905292e-05, 0.844659507};
    gateAt(36).halfWidth = 3;
    gateAt(44).place.position = {-120.888962, 12.1262169, 4.99999237};
    gateAt(44).place.turn = {0.808690608, -0.00434748922, 0.0059772986, 0.588187814};
    gateAt(44).halfWidth = 6;
    gateAt(44).free = 5;

    const auto point = [&](size_t i) { return static_cast<CheckPoint*>(nodes[i].get()); };
    const auto link = [&](size_t i, size_t from, size_t to, float distance) {
        auto& path = static_cast<Path&>(*nodes[i]);
        path.from = point(from);
        path.to = point(to);
        path.length = distance;
    };
    link(1, 2, 24, 0.570643187f);
    link(6, 24, 3, 0.594193399f);
    link(8, 3, 2, 0.600943625f);
    link(12, 44, 10, 0.890690506f);
    link(13, 7, 4, 0.962758839f);
    link(15, 27, 23, 0.68199271f);
    static_cast<SharedPath&>(*nodes[15]->shared).flags = {1, 2, 1, 0};
    link(25, 36, 14, 1.24244225f);
    static_cast<SharedPath&>(*nodes[25]->shared).flags = {1, 2, 1, 0};
    link(26, 44, 27, 1.0687393f);
    link(31, 36, 44, 1.7230581f);
    static_cast<SharedPath&>(*nodes[31]->shared).flags = {0, 2, 0, 1};
    link(34, 5, 19, 1.19674933f);
    link(35, 4, 28, 1.62765849f);
    static_cast<SharedPath&>(*nodes[35]->shared).flags = {0, 2, 0, 0};
    link(37, 7, 18, 1.07493842f);
    link(38, 28, 36, 1.41015565f);
    static_cast<SharedPath&>(*nodes[38]->shared).flags = {0, 2, 0, 0};
    link(43, 11, 19, 1.53251016f);
    link(52, 19, 23, 1.09139705f);

    // The expansion order breaks ties in the driver's route search.
    const auto join = [&](size_t i, std::initializer_list<size_t> roads) {
        for (const auto road : roads) point(i)->pathsOut.emplace_back(nodes[road].get());
    };
    join(2, {29, 1, 8});
    join(3, {30, 6, 8});
    join(4, {13, 32, 35});
    join(5, {48, 34});
    join(7, {13, 37});
    join(9, {45, 39, 30});
    join(10, {39, 40, 12});
    join(11, {41, 42, 43});
    join(14, {41, 47, 40, 25});
    join(16, {47, 49});
    join(17, {50});
    join(18, {42, 51, 37});
    join(19, {43, 52, 34});
    join(20, {33, 49, 32});
    join(21, {46, 48, 50, 29});
    join(22, {46, 51});
    join(23, {45, 52, 15});
    join(24, {33, 1, 6});
    join(27, {26, 15});
    join(28, {35, 38});
    join(36, {38, 31, 25});
    join(44, {31, 26, 12});
}

}  // namespace

void matchPodCamera(Pack& pack, int id, bool lap, bool later) {
    if (!lap) return podCamera(pack, id, later);
    if (pack.shared->data.layout == pita::Layout::Xbox) return lapCamera(pack, id);
    if (pack.shared->data.layout == pita::Layout::Overdrive && id == 1 && pack.funcs.size() == 5)
        if (auto* last = as<Path>(pack.funcs.back().get())) last->length = shifted(last->length, -1);
}

void matchSpaceFlags(World& world, const pita::Level& file, bool xbox) {
    const bool later = world.setup.rules.overdrive();
    auto& roots = world.level->packs;
    std::vector<Ref<Pack>> flags;
    for (const auto& pack : roots) {
        if (pack->find("rh_flagSpawnController", false)) spaceRoutes(*pack, xbox, later);
        if (sameText(pack->shared->name(), "rhflagSpawnPoint")) flags.push_back(pack);
    }
    if (world.setup.mode != pita::GameMode::Flags || xbox != later) return;
    if (flags.size() != (later ? 16u : 11u)) throw FormatError("unexpected launch site flags");
    constexpr size_t missing[] = {0, 4, 8, 14, 15};
    if (!later && flags.front()->shared->data.layout == pita::Layout::Overdrive) {
        constexpr uint8_t round[] = {1, 0, 3, 3, 2, 3, 0, 1, 1, 3, 3};
        for (size_t i = 0; i < flags.size(); ++i) {
            auto pose = flags[i]->body->place;
            for (int axis = 0; axis < 2; ++axis)
                if (round[i] & (1 << axis)) pose.position[axis] -= 0.03125;
            flags[i]->setPlace(pose, false);
        }
    }
    if (later) {
        for (auto i : missing) std::erase(roots, flags[i]);
    } else {
        constexpr physics::V3 places[] = {
            {920, -3450, 768}, {-2754, -2919, 640}, {-3875, -736, 736}, {846, -2284, 160}, {2345, -2362, 160},
        };
        for (size_t i = 0; i < std::size(missing); ++i) {
            auto p = extraInstance(world, file, flags.front()->shared->data);
            p->setPlace({places[i] * 0.03125, {}}, false);
            flags.insert(flags.begin() + missing[i], p);
        }
        for (auto& p : flags) std::erase(roots, p);
        roots.insert(roots.end(), flags.begin(), flags.end());
    }
    struct Move {
        size_t index;
        int x, y, z;
    };
    constexpr Move moves[] = {
        {1, -1, 0, 0}, {2, 2289, -1295, -256}, {3, -1434, -2220, -416}, {5, -1, -1, 0},
        {6, 0, -1, 0}, {7, -1, -1, 0}, {9, 849, 1873, -128}, {10, -1, 0, 0},
        {11, -1, 0, 0}, {12, -1, -1, 0}, {13, -741, 2860, -128},
    };
    for (const auto& m : moves) {
        auto& flag = *flags[m.index];
        auto pose = flag.body->place;
        pose.position += physics::V3{double(m.x), double(m.y), double(m.z)} * (later ? 0.03125 : -0.03125);
        flag.setPlace(pose, false);
    }
}

void matchRoutes(Pack& pack, bool overdrive) {
    const auto& data = pack.shared->data;
    const bool xbox = data.layout == pita::Layout::Xbox;
    if (xbox && !overdrive) return;
    if (data.layout == pita::Layout::HD && overdrive) return;
    if (sameText(data.name, "cfTR3checkpointsrace0")) return castle(pack, overdrive, true);
    if (sameText(data.name, xbox ? "dwTR3Checkpoints1" : "srTR3Checkpoints1")) return castle(pack, overdrive, false);
    if (sameText(data.name, xbox ? "dwTR2CheckPointsRace1" : "srTR2CheckPointsRace") ||
        sameText(data.name, "dwTR2CheckPointsFlag0") || sameText(data.name, "jhTR2WispPath"))
        return graveyard(pack, overdrive);
    if (sameText(data.name, xbox ? "dwTR1CheckPointsRace0" : "srTR1CheckPointsRace") ||
        sameText(data.name, "cfTR1CheckPointsFlagShmack") || sameText(data.name, "jhTR1ReboundPath"))
        return mansion(pack, overdrive);
    if (sameText(data.name, xbox ? "dwSP3Checkpointsrace0" : "srSP3Checkpointsrace0") ||
        sameText(data.name, xbox ? "jhSP3TeleportCameraPath" : "srSP3TeleportCameraPath"))
        return launchRoutes(pack, overdrive);
    if (sameText(data.name, xbox ? "dwSP2CheckPointsRace1" : "srSP2CheckPointsRace") ||
        sameText(data.name, "dwSP2CheckpointsFlagShmack") || sameText(data.name, "dwSP2UFOCirclePathLow") ||
        sameText(data.name, "dwSP2UFOCirclePathHigh"))
        return rocketCourse(pack, overdrive);
    if (sameText(data.name, xbox ? "dwSP1Checkpoints0" : "srSP1CheckRace") ||
        sameText(data.name, "dwSP1Checkpoints1") || sameText(data.name, "jhRingBounceBackPath"))
        return spaceRace(pack, overdrive);
    if (sameText(data.name, xbox ? "cfDS2CheckPointsRace1" : "srcheckraceDS3") ||
        sameText(data.name, "cfDS2CheckPointsFlagShmack0") || sameText(data.name, "dwBridgeTrainTracks0") ||
        sameText(data.name, "jhDS2TeleportCameraPath") || sameText(data.name, "jhDS2TntShackFusePath"))
        return railway(pack, overdrive);
    if (sameText(data.name, "dwDS1Checkpoints2") || sameText(data.name, "dwds1TornadoPath")) return canyon(pack, overdrive, false);
    if (sameText(data.name, xbox ? "dwDS1checkpointsrace0" : "srDS1checkpointsrace")) return canyon(pack, overdrive, true);
    if (sameText(data.name, "dwJG3CheckpointsRace0")) return templeCourse(pack, overdrive, true);
    if (sameText(data.name, "cfJG3CheckpointsFlagShmack0")) return templeCourse(pack, overdrive, false);
    if (sameText(data.name, xbox ? "cfDS4CheckPointsRace0" : "srDS4CheckPointsRace") ||
        sameText(data.name, "dwDS4CheckPointsFlagShmack0") || sameText(data.name, "jhWireBridgeBoundaryReboundPath"))
        return junkyard(pack, overdrive);
    if (sameText(data.name, xbox ? "cfJG1CheckpointsRace0" : "srJG1CheckpointsRace")) {
        if (xbox == overdrive) ropeCourse(pack, overdrive);
        return;
    }
    if (sameText(data.name, "dwJG1CheckpointsFlagShmack")) {
        if (xbox) {
            gate(pack, 2, 0x89eb9f905659a85eULL, 0, 0, 0, -1);
            gate(pack, 7, 0xab3af6eee335e324ULL, -1, 0, 0, 0);
            gate(pack, 11, 0xc7f1c1c61181c5dcULL, 0, 0, 0, -2);
        } else if (!overdrive) {
            gate(pack, 2, 0xd3b55b987bddbd5bULL, 0, 0, 0, 1);
            gate(pack, 7, 0x9cb5b4912357f903ULL, 1, 0, 0, 0);
            gate(pack, 11, 0x973a81ba86191fbeULL, 0, 0, 0, 2);
        }
        return;
    }
    if (sameText(data.name, "jhJG2Checkpoints0")) {
        if (!overdrive) {
            // The PS2 file already has the Xbox values here.
            gate(pack, 10, 0x3ca14d8d3a8378ddULL, 1, -1, -1, -1);
            gate(pack, 12, 0xb0522d8789e04d74ULL, -1, 0, 0, 0);
            gate(pack, 21, 0x9548d029e6faafbeULL, 1, -2, -1, -1);
            gate(pack, 23, 0x71de2a259a147b8bULL, 1, -2, -2, -2);
            length(pack, 67, 0xa283981bec229291ULL, -1);
            return;
        }
        gate(pack, 10, 0x05ec573fba935391ULL, -1, 1, 1, 1);
        gate(pack, 12, 0x9604f34b397cc3d7ULL, 1, 0, 0, 0);
        gate(pack, 21, 0xb99729d75454f0c3ULL, -1, 2, 1, 1);
        gate(pack, 23, 0xd9dd10b0dd64e7caULL, -1, 2, 2, 2);
        length(pack, 67, 0x43aea20e10c55740ULL, 1);
        return;
    }
    if (!sameText(data.name, xbox ? "cfJG2CheckpointsRace0" : "srJG2CheckpointsRace")) return;
    if (data.layout == pita::Layout::Overdrive) {
        gate(pack, 2, 0x4976ef824c369834ULL, 2768302, -12996, 2884837, -32397);
        gate(pack, 3, 0xdbab73d75d1c7b7aULL, -1, 0, 0, 0, 1, 5);
        gate(pack, 4, 0x24fcadc172cfc647ULL, 1, -1, -1, -1);
        length(pack, 11, 0x380ddbacc05b7c86ULL, 164240);
        length(pack, 12, 0x7a6beb14b5b196d7ULL, 438358);
        length(pack, 16, 0x679b16d15ed460deULL, 1);
        length(pack, 17, 0x4e0f4deab49c668eULL, 2);
    }
    mandatory(pack, 3, 0x2bebe442b2a5b283ULL, overdrive);
    mandatory(pack, 6, 0x08de2519d5cd16bfULL, overdrive);
    if (xbox) {
        gate(pack, 4, 0x24fcadc172cfc647ULL, 1, -1, -1, -1);
        length(pack, 12, 0x0e8b7a3b86d0390aULL, 874744);
        length(pack, 13, 0x615482470433f343ULL, 1376278);
        length(pack, 16, 0x10a98918a455b863ULL, 862017);
        length(pack, 17, 0x401d37984e65c95cULL, -80283);
    } else if (!overdrive) {
        gate(pack, 4, 0x09d4e6adc36ce56bULL, -1, 1, 1, 1);
        length(pack, 12, 0xc1c358734631d89aULL, -874744);
        length(pack, 13, 0x14f46664054d18acULL, -1376278);
        length(pack, 16, 0xb0da62de9cda95dfULL, -862017);
        length(pack, 17, 0xc520d5f668298d84ULL, 80283);
    }
}

}  // namespace rerun::world

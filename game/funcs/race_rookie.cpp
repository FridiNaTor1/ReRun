// Gate Relay (0x82580): two gates of the arena that all cars drive to in turn, back and forth. Itself the first of them; the other is found along the paths.
// Overdrive's race (PS2 0x1f5a20) goes round through all gates of a course that its paths make (0x1c66a0) and counts laps
#include <algorithm>
#include <array>
#include <cmath>

#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "funcs/path.h"
#include "funcs/planner.h"
#include "io/text.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/match_grid.h"
#include "world/way.h"

namespace rerun::world {

// PS2 0x1c66a0: from the first gate on straight ahead, where there is a choice, and rather along paths where it has not been, until it is back.
// A gate that no race goes through only leads on
std::vector<Ref<Path>> raceRoute(CheckPoint& start, std::vector<Ref<CheckPoint>>* gates) {
    constexpr size_t kMostPaths = 64;
    using physics::V3;
    using physics::f32;
    std::vector<Ref<Path>> used;
    V3 ahead = physics::axisX(start.worldPlace().turn);
    CheckPoint* here = &start;
    do {
        if (gates && here->data().flags[0]) gates->emplace_back(here);
        Path* best = nullptr;
        f32 most = 0;
        V3 way;
        for (const Weak<Object>& out : here->pathsOut) {
            auto* path = dynamic_cast<Path*>(out.get());
            if (!path || !path->from || !path->to || path->data().flags[1] || (used.empty() && path->from != here)) continue;
            V3 there = (path->from == here ? path->to : path->from)->worldPoint() - here->worldPoint();
            physics::normalize(there);
            f32 score = 0;
            for (size_t i = used.size(); i-- > 0 && !(score < 0);)
                if (used[i] == path) score = -static_cast<double>(i + 1);
            score = score + 0.375 * (there.x * ahead.x + there.y * ahead.y + there.z * ahead.z);
            if (!best || score > most) best = path, most = score, way = there;
        }
        if (!best || used.size() >= kMostPaths) break;
        used.push_back(best);
        here = best->from == here ? best->to.get() : best->from.get();
        ahead = way;
    } while (here != &start);
    return used;
}

namespace {

using physics::f32;
using physics::V3;

struct Race : CheckPoint, GateKeeper {
    using CheckPoint::CheckPoint;

    struct Racer {
        Ref<Pack> car;
        uint8_t part = 0;   // +4: how far it is on its way to the next gate
        uint32_t gates = 0; // +5: all that it has gone through; the original counts in a byte, PS2: +5 the gates of this lap, +6 laps
        int finished = 0;   // +8: 1 the first
        uint8_t away = 0, hints = 0;
        bool near = false;
        uint32_t done() const { return gates << 8 | part; }
    };
    std::vector<Ref<CheckPoint>> course;  // empty as long as there is no race. +1c is the second of two
    std::vector<Racer> racers;   // +20: the first one first
    bool fresh = false;          // +24: the gates are not known yet
    bool decided = false;        // +25
    int nextFinished = 1;        // +28

    // 0x82240
    void runs(bool on) override {
        if (on) fresh = true;
        else course.clear(), racers.clear();
    }
    // 0x83170. The original also takes a car's gates from an rtm_custom with the number 0, which nothing sends
    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::SetSwitch && static_cast<const SetSwitch&>(message).value == 3) {
            if (!course.empty() && delivery.from && delivery.from->pack) enter(*delivery.from->pack);
            return;
        }
        if (message.kind == MessageKind::Command && static_cast<const Command&>(message).command == 0) {
            for (const auto& car : startingCars(world)) enter(*car);  // HD 0x354dcc
        }
        CheckPoint::receive(message, delivery);
    }
    // 0x822f0
    void enter(Pack& car) {
        if (overdrive() && world.setup.mode != pita::GameMode::Race) return;
        if (find(car)) return;
        if (world.setup.teams()) {  // PS2 0x1f5a20: only the one of each team that races
            const match::Standing* standing = world.standingOf(car);
            if (!standing || !standing->racer) return;
        }
        racers.push_back({&car});
        const std::vector<Ref<Func>> own = car.funcs;
        for (const Ref<Func>& func : own)
            if (dynamic_cast<RaceDriver*>(func.get())) sendSwitch(*func, 1);
        tell();
    }
    const Racer* find(const Pack& car) const {
        const auto it = std::find_if(racers.begin(), racers.end(), [&](const Racer& r) { return r.car == &car; });
        return it == racers.end() ? nullptr : &*it;
    }
    CheckPoint& gateAfter(uint32_t gates) const { return *course[gates % course.size()]; }
    bool overdrive() const { return world.setup.rules.overdrive(); }
    // The lap that it is in; it begins and ends at the first gate. 0: not yet there
    int lapOf(const Racer& racer) const {
        const auto all = static_cast<uint32_t>(course.size());
        return course.empty() ? 0 : static_cast<int>((racer.gates + all - 1) / all);
    }

    // GateKeeper: 0x81e00
    const Func* nextGate(const Pack& car, int) const override {
        const Racer* racer = fresh || course.empty() ? nullptr : find(car);
        return racer ? &gateAfter(racer->gates) : nullptr;
    }
    bool raceDecided() const override { return decided; }
    std::vector<const Func*> gates() const override {
        std::vector<const Func*> all;
        for (const Ref<CheckPoint>& gate : course) all.push_back(gate.get());
        return all;
    }
    std::vector<Pack*> order() const override {
        std::vector<Pack*> all;
        for (const Racer& racer : racers) all.push_back(racer.car.get());
        return all;
    }

    // 0x1be840: the gates that a race goes through, along all paths that anybody may take
    static void collect(CheckPoint& gate, std::vector<CheckPoint*>& known, std::vector<CheckPoint*>& essential) {
        if (gate.data().flags[0]) essential.push_back(&gate);
        for (const Weak<Object>& out : gate.pathsOut) {
            const auto* path = dynamic_cast<const Path*>(out.get());
            if (!path || !path->from || !path->to || path->data().flags[1]) continue;
            CheckPoint* next = path->from == &gate ? path->to.get() : path->from.get();
            if (std::find(known.begin(), known.end(), next) != known.end()) continue;
            known.push_back(next);
            collect(*next, known, essential);
        }
    }

    void step() override {
        if (decided) return;
        if (fresh) begin();
        if (course.empty()) return;
        if (world.setup.teams()) replace();
        if (!(world.ticks() & (overdrive() ? 0x3f : 0x1ff))) balance();
        for (Racer& racer : racers)
            if (racer.car->active) drive(racer);
        sort();
        tell();
    }

    void begin() {
        fresh = false;
        // SP3 also activates the start gate in Smack Attack. Keep its laps out of the standings.
        if (overdrive() && world.setup.mode != pita::GameMode::Race) return;
        const bool later = pack()->shared->data.layout != pita::Layout::Xbox;
        if (overdrive()) {
            course.clear();
            raceRoute(*this, &course);
            if (course.size() < 2) course.clear();
            if (course.empty()) return;
        } else {
            std::vector<CheckPoint*> known{this}, essential;
            collect(*this, known, essential);
            if (later && essential.size() > 2) {
                // The later lap courses have more gates. Of the mandatory
                // checkpoints in collect order, take the pair nearest to the
                // original gates in this arena. See VERSIONS.md for distances.
                struct Pair {
                    std::string_view code;
                    size_t count, first, second;
                };
                static constexpr Pair pairs[] = {
                    {"ds1", 4, 0, 2}, {"ds2", 6, 0, 4}, {"ds4", 5, 0, 3},
                    {"jg1", 4, 0, 1}, {"jg2", 4, 0, 2},
                    {"tr1", 3, 0, 2}, {"tr2", 4, 2, 0}, {"tr3", 3, 0, 1},
                    {"sp1", 6, 0, 4}, {"sp2", 5, 0, 3}, {"sp3", 3, 1, 0},
                    {"sp4", 10, 0, 2}, {"sp4", 9, 0, 2},  // PS2, HD. Ours: 431 along the road, in the Xbox's arenas 215 to 725, 384 on average
                };
                const auto name = lowerText(world.setup.level);
                for (const Pair& pair : pairs)
                    if (name.size() == 12 && name.substr(3, 3) == pair.code && essential.size() == pair.count && essential[0] == this) {
                        course = {essential[pair.first], essential[pair.second]};
                        break;
                    }
                if (course.empty()) return;
            } else {
                if (essential.size() != 2) return;
                course = {this, essential[0] == this ? essential[1] : essential[0]};
            }
        }
        // The later DS2 does not send the Xbox entry command at the start.
        if (later && racers.empty())
            for (const auto& car : world.matchCars) enter(*car);
        for (Racer& racer : racers) {
            racer.gates = 0;
            racer.car->returnDelay = 1.0f;
        }
    }

    // Ours: when the one who races has left and nobody drives his car, the next of his team goes on where he was
    void replace() {
        for (Racer& racer : racers) {
            if (!racer.car->withdrawn) continue;
            for (size_t i = 0; i < world.matchCars.size(); i++) {
                Pack& car = *world.matchCars[i];
                if (car.withdrawn || car.team != racer.car->team) continue;
                match::Standing &out = *world.standingOf(*racer.car), &in = world.result.standings[i];
                out.racer = false, in.racer = true;
                in.score = out.score, in.gates = out.gates;
                out.score = out.gates = 0;
                racer.car = &car;
                for (const Ref<Func>& func : car.funcs)
                    if (dynamic_cast<RaceDriver*>(func.get())) {
                        sendSwitch(*func, 1);
                        break;
                    }
                break;
            }
        }
    }

    // Every 128 steps, in Overdrive every 16: how much help the computers' cars get, against the first player in the list, or whoever is in its middle; and what each is worth as a target
    void balance() {
        if (racers.empty()) return;
        size_t measure = racers.size() / 2;
        for (size_t i = racers.size(); i-- > 0;)
            if (racers[i].car->player) measure = i;
        if (overdrive()) return balanceByPlace(measure);
        const uint32_t gates = racers[measure].gates;
        float worth = 16;
        for (size_t i = 0; i < racers.size(); i++) {
            Pack& car = *racers[i].car;
            if (racers[i].gates <= 2) worth = 0;
            car.notes.get<funcs::PointValue>().points = worth;
            worth *= 0.5f;
            if (worth < 1.5f) worth = 0;
            if (!car.player) setBalance(car, i > measure ? 1.2f : racers[i].gates == gates ? 0.875f : 0.675f);
        }
    }

    // PS2 0x1f5a20: by how many places it is behind or ahead
    void balanceByPlace(size_t measure) {
        constexpr std::array kFactors = {2.0f, 1.75f, 1.0f, 0.75f, 0.625f};
        float worth = 8;
        for (size_t i = 0; i < racers.size(); i++) {
            Pack& car = *racers[i].car;
            if (racers[i].gates < 2) worth = 0;
            car.notes.get<funcs::PointValue>().points = worth;
            worth *= 0.25f;
            if (worth < 1.5f) worth = 0;
            const int ahead = static_cast<int>(measure) - static_cast<int>(i) + (i == 0 ? 2 : 0);
            setBalance(car, kFactors[static_cast<size_t>(std::clamp(ahead + 2, 0, 4))]);
        }
    }

    // PS2 0x204ed0. Only count steps driven forwards and away from the
    // target. Turning back towards the gate clears the longer warning.
    void guide(Racer& racer, const CheckPoint& next) {
        Pack& car = *racer.car;
        V3 direction = next.worldPoint() - car.root().place().position;
        const double distance = physics::normalizeLength(direction);
        const V3 forward = physics::axisX(car.root().place().turn);
        const V3 speed = car.root().speed().linear;
        if (distance <= 24) racer.near = true;
        if (racer.away > 16) {
            if (dot(direction, forward) > 0.5) {
                if (!racer.near) std::erase_if(world.wrecks, [&](const World::Wreck& line) { return line.car == car.id && line.hint; });
                racer.away = racer.hints = 0;
            } else if (!(world.ticks() & 0x7f) && --racer.away == 16) racer.away = 0;
            return;
        }
        const double toward = dot(direction, speed);
        if (dot(forward, speed) < 8 || std::abs(toward) < 8 || toward > 0) {
            racer.away = 0;
            return;
        }
        if (++racer.away < 16) return;
        uint16_t hint;
        if (racer.hints >= 2) {
            hint = static_cast<uint16_t>(0x170 + ((racer.hints - 2) & 7));
            ++racer.hints;
        } else if (racer.near && !racer.hints && distance <= 48) {
            hint = 0x16e;
            racer.hints = 1;
        } else {
            hint = 0x16f;
            racer.near = false;
            racer.hints = 2;
        }
        racer.away = 20;
        std::erase_if(world.wrecks, [&](const World::Wreck& line) { return line.until < world.time(); });
        world.wrecks.push_back({car.id, nullptr, nullptr, world.time() + 3.0f, 0, hint});
        uint32_t& cues = car.notes.get<DriverCues>().bits;
        cues = (cues & ~DriverCues::kFellBack) | 1u << DriverCues::kFellBackShift | DriverCues::kHelpless | DriverCues::kThreatened;
        for (const uint32_t event : {0x1b, 0x1a}) world.raise({event, &car, &car.root(), {car.root().place(), car.root().speed()}});
    }

    void drive(Racer& racer) {
        Pack& car = *racer.car;
        CheckPoint* next = &gateAfter(racer.gates);
        if (passes(car, *next)) {
            racer.gates++;
            // Overdrive: the last lap begins, and the goal is the first gate after it
            const int done = overdrive() ? lapOf(racer) - 1 : static_cast<int>(racer.gates);
            const int toWin = world.setup.rules.goal(pita::GameMode::Race);
            WinController* winner = findWinController(world);
            if (done == toWin - 1 && winner) winner->almostWonRace();
            if (overdrive()) {
                racer.away = racer.hints = 0;
                racer.near = false;
                // 4 before the gate and 4 above it
                const physics::Pose gate = next->worldPlace();
                car.returnPlace = {{physics::point(gate, {-4, 0, 4}), gate.turn}, nullptr};
                uint32_t& cues = car.notes.get<DriverCues>().bits;
                cues = (cues & ~DriverCues::kPleased) | 1u << DriverCues::kPleasedShift;
            }
            next = &gateAfter(racer.gates);
            if (done >= toWin) {  // and `disableWin` is off, as always
                racer.finished = nextFinished++;
                if (racer.finished == 1) {
                    decided = true;
                    tell();
                    if (winner) winner->won(pita::GameMode::Race, car);
                }
            }
        }

        // How much of the way from the last gate lies behind it
        const V3 from = gateAfter(racer.gates + static_cast<uint32_t>(course.size()) - 1).worldPoint();
        const V3 way = next->worldPoint() - from;
        const V3& place = car.root().place().position;
        const double x = place.x - from.x, y = place.y - from.y, z = place.z - from.z;
        const f32 square = way.y * way.y + way.z * way.z + way.x * way.x;
        const double part = (x * way.x + z * way.z + y * way.y) / (square < 0.015625 ? 0.015625 : static_cast<double>(square));
        const double fraction = std::clamp(part, 0.0, 1.0) * 255.0;
        racer.part = static_cast<uint8_t>(overdrive() ? fraction : std::nearbyint(fraction));  // PS2 0x1f5a20 truncates

        if (!overdrive()) comeBackOnPath(car, *next);
        else if (car.player && !racer.finished) guide(racer, *next);
        for (const Ref<Func>& func : car.funcs)
            if (auto* driver = dynamic_cast<RaceDriver*>(func.get())) {
                driver->driveTo(&gateAfter(racer.gates));
                break;
            }
    }

    // Where it comes back when it is wrecked: on the nearest path, 2 above it, looking towards the next gate
    static void comeBackOnPath(Pack& car, const CheckPoint& next) {
        const Way& near = wayOf(car, true);
        if (near.path && (!near.path->from->data().flags[1] || !near.path->to->data().flags[1])) {
            V3 there, along;
            near.at(there, along);
            const V3 goal = next.worldPoint();
            const double gx = goal.x - there.x, gy = goal.y - there.y, gz = goal.z - there.z;
            if (along.z * gz + along.y * gy + along.x * gx < 0) along = along * -1.0;
            there.z = there.z + 2.0;
            car.returnPlace = {{there, physics::along(along)}, nullptr};
        }
    }

    // Whether its middle has gone through the gate's plane in this step or the last quarter of one, whichever way
    bool passes(const Pack& car, const CheckPoint& gate) const {
        const physics::Pose place = gate.worldPlace();
        const V3 ahead = physics::axisX(place.turn);
        const V3 now = car.root().place().position - place.position;
        const f32 back = world.stepLength() * -1.25;
        const V3& speed = car.root().speed().linear;
        const f32 down = back * speed.z;
        const V3 before = {back * speed.x + now.x, back * speed.y + now.y, down + now.z};
        const double a = ahead.x * now.x + ahead.z * now.z + ahead.y * now.y;
        const double b = ahead.x * before.x + ahead.z * before.z + ahead.y * before.y;
        if (!(a * b < 0)) return false;
        const V3 point = physics::between(now, f32(-a / (b - a)), before);
        if (overdrive()) return point.y * point.y + point.x * point.x <= 81.0 && point.z <= 18.0 && point.z >= -6.0;  // whatever its gates say
        const double halfWidth = gate.data().halfWidth, height = gate.data().height;
        return halfWidth * halfWidth >= point.y * point.y + point.x * point.x && height * 1.5 >= point.z && height * -0.5 <= point.z;
    }

    // Who has more behind him goes before those with less; who came first stays first when two are level. The drivers see who passes whom
    void sort() {
        const std::vector<Racer> before = racers;
        std::stable_sort(racers.begin(), racers.end(), [](const Racer& a, const Racer& b) { return a.done() > b.done(); });
        for (size_t was = 0; was < before.size(); was++) {
            const auto now = static_cast<size_t>(find(*before[was].car) - racers.data());
            if (now == was) continue;
            auto& cues = before[was].car->notes.get<DriverCues>();
            if (was < now) {
                cues.bits |= DriverCues::kWasPassed;
                if (was < 2) cues.bits = (cues.bits & ~DriverCues::kFellBack) | (was == 0 ? 2u : 1u) << DriverCues::kFellBackShift;
                cues.who = racers[now - 1].car;
            } else {
                cues.bits |= DriverCues::kHasPassed;
                if (now < 2) cues.bits = (cues.bits & ~DriverCues::kPleased) | (now == 0 ? 2u : 1u) << DriverCues::kPleasedShift;
                cues.who = racers[now + 1].car;
            }
        }
    }

    // For the menus and the displays
    void tell() const {
        for (size_t i = 0; i < racers.size(); i++)
            if (match::Standing* standing = world.standingOf(*racers[i].car)) {
                standing->score = overdrive() ? lapOf(racers[i]) : static_cast<int>(racers[i].gates), standing->place = static_cast<int>(i);
                standing->gates = static_cast<int>(racers[i].gates);
            }
    }

    void drop() override {
        course.clear(), racers.clear();
        CheckPoint::drop();
    }
    void state(StateHash& h) const override {
        CheckPoint::state(h);
        if (!course.empty() && course[0].get() != this) h.add(course[0]);
        for (size_t i = 1; i < std::max(course.size(), size_t{2}); i++) h.add(i < course.size() ? course[i] : Ref<CheckPoint>());
        h.add(fresh), h.add(decided), h.add(static_cast<int32_t>(nextFinished));
        h.add(static_cast<uint32_t>(racers.size()));
        for (const Racer& r : racers) {
            h.add(r.car), h.add(r.part);
            if (overdrive()) h.add(r.gates), h.add(r.away), h.add(r.hints), h.add(r.near);
            else h.add(static_cast<uint8_t>(r.gates));
            h.add(static_cast<int32_t>(r.finished));
        }
    }
};

}  // namespace

RERUN_FUNC(race_rookie, SharedCheckPoint, Race);

}  // namespace rerun::world

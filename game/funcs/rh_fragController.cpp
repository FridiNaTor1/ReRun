// Smack Attack: who has how many smacks, who has won, and how much help the computers' cars get (0x72420, 0x72670)
#include <algorithm>
#include <cmath>

#include "funcs/car.h"
#include "funcs/match_parts.h"
#include "funcs/planner.h"
#include "funcs/weapon.h"
#include "world/behaviours.h"
#include "world/events.h"
#include "world/fields.h"
#include "world/match_grid.h"

namespace rerun::world {
namespace {

constexpr uint32_t kSmack = 38;     // the event: somebody has damaged a car, signal 13 says how many smacks that is worth
constexpr int kPointsSignal = 13;
constexpr int kAlmost = 50;         // so many before the end a sound warns

struct Shared : SharedEventHandler {
    using SharedEventHandler::SharedEventHandler;
    Ref<Object> almostWon;  // +3c; the original forgets it when it has played: once in a match
    void load(Fields& f) override {
        SharedEventHandler::load(f);
        f("smackImminentWinSound", almostWon);
    }
};

struct FragController : EventHandler {
    using EventHandler::EventHandler;

    struct Score {
        Weak<Pack> car;
        int smacks = 0, deaths = 0;
    };
    std::vector<Score> scores;  // +14: the best first
    bool decided = false;       // +18
    float lastSmack = 0;        // +1c

    // 0x72950
    void runs(bool on) override {
        if (on) {
            lastSmack = world.time();
            if (world.setup.mode == pita::GameMode::Smacks)
                world.after(0, {[](World&, Object* self, int) { static_cast<FragController&>(*self).begin(); }, this, 0});
        } else {
            scores.clear();
        }
        EventHandler::runs(on);
    }
    // 0x71980
    void listen() override {
        if (world.setup.mode == pita::GameMode::Smacks) listenFor(kSmack);
    }
    // 0x728d0
    void begin() {
        for (const auto& car : startingCars(world)) of(*car);  // HD 0x368000
        tell();
    }
    Score& of(Pack& car) {
        const auto it = std::find_if(scores.begin(), scores.end(), [&](const Score& s) { return s.car == &car; });
        return it != scores.end() ? *it : scores.emplace_back(Score{&car});
    }

    // 0x72670
    void event(const GameEvent& event) override {
        if (decided || event.what != kSmack || !event.frame) return;
        const auto points = static_cast<int>(std::nearbyint(world.signal(kPointsSignal)));  // to the even one when it lies between two
        Pack* const hit = event.frame->pack.get();
        if (!hit || hit->kind() != 6) return;
        of(*hit).deaths++;  // 0x72370
        Pack* const by = event.pack;
        if (by && !by->withdrawn && by != hit && by->kind() == 6 && !world.opening && !(world.setup.teams() && by->team == hit->team)) {  // PS2 0x203de0
            const int smacks = add(*by, points);
            const auto* weapon = hit->lastDamage ? dynamic_cast<const funcs::Weapon*>(hit->lastDamage->weapon.get()) : nullptr;
            // HD 0x21d020: shared +52 even for the basic attack. State 7 alone sets +2c, not every double smack.
            const auto* car = world.setup.rules.overdrive() ? funcs::carOf(*by) : nullptr;
            world.did({.kind = match::Deed::Kind::Smacks, .player = 0, .amount = points, .weapon = weapon ? weapon->common().name : -1,
                       .slid = car && car->state() == physics::CarState::Spinout}, *by, hit);
            // 0x71f40: who has more goes before those with less
            std::stable_sort(scores.begin(), scores.end(), [](const Score& a, const Score& b) { return a.smacks > b.smacks; });
            tell();
            if (smacks >= world.setup.goal()) {  // and `disableWin` is off, as always
                if (WinController* winner = findWinController(world)) winner->won(pita::GameMode::Smacks, *by);
                decided = true;
            }
        }
        tell();
    }

    // HD 0x3689d0–0x368bb8, PS2 0x2034a0. This runs before the standings
    // are sorted again. Only the first car can be worth a point.
    void balanceLater() {
        int best = -1;
        for (const Score& s : scores) {
            if (!s.car) continue;
            if (s.car->player) best = std::max(best, s.smacks);
            const bool leader = &s == &scores.front() && s.smacks > 0;
            s.car->notes.get<funcs::PointValue>().points = leader ? 1.0f : 0.0f;
        }
        if (best < 0) return;
        if (best <= 8) best -= 128;
        for (const Score& s : scores) {
            if (!s.car) continue;
            const float ahead = static_cast<float>(std::clamp(s.smacks - best, -128, 128));
            setBalance(*s.car, 1.0f - ahead / (ahead > 0 ? 256.0f : 128.0f));
        }
    }

    // 0x72420
    int add(Pack& car, int points) {
        lastSmack = world.time();
        int smacks = of(car).smacks += points;
        const bool teams = world.setup.teams();
        if (teams) {  // PS2 0x203450: all of them together
            smacks = 0;
            for (const Score& s : scores)
                if (s.car && s.car->team == car.team) smacks += s.smacks;
        }
        if (auto& sound = static_cast<Shared&>(*shared).almostWon; sound && smacks >= world.setup.goal() - kAlmost) {
            if (const auto* data = as<Resource>(sound.get())) world.hear(*this, {&data->data, {}, {}});  // at the middle of the arena (0x2c9d6c)
            sound = {};
        }

        if (world.setup.rules.overdrive()) {
            if (!teams) balanceLater();  // PS2 0x2034a0: in Team Smack Attack nobody is worth more and all engines stay as they are
            return smacks;
        }

        // What it is worth to the computers as a target: 16 and half as much for each further car in the list, down to 2; nothing as long as one of
        // them has 64 or less. So with five cars or more it is always nothing: as in the original
        float worth = 16;
        int best = -1;  // of the players
        for (const Score& s : scores) {
            if (s.car && s.car->player) best = std::max(best, s.smacks);
            if (s.smacks <= 64) worth = 0;
            car.notes.get<funcs::PointValue>().points = worth;
            worth *= 0.5f;
            if (worth < 2) worth = 0;
        }
        if (best < 0) return smacks;
        for (const Score& s : scores) {
            const int ahead = s.smacks - best;
            const auto part = static_cast<float>(std::min(std::abs(ahead), 256));
            if (s.car) setBalance(*s.car, ahead > 0 ? 1.0f - part * 0.001953125f : part * 0.00390625f + 1.0f);
        }
        return smacks;
    }

    // For the menus and the displays
    void tell() const {
        for (size_t i = 0; i < scores.size(); i++) {
            match::Standing* standing = scores[i].car ? world.standingOf(*scores[i].car) : nullptr;
            if (!standing) continue;
            standing->score = scores[i].smacks, standing->deaths = scores[i].deaths;
            standing->place = static_cast<int>(i);
        }
    }

    void drop() override {
        scores.clear();
        EventHandler::drop();
    }
    void state(StateHash& h) const override {
        EventHandler::state(h);
        h.add(static_cast<uint32_t>(scores.size()));
        for (const Score& s : scores) h.add(s.car), h.add(static_cast<int32_t>(s.smacks)), h.add(static_cast<int32_t>(s.deaths));
        h.add(decided);
        h.add(lastSmack);
        h.add(static_cast<bool>(static_cast<const Shared&>(*shared).almostWon));
    }
};

}  // namespace

RERUN_FUNC(rh_fragController, Shared, FragController);

}  // namespace rerun::world

// The achievements of the HD version and what they take, as its program has it (addresses of the European PS3 program). The
// ids are ours
#include <algorithm>
#include <array>

#include "shell/achievements.h"

namespace rerun::shell {
namespace {

using Kind = match::Deed::Kind;
using pita::GameMode;

// A counter that is one function
template <class F>
Achievement made(const char* id, Achievement::Kind kind, int goal, F step) {
    struct Made : Counter {
        explicit Made(F f) : does(std::move(f)) {}
        void step(const Moment& m) override { does(m, *this); }
        F does;
    };
    Achievement a;
    a.id = id, a.kind = kind, a.goal = goal;
    a.counter = [step] { return std::make_unique<Made>(step); };
    return a;
}

// The HD version has none for the events that it does not offer
bool usual(const Moment& m, GameMode mode) { return m.setup.mode == mode && m.setup.variant == match::Variant::Usual; }

// With each win the profile's whole record counts, so also what was won before there were achievements. Only wins with the usual rules are in it
template <class F>
void eachWon(const Moment& m, F take, bool boss = false) {
    if (!m.won() || !m.record) return;
    for (size_t driver = 0; driver < m.record->won.size(); driver++)
        for (size_t mode = 0; mode < pita::kGameModes; mode++)
            for (size_t world = 0; world < match::kWorlds; world++)
                for (size_t arena = 0; arena < match::kArenasInWorld || (boss && match::isBossBash(world, arena)); arena++)
                    if (m.record->won[driver][mode] >> arenaBit(world, arena) & 1) take(driver, static_cast<GameMode>(mode), world, arena);
}
std::string wordOf(GameMode mode, size_t world, size_t arena) {
    constexpr std::array<const char*, pita::kGameModes> kModes{"flags", "race", "smacks"};
    return std::string(kModes[static_cast<size_t>(mode)]) + "-" + std::to_string(world + 1) + "-" + std::to_string(arena + 1);
}

constexpr int kArenas = match::kWorlds * match::kArenasInWorld;

Achievement allOf(const char* id, GameMode of) {  // 0x40abf0
    return made(id, Achievement::Kind::Parts, kArenas, [of](const Moment& m, Counter& c) {
        if (!usual(m, of)) return;
        eachWon(m, [&](size_t, GameMode mode, size_t world, size_t arena) {
            if (mode == of) c.parts.insert(wordOf(mode, world, arena));
        });
    });
}

// So many of a kind in one match, whoever wins it
Achievement times(const char* id, Kind kind, int goal) {
    return made(id, Achievement::Kind::Count, goal, [kind](const Moment& m, Counter& c) {
        for (const match::Deed& deed : m.deeds) c.count += deed.player == m.player && deed.kind == kind;
    });
}

std::vector<Achievement> make() {
    using Of = Achievement::Kind;
    std::vector<Achievement> out;
    const auto add = [&](Achievement a) {
        a.words = "achievement." + std::to_string(out.size());  // the HD version's number
        out.push_back(std::move(a));
    };
    // Of stunts, slides, and flags brought in more than once
    const auto later = [&](Achievement a) { a.overdrive = true, add(std::move(a)); };

    add(made("toon_star", Of::Parts, kArenas * static_cast<int>(pita::kGameModes), [](const Moment& m, Counter& c) {  // 0x40aa1c: with whatever drivers
        eachWon(m, [&](size_t, GameMode mode, size_t world, size_t arena) { c.parts.insert(wordOf(mode, world, arena)); });
    }));
    add(made("new_talent", Of::Count, 1, [](const Moment& m, Counter& c) { c.count += m.won(); }));  // 0x40a934: with any rules
    add(allOf("smacker", GameMode::Smacks));
    add(allOf("speedster", GameMode::Race));
    add(allOf("collector", GameMode::Flags));
    add(made("finale", Of::Alike, 12, [](const Moment& m, Counter& c) {  // 0x40ad80
        eachWon(m, [&](size_t driver, GameMode mode, size_t world, size_t arena) {
            c.parts.insert(std::to_string(driver) + "/" + wordOf(mode, world, arena));
        }, true);  // HD 0x40aed8 includes Boss Bash in each event only for Finale
    }));
    add(made("be_the_boss", Of::Parts, 9, [](const Moment& m, Counter& c) {  // 0x40afe4
        if (m.world != 0) return;
        eachWon(m, [&](size_t, GameMode mode, size_t world, size_t arena) {
            if (world == 0) c.parts.insert(wordOf(mode, world, arena));
        });
    }));
    later(made("drifter", Of::Count, 1, [](const Moment& m, Counter& c) {  // 0x40b164
        if (!usual(m, GameMode::Smacks)) return;
        for (const match::Deed& deed : m.deeds) c.count |= deed.player == m.player && deed.kind == Kind::Smacks && deed.weapon >= 0 && deed.weapon < 32 && deed.slid;
    }));
    later(times("flipping_out", Kind::Flip, 10));  // 0x40b2c8
    later(times("dodgy", Kind::Dodge, 10));        // 0x40b3e4
    later(made("steamroller", Of::Count, 3, [cars = std::set<int>()](const Moment& m, Counter& c) mutable {  // 0x40b4f4
        if (!usual(m, GameMode::Race)) return;
        for (const match::Deed& deed : m.deeds) {
            if (deed.player != m.player || deed.kind != Kind::Flattened || deed.victim < 0) continue;
            const auto victim = static_cast<size_t>(deed.victim);
            if (victim >= m.result.standings.size()) continue;
            const auto driver = m.result.standings[victim].character;  // event 6 +20 counts drivers, not seats
            if (driver < match::kCharacters.size()) cars.insert(driver);
        }
        c.count = static_cast<int>(cars.size());
    }));
    add(made("no_favorites", Of::Count, 10, [weapons = std::set<int>()](const Moment& m, Counter& c) mutable {  // 0x40b6c4
        if (!usual(m, GameMode::Smacks)) return;
        for (const match::Deed& deed : m.deeds)
            if (deed.player == m.player && deed.kind == Kind::Smacks && deed.weapon >= 0 && deed.weapon < 32) weapons.insert(deed.weapon);
        if (m.won()) c.count = static_cast<int>(weapons.size());
    }));
    add(made("purist", Of::Count, 1, [others = false](const Moment& m, Counter& c) mutable {  // 0x40b888: also when nothing was hit with the own one
        if (!usual(m, GameMode::Smacks)) return;
        const match::CharacterId driver = m.setup.players[m.player].character;
        const int own = driver < match::kCharacters.size() ? match::kCharacters[driver].weapon : -1;  // the table 0x442644 is the same
        for (const match::Deed& deed : m.deeds) others |= deed.player == m.player && deed.kind == Kind::Smacks && deed.weapon >= 0 && deed.weapon < 32 && deed.weapon != own;
        if (m.won() && own >= 0 && !others) c.count = 1;
    }));
    later(made("nitro", Of::Count, 20, [boosts = 0](const Moment& m, Counter& c) mutable {  // 0x40ba84
        if (!usual(m, GameMode::Race)) return;
        for (const match::Deed& deed : m.deeds) boosts += deed.player == m.player && deed.kind == Kind::Boost;
        if (m.won()) c.count = boosts;
    }));
    later(made("hoarder", Of::Count, 2, [large = 0](const Moment& m, Counter& c) mutable {  // 0x40bbf8
        if (!usual(m, GameMode::Flags)) return;
        for (const match::Deed& deed : m.deeds) large += deed.player == m.player && deed.kind == Kind::Delivered && deed.amount >= 3;
        if (m.won()) c.count = large;
    }));
    add(made("smart_coyote", Of::Count, 1, [](const Moment& m, Counter& c) {  // 0x40bd64; the arena is the one that has the weight
        for (const match::Deed& deed : m.deeds) c.count |= deed.player == m.player && deed.kind == Kind::Weight;
    }));
    return out;
}

}  // namespace

const std::vector<Achievement>& achievements() {
    static const std::vector<Achievement> kAll = make();
    return kAll;
}

}  // namespace rerun::shell

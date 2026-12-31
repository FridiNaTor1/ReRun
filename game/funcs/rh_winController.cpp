// The end of a match: who has won, and a quarter of a second later the match stands still (0x744a0, 0x73e60). It also opens the arena's own two
// weapons while the match runs (0x739e0). What the winner's profile gets is the shell's (shell/profile.h); the scene (0x75000) draws from here
#include <cmath>

#include "data/disc.h"
#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    // 78 x 23, 92 x 76, 640 x 74 four times mirrored, 252 x 265, 72 x 115, 112 x 114 twice, 203 x 255, 35 x 46, 52 x 52 four times, 68 x 98, 102 x 102, 59 x 96,
    // 112 x 114 twice
    Ref<Object> buttons, buttonsBurst, girder, frame, lock, smackOn, smackOff, celDamage, winArrow, unlockRender, unlockWeapon, unlockLevel, unlockChar, gate, playerPlate, girderHolder, flagIcon, raceIcon;
    Ref<Object> click, bump, almostWonRace;
    std::array<Ref<Object>, pita::kGameModes> music;  // +c4
    void load(Fields& f) override {
        f("spriteButtons", buttons);
        f("spriteButtonsBurst", buttonsBurst);
        f("spriteGirder", girder);
        f("spriteFrame", frame);
        f("spriteLock", lock);
        f("spriteSmackOn", smackOn);
        f("spriteSmackOff", smackOff);
        f("spriteCelDamage", celDamage);
        f("spriteWinArrow", winArrow);
        f("spriteUnlockRender", unlockRender);
        f("spriteUnlockWeapon", unlockWeapon);
        f("spriteUnlockLevel", unlockLevel);
        f("spriteUnlockChar", unlockChar);
        f("spriteGate", gate);
        f("spritePlayerPlate", playerPlate);
        f("spriteGirderHolder", girderHolder);
        f("spriteFlagIcon", flagIcon);
        f("spriteRaceIcon", raceIcon);
        f("soundClick", click);
        f("soundBump", bump);
        f("raceImminentWinSound", almostWonRace);
        f("soundWinnerFlag", music[static_cast<size_t>(pita::GameMode::Flags)]);
        f("soundWinnerRace", music[static_cast<size_t>(pita::GameMode::Race)]);
        f("soundWinnerSmack", music[static_cast<size_t>(pita::GameMode::Smacks)]);
    }
};

struct Winner : Func, WinController {
    using Func::Func;
    int32_t arena = 0;                     // +18: from 1
    std::array<int32_t, 2> weapons{};       // +1c: the arena's own
    std::array<bool, 2> wereLocked{};       // +3d
    bool open = false;                      // +3c

    void load(Fields& f) override {
        f("l0_ThemeNumber", theme);
        f("l0_ArenaNumber", arena);
        f("l0_WeaponId0", weapons[0]);
        f("l0_WeaponId1", weapons[1]);
        if (world.data().arenaRewards) weapons = *world.data().arenaRewards;
    }
    static bool counts(int32_t weapon) { return weapon >= 0 && weapon < 32; }

    // 0x739e0
    void runs(bool on) override {
        for (size_t i = 0; i < weapons.size(); i++) {
            if (!counts(weapons[i])) continue;
            const auto number = static_cast<size_t>(weapons[i]);
            if (on) {
                wereLocked[i] = world.lockedWeapons.has(number);
                world.lockedWeapons.set(number, false);
            } else if (open && wereLocked[i]) {
                // The original leaves them open when somebody has just won them, for the menus. Here those ask the profiles
                world.lockedWeapons.set(number, true);
            }
        }
        if (on) open = true;
        else scene = {};
    }

    // 0x744a0
    void won(pita::GameMode, Pack& car) override {
        if (scene.winner) return;
        scene.winner = &car;
        for (size_t i = 0; i < world.matchCars.size(); i++)
            if (world.matchCars[i] == &car) world.result.winner = i;
        world.result.wonAtStep = world.stepCount();
        uint32_t& cues = car.notes.get<DriverCues>().bits;
        cues = (cues & ~(DriverCues::kHasHurt | DriverCues::kPleased)) | 2 << 2 | 2 << DriverCues::kPleasedShift;
        world.after(0.25f, {[](World&, Object* self, int) { static_cast<Winner&>(*self).end(); }, this, 0});
    }

    void almostWonRace() override {
        auto& sound = static_cast<Shared&>(*shared).almostWonRace;  // forgotten when it has played, as the original does
        if (const auto* data = as<Resource>(sound.get())) world.hear(*this, {&data->data, {}, {}});  // at the middle of the arena (0x2c9d6c)
        sound = {};
    }

    // Its second half
    Scene around(Pack& car, std::optional<size_t> from = {}) const override {
        Scene out;
        out.winner = &car;
        Pack* shown = &car;
        if (!shown->active)
            for (const Ref<Pack>& driver : shown->children) {
                if (driver->kind() != kDriver) continue;
                for (const Ref<Pack>& other : world.active)  // the driver without his car: something of the same kind that carries such a figure
                    if (other->kind() == kDriver && !other->children.empty() && other->children.front()->shared == driver->shared) shown = other.get();
                break;
            }
        out.shown = shown;
        if (!world.cameras.empty()) {
            const physics::V3 at = shown->root().place().position, to = (from && *from < world.cameras.size() ? *world.cameras[*from] : *world.cameras.back()).place.position;
            const physics::f32 x = at.x - to.x, y = at.y - to.y;
            const double square = y * y + x * x;
            physics::f32 a = 0, b = 1;  // 0x1e34a0
            if (square > 0) {
                const double part = 1.0 / std::sqrt(square);
                b = y * part, a = x * part;
            }
            out.away = {a * 1.4142135623730951, b * 1.4142135623730951, -1};
        }
        return out;
    }

    // 0x73e60
    void end() {
        if (!scene.winner) return;
        scene = around(*scene.winner);
        // PS2 0x218960: 52 Pickup has the one of Smack Attack
        if (const auto* piece = as<Resource>(static_cast<const Shared&>(*shared).music[static_cast<size_t>(world.setup.coins() ? pita::GameMode::Smacks : world.setup.mode)].get())) {
            Heard sound{&piece->data, {}, {}};  // at the middle of the arena (0x2c9d6c), half as loud again as it is. All other sounds end
            sound.winners = true;
            world.hear(*this, sound);
        }
        world.result.over = true;
    }

    void drop() override {
        scene = {};
        Func::drop();
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(static_cast<bool>(static_cast<const Shared&>(*shared).almostWonRace));
        h.add(open), h.add(wereLocked[0]), h.add(wereLocked[1]);
        h.add(scene.winner), h.add(scene.shown);
    }

private:
    static constexpr uint8_t kDriver = 10;
};

}  // namespace

RERUN_FUNC(rh_winController, Shared, Winner);

}  // namespace rerun::world

#pragma once

#include <utility>

#include "funcs/weapon.h"

namespace rerun::funcs {

// These launchers fill their stock in a callback after mounting. An online
// correction can supply an already loaded weapon before that callback runs.
class DelayedLoadWeapon : public Weapon {
public:
    using Weapon::Weapon;

    void packActive(bool active) override {
        corrected_ = false;
        Weapon::packActive(active);
    }

    void restoreAmmo(float value) override {
        left_ = static_cast<int32_t>(value);
        // Both sides report zero before the first load.
        corrected_ = !ready_ && left_ > 0;
    }

    void state(world::StateHash& h) const override {
        Weapon::state(h);
        if (corrected_) h.add(corrected_);
    }

protected:
    void loadAmmo(int32_t count) {
        if (!std::exchange(corrected_, false)) left_ = count;
    }

    bool ready_ = false;
    int32_t left_ = 0;

private:
    bool corrected_ = false;
};

}  // namespace rerun::funcs

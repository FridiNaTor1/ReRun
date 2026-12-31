// The cloak of the later versions: from the trigger on nobody sees the car with all that hangs on it, only who drives it does, and half; the
// computer's cars do not choose it. Addresses of the HD version
#include <array>

#include "funcs/planner.h"
#include "funcs/weapon.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

// 0x15f544. The PS2 version has 40 here (0x2dc3c8)
constexpr float kCloaked = 25;

struct CloakShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    // Nobody reads any of these: not the times (40 and 20 in the files), not the alphas, not the messages
    std::string who;
    int32_t startAmmo = 1;
    float seconds = 40, wholeSeconds = 20, alpha = 0.3f, wholeAlpha = 0;
    std::array<world::MessageList, 4> messages;
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_cloakerPid", who), f("m1_startAmmo", startAmmo), f("m1_cloakTime", seconds), f("m1_fullCloakTime", wholeSeconds);
        f("m1_cloakAlpha", alpha), f("m1_fullCloakAlpha", wholeAlpha), f("m1_cloakOnMsgs", messages[0]), f("m1_cloakOffMsgs", messages[1]);
        f("m1_fullCloakOnMsgs", messages[2]), f("m1_fullCloakOffMsgs", messages[3]);
    }
};

class CloakingDevice final : public Weapon {
public:
    using Weapon::Weapon;

    Ammo ammo() const override { return {Ammo::Count, 1, 1}; }  // 0x15fe80

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0x15f9f8
        if (message.kind != world::MessageKind::SetSwitch || static_cast<const world::SetSwitch&>(message).value != 1 || !cloaked_.empty())
            return Weapon::receive(message, delivery);
        cloak();
        pack()->detach(true);
    }

    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(cloaked_);
    }

private:
    // 0x15f548. DamageNode's replacement and thrown panels share the car's cloak in Things::take.
    void cloak() {
        world::Pack& car = *holder();
        std::vector<world::Pack*> all;
        car.allPacks(all);
        for (world::Pack* one : all) {
            cloaked_.push_back(one);
            if (!one->cloakedFor) one->cloakedFor = &car;  // 0x25c814
        }
        world.after(kCloaked, {[](world::World&, Object* self, int) { static_cast<CloakingDevice*>(self)->uncloak(); }, this, 0});
        car.notes.get<FairTargetTime>().until = static_cast<float>(static_cast<double>(world.time()) + kCloaked);
    }

    // 0x15eb88. A second cloak that came meanwhile ends with the first one, except on what has been hung on the car since then
    void uncloak() {
        const world::Pack* car = cloaked_.front().get();
        for (const world::Weak<world::Pack>& one : cloaked_)
            if (one && one->cloakedFor == car) one->cloakedFor = {};  // 0x25c988
        cloaked_.clear();
    }

    std::vector<world::Weak<world::Pack>> cloaked_;  // +30, the car first
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_CloakingDevice, rerun::funcs::CloakShared, rerun::funcs::CloakingDevice);
}

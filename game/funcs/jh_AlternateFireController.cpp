// Later versions: a weapon with one use and this function listens to the second trigger (slot 4) as well; it passes that on to the first one's (3).
// Whoever holds both and lets go of one so stops the weapon. The lightning gun has it
#include "funcs/match_parts.h"
#include "world/behaviours.h"

namespace rerun::funcs {
namespace {

constexpr uint8_t kFirst = 3;

class AlternateFireController final : public world::Func {
public:
    using Func::Func;
    void receive(const world::Message& message, const world::Delivery& delivery) override {  // HD 0x159dec
        if (message.kind == world::MessageKind::SetSwitch) {
            const world::Ref<world::SetSwitch> passed = new world::SetSwitch(world);
            passed->value = static_cast<const world::SetSwitch&>(message).value;
            const std::vector<world::Ref<world::Func>> funcs = pack()->funcs;
            for (const world::Ref<world::Func>& func : funcs)
                if (func->slot == kFirst) func->receive(*passed, {});
        }
        Func::receive(message, delivery);
    }
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_AlternateFireController, SharedFunc, rerun::funcs::AlternateFireController);
}

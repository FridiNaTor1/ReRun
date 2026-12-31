// The flames under a rocket in SP3: on and off by turns, and what drives into them while they are there is gone.
#include "funcs/car.h"
#include "funcs/kill_commentary.h"
#include "funcs/match_parts.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float on = 0, off = 0;           // +34, +38: seconds
    Ref<Object> starts;              // +3c
    MessageList onLists, offLists;   // +44, +4c
    void load(Fields& f) override {
        f("m1_delayWhileOn", on), f("m1_delayUntilRefires", off);
        f("m1_flameStartSound", starts);
        f("m1_flameOnMessages", onLists), f("m1_flameOffMessages", offLists);
    }
};

struct RocketFlames final : Func {
    using Func::Func;
    MessageList onList, offList;  // +14, +1c

    void load(Fields& f) override {
        Func::load(f);
        f("m0_flameOnMessages", onList), f("m0_flameOffMessages", offList);
    }
    void loaded() override {  // 0xb4c10
        funcs::setKillLines(*pack(), {244, 245, 246, 247});
    }
    void receive(const Message& message, const Delivery& delivery) override {  // 0xb4e90
        if (message.kind == MessageKind::Spawned) world.after(0, {burn, this, 0});
        Func::receive(message, delivery);
    }
    physics::Answer contact(const physics::Contact& c) override {
        Pack& other = *c.other->pack->owner;
        if (other.kind() != 6 || other.rootPack() != &other) return physics::Answer::Stop;  // 0x17e590
        Func* comment = pack()->find("dwKillCommentary", false);
        if (auto* custom = dynamic_cast<funcs::CustomCar*>(other.find("dp_CustomCar", false))) custom->crushed();
        other.setDamage(5, pack()->rootPack(), comment);
        return Func::contact(c);
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    void tell(MessageList& own, MessageList& all) {
        const Delivery from{pack()->root().place(), pack()->root().speed()};
        world.send(own, this, &pack()->rootPack()->root(), &from);
        world.send(all, this, &pack()->rootPack()->root(), &from);
    }
    static void burn(World& world, Object* self, int) {  // 0xb4d70
        auto& flames = *static_cast<RocketFlames*>(self);
        if (const auto* one = dynamic_cast<const Resource*>(flames.data().starts.get())) world.hear(flames, {&one->data, flames.worldPoint(), {}});
        flames.tell(flames.onList, static_cast<Shared&>(*flames.shared).onLists);
        world.after(flames.data().on, {rest, self, 0});
    }
    static void rest(World& world, Object* self, int) {  // 0xb4c70
        auto& flames = *static_cast<RocketFlames*>(self);
        flames.tell(flames.offList, static_cast<Shared&>(*flames.shared).offLists);
        world.after(flames.data().off, {burn, self, 0});
    }
};

}  // namespace

RERUN_FUNC(cf_RocketFlames, Shared, RocketFlames);

}  // namespace rerun::world

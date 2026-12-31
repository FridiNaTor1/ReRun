#pragma once
// dp_harpoon: the harpoon, and the arrow of the ballista. It flies on by itself, takes along what it hits and sticks in what does not move; its end
// is the end of what hangs on it, but for the arrow. A javelin of the later versions costs who it hits a part of a life, stays in it and throws it up
#include <optional>

#include "physics/space.h"
#include "world/pack.h"

namespace rerun::funcs {

struct HarpoonShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    world::Ref<world::Object> attach, stuck;  // +34, +3c
    bool ballista = false;                    // +44
    std::string carCinder, ownCinder;         // +48, +50
    void load(world::Fields& f) override;
};

class Harpoon final : public world::Func {
public:
    using Func::Func;

    world::Ref<world::Pack> by;        // +3c
    world::Ref<world::Object> weapon;  // +40
    bool thrown = false;               // HD +44: a javelin. It flies as the later versions' harpoons do (parts/harpoon_later.cpp)

    const std::vector<world::Ref<world::Pack>>& carried() const { return on_; }
    void endNow() { until_ = 0; }  // +30: in its next step (jh_BouncebackSensor)

    void runs(bool on) override;  // PS2 0x267780
    void packActive(bool active) override;  // 0xafa40
    void receive(const world::Message& message, const world::Delivery& delivery) override;  // 0xb09d0
    physics::Answer contact(const physics::Contact& contact) override;
    void step() override;  // 0xafe30
    void drop() override;
    void state(world::StateHash&) const override;

private:
    void flight(bool active, double lifetime);
    void impale(world::Pack& whom, const physics::Contact& contact, const world::Delivery& there);
    void stick(world::Pack& in, const physics::Contact& contact, const world::Delivery& there);
    bool burn(const std::string& batch);  // itself
    void carry();
    void end();  // 0xafc00
    physics::Answer laterContact(const physics::Contact& contact);  // HD 0x3b5b0
    void laterStick(world::Pack& in, const physics::Contact& contact, const world::Delivery& there);
    void laterStep();  // HD 0x3c3c8
    void laterEnd();   // HD 0x3c210
    bool ballista() const { return data().ballista; }
    const HarpoonShared& data() const { return static_cast<const HarpoonShared&>(*shared); }
    void hear(const world::Ref<world::Object>& sound, const physics::V3& at);

    bool stuck_ = false;                      // +14
    physics::V3 point_, normal_;              // +18, +24: seen from `in_`
    float until_ = 0;                         // +30
    std::vector<world::Ref<world::Pack>> on_;  // +34: what hangs on it, the first one farthest back
    world::Ref<world::Frame> in_;             // +38
    std::optional<physics::Q4> hangs_;        // a javelin has hit: it hangs on `on_` before anything moves, turned so
    std::vector<world::Ref<world::Pack>> struck_;  // HD +48: everybody is hit only once. There `on_` is the one that it sticks in (+34)
};

}  // namespace rerun::funcs

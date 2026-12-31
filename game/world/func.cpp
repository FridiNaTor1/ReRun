// Functions: when they act, where they are, what they hear.
#include <algorithm>
#include <utility>

#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/pack.h"
#include "world/world.h"

namespace rerun::world {

void SharedFunc::loadCommon(Fields& f) {
    name = f.text(0x08);
    place = f.place(0x0c);
    frame = f.half(0x28);
    slot = f.byte(0x2a);
    const uint8_t how = f.byte(0x2b), where = f.byte(0x2c);
    deafToOn = how & 1;
    deafToOff = how & 2;
    sleepsAttached = how & 0x10;
    stepList = how >> 6;
    contactOrder = where & 7;
    drawsInWorld = where & 8;
    drawsOnScreen = where & 0x10;
    onBentFrame = where & 0x40;
}

std::string_view SharedFunc::className() const {
    if (behaviour) return behaviour->name;
    if (made) return made->name;
    if (!data || !data->info) return {};
    const std::string_view full = data->info->name;
    return full.starts_with("l1_") ? full.substr(3) : full;
}

Pack* Func::pack() const { return frame ? frame->pack.get() : nullptr; }

void Func::drop() {
    frame = {};
    shared = {};
}

void Func::state(StateHash& h) const {
    h.add(packInactive);
    h.add(switchedOff);
    h.add(asleep);
    h.add(running);
}

// 0x1916e0, command 0x61. The Xbox lists keep the order in which functions began to run.
void Func::setRunning(bool on) {
    runs(on);
    running = on;
    if (shared->stepList) {
        auto& list = world.stepLists[shared->stepList - 1u];
        if (world.setup.rules.overdrive()) {  // PS2 0x1b1520: who has ended stays in the list until its next turn, and keeps its number if it begins again before
            if (on && !std::exchange(listed, true)) list.emplace_back(this);
        } else if (on) list.emplace_back(this);
        else if (const auto it = std::find(list.begin(), list.end(), this); it != list.end()) list.erase(it);
    }
    if (shared->drawsOnScreen) {
        if (on) world.drawing.emplace_back(this);
        else if (const auto it = std::find(world.drawing.begin(), world.drawing.end(), this); it != world.drawing.end()) world.drawing.erase(it);
    }
    if (shared->contactOrder) listenTo(*pack(), on);
}

void Func::listenTo(Pack& other, bool on) {
    auto& list = other.contacts;
    if (on) {
        // 0x190b90: the highest first, equal ones as they came
        const auto at = std::find_if(list.begin(), list.end(), [&](const Weak<Func>& f) {
            return f && f->shared->contactOrder < shared->contactOrder;
        });
        list.insert(at, this);
    } else if (const auto it = std::find(list.begin(), list.end(), this); it != list.end()) {
        list.erase(it);
    }
}

void Func::check() {
    if (running != acts()) setRunning(acts());
}

void Func::setPackActive(bool active) {
    packInactive = !active;
    if (!active && running) setRunning(false);
    packActive(active);
    checkLinks();
}

void Func::checkLinks() { setAsleep(shared->sleepsAttached && frame->body && frame->body->parent); }

void Func::setAsleep(bool now) {
    asleep = now;
    check();
}

void Func::turn(Switch to) {
    if (to == Switch::Off) switchedOff = true;
    else if (to == Switch::On) switchedOff = false;
    else switchedOff = !switchedOff;
    check();
}

void Func::receive(const Message& message, const Delivery& delivery) {
    if (message.kind == MessageKind::SetSwitch) {
        switch (static_cast<const SetSwitch&>(message).value) {
            case 0:
                if (!shared->deafToOff) turn(Switch::Off);
                return;
            case 1:
                if (!shared->deafToOn) turn(Switch::On);
                return;
            case 2: turn(Switch::Other); return;
            default: break;
        }
    } else if (message.kind == MessageKind::PlaySound) {
        if (const auto* sound = as<Resource>(static_cast<const PlaySound&>(message).sound.get()))
            world.hear(*this, {&sound->data, worldPoint(), worldSpeed().linear, false});
        return;
    } else if (message.kind == MessageKind::Spawn) {
        world.spawn(static_cast<const Spawn&>(message), worldPlace(), worldSpeed(), frame.get(), this);
        return;
    }
    Object::receive(message, delivery);
}

Delivery Func::deliveryOf(const physics::Contact& contact) {
    return {{contact.middle, physics::bringZ(contact.normal)}, {}, contact.other->owner, nullptr};
}

void Func::send(MessageList& list, Frame* from) {
    if (list.empty()) return;
    const Delivery delivery{worldPlace(), worldSpeed(), nullptr, nullptr};
    world.send(list, this, from, &delivery);
}

physics::Pose Func::worldPlace() const {
    if (!frame) return {};
    const physics::Pose& at = frame->place();
    if (shared->onBentFrame && frame->body) return {softPoint(*frame->body, shared->place.position), multiply(at.turn, shared->place.turn)};
    return multiply(at, shared->place);
}

physics::V3 Func::worldPoint() const {
    if (!frame) return {};
    if (shared->onBentFrame && frame->body) return softPoint(*frame->body, shared->place.position);
    return point(frame->place(), shared->place.position);
}

physics::Motion Func::worldSpeed() const {
    if (!frame) return {};
    physics::Motion out = frame->speed();
    const physics::V3 arm = rotate(frame->place().turn, shared->place.position);
    out.linear += cross(out.angular, arm);  // 0x1e41f0
    return out;
}

}  // namespace rerun::world

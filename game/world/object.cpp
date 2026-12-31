#include "world/object.h"

#include "world/pack.h"
#include "world/world.h"

namespace rerun::world {

Object::Object(World& w) : world(w), id(w.nextId_++), previous_(w.last_) {
    (previous_ ? previous_->next_ : w.first_) = this;
    w.last_ = this;
}

Object::~Object() {
    (previous_ ? previous_->next_ : world.first_) = next_;
    (next_ ? next_->previous_ : world.last_) = previous_;
}

// A target in a pack's file is the shared half. The copy that is meant is the one that the message comes from.
void Object::receive(const Message& message, const Delivery& delivery) {
    if (!delivery.sender) return;
    Pack* pack = nullptr;
    if (const auto* func = as<Func>(delivery.sender)) pack = func->pack();
    else if (auto* p = as<Pack>(delivery.sender)) pack = p;
    else if (const auto* frame = as<Frame>(delivery.sender)) pack = frame->pack.get();
    if (!pack) return;

    if (as<SharedFunc>(this)) {
        for (const Ref<Func>& func : pack->funcs)
            if (func->shared.get() == this) {
                const Ref<Func> keep = func;
                keep->receive(message, delivery);
                return;
            }
    } else if (as<SharedPack>(this)) {
        pack->receive(message, delivery);
    } else if (as<SharedFrame>(this)) {
        for (const Ref<Frame>& frame : pack->frames)
            if (frame->shared.get() == this) {
                const Ref<Frame> keep = frame;
                keep->receive(message, delivery);
                return;
            }
    }
}

void Message::state(StateHash& h) const { h.add(target); }
void Command::drop() {
    Message::drop();
    for (MessageList& list : lists) list.clear();
}
void PlaySound::drop() {
    Message::drop();
    sound = {};
}
void Spawn::drop() {
    Message::drop();
    messages.clear();
}
void Damage::drop() {
    Message::drop();
    victim = {};
    damager = {};
}

}  // namespace rerun::world

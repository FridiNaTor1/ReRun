#include "world/events.h"

#include <algorithm>

#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {

void World::raise(const GameEvent& event) {
    const auto all = listeners.at(event.what);
    for (const Ref<EventHandler>& handler : all) handler->event(event);
}

void SharedEventHandler::load(Fields& f) {
    first = f.byte(0x34);
    last = f.byte(0x35);
    messages = f.messages(0x38);
}

void EventHandler::runs(bool on) {
    if (on) return listen();
    for (auto& list : world.listeners)
        if (const auto it = std::find(list.begin(), list.end(), this); it != list.end()) list.erase(it);
}

void EventHandler::listen() {
    const auto& s = static_cast<const SharedEventHandler&>(*shared);
    for (uint32_t i = s.first; i <= s.last; i++) listenFor(i);
}

void EventHandler::listenFor(uint32_t event) {
    if (!acts()) return;
    auto& list = world.listeners.at(event);
    if (std::find(list.begin(), list.end(), this) == list.end()) list.emplace_back(this);
}

void EventHandler::event(const GameEvent& event) {
    world.send(static_cast<SharedEventHandler&>(*shared).messages, event.pack, event.frame, &event.delivery);
}

}  // namespace rerun::world

#include "pita/classes.h"

#include <algorithm>

namespace rerun::pita {

const ClassInfo* findClass(uint32_t id) {
    const auto list = classes();
    const auto it = std::lower_bound(list.begin(), list.end(), id, [](const ClassInfo& c, uint32_t v) { return c.id < v; });
    return it != list.end() && it->id == id ? &*it : nullptr;
}

const ClassInfo* findClass(std::string_view name) {
    for (const ClassInfo& c : classes())
        if (c.name == name) return &c;
    return nullptr;
}

const BehaviourClass* findBehaviour(std::string_view name) {
    for (const BehaviourClass& b : behaviours())
        if (b.name == name) return &b;
    return nullptr;
}

bool isA(const ClassInfo& info, uint8_t id) {
    for (const ClassInfo* c = &info; c; c = findClass(c->parent))
        if (c->id == id) return true;
    return false;
}

}  // namespace rerun::pita

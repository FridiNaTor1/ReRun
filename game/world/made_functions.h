#pragma once

#include <stdexcept>
#include <vector>

#include "pita/pack.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

// Functions for packs of a disc that lacks them, with values from another disc
namespace rerun::world {

using Values = std::vector<pita::Value>;
using Objects = std::vector<Ref<Object>>;

inline Ref<SharedFunc> functionFor(World& world, std::string_view name, const Values& values, const Objects& objects = {}) {
    const auto* made = findFuncClass(name);
    if (!made) throw std::logic_error("missing function " + std::string(name));
    Ref<SharedFunc> shared = made->makeShared(world);
    shared->made = made;
    Fields f(values, objects, name);
    shared->load(f);
    return shared;
}

inline Func& addFunction(Pack& pack, const Ref<SharedFunc>& shared, const Values& values = {}, const Objects& objects = {}) {
    Ref<Func> func = shared->made->make(pack.world);
    func->shared = shared;
    func->frame = pack.frames.front().get();
    Fields f(values, objects, shared->className());
    func->load(f);
    pack.funcs.push_back(func);
    return *func;
}

}  // namespace rerun::world

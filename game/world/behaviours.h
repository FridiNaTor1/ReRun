#pragma once
// Which class of ours stands for which of the original's functions. Behaviours go by the name of their class ("rh_bomb"),
// the engine's own by theirs ("rtf_timer"). Each is one file, game/funcs/<name>.cpp, that ends with
//     RERUN_FUNC(rh_bomb, Shared, Bomb);
// The build makes the list of them from the names of the files (game/CMakeLists.txt): nothing else to enter anywhere.
#include <string_view>

#include "world/pack.h"

namespace rerun::world {

struct FuncClass {
    std::string_view name;
    SharedFunc* (*makeShared)(World&);
    Func* (*make)(World&);
};

const FuncClass* findFuncClass(std::string_view name);  // null: not here yet

template <typename Shared, typename Instance>
constexpr FuncClass funcClass(std::string_view name) {
    return {name, [](World& w) -> SharedFunc* { return new Shared(w); }, [](World& w) -> Func* { return new Instance(w); }};
}

#define RERUN_FUNC(name, Shared, Instance)          \
    namespace funcs {                               \
    extern const FuncClass name;                    \
    constinit const FuncClass name = funcClass<Shared, Instance>(#name); \
    }

}  // namespace rerun::world

#include "world/behaviours.h"

namespace rerun::world {

// A list, not registration at the program's start: its order must not depend on the linker. The last one is null
extern const FuncClass* const kFuncClasses[];

const FuncClass* findFuncClass(std::string_view name) {
    for (const FuncClass* const* c = kFuncClasses; *c; c++)
        if ((*c)->name == name) return *c;
    return nullptr;
}

}  // namespace rerun::world

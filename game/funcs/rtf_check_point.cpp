// A gate on the ways through an arena. Only data: races, paths and drivers read it.
#include "funcs/path.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {

void SharedCheckPoint::load(Fields& f) {
    halfWidth = f.number(0x34);
    free = f.number(0x38);
    height = f.number(0x3c);
    pull = f.number(0x40);
    for (uint16_t i = 0; i < 4; i++) flags[i] = f.byte(static_cast<uint16_t>(0x44 + i));
    messages = f.messages(0x48);
}

void CheckPoint::load(Fields& f) {
    messages = f.messages(0x14);
    for (const Ref<Object>& path : f.list(0x18)) pathsOut.emplace_back(path.get());
}

RERUN_FUNC(rtf_check_point, SharedCheckPoint, CheckPoint);

}  // namespace rerun::world

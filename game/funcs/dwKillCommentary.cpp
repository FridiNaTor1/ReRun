#include "funcs/kill_commentary.h"

#include <algorithm>

#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

void KillCommentary::Shared::load(world::Fields& f) {
    Weapon::Shared::load(f);
    f("message0", messages[0]), f("message1", messages[1]), f("message2", messages[2]), f("message3", messages[3]);
    slot = 0;  // 0x5bf60
}

int KillCommentary::Shared::count() const { return static_cast<int>(std::find(lines.begin(), lines.end(), 0) - lines.begin()); }

void KillCommentary::setLines(const std::array<int, 4>& lines) {
    auto& own = static_cast<Shared&>(*shared);
    for (size_t i = 0; i < lines.size(); i++)
        if (lines[i]) own.lines[i] = lines[i];
    const auto n = static_cast<uint32_t>(own.count());
    for (uint32_t i = 0; i < n; i++) std::swap(own.lines[i], own.lines[world.random.next() % n]);
}

int KillCommentary::killLine() {
    auto& own = static_cast<Shared&>(*shared);
    const int first = own.lines[0], n = own.count();
    if (n > 1) std::rotate(own.lines.begin(), own.lines.begin() + 1, own.lines.begin() + n);
    return first;
}

void KillCommentary::state(world::StateHash& h) const {
    Weapon::state(h);
    for (const int line : static_cast<const Shared&>(*shared).lines) h.add(line);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dwKillCommentary, rerun::funcs::KillCommentary::Shared, rerun::funcs::KillCommentary);
}

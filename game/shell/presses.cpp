#include "shell/presses.h"

#include <utility>

namespace rerun::shell {

std::array<Hands, kSeats> Presses::take(const std::array<Hands, kSeats>& hands, Shown shown) {
    constexpr bool Hands::*kKeys[] = {&Hands::accept, &Hands::back, &Hands::key, &Hands::done, &Hands::again, &Hands::start, &Hands::friends, &Hands::help,
                                      &Hands::up, &Hands::down, &Hands::left, &Hands::right};
    static_assert(std::size(kKeys) == std::tuple_size_v<decltype(keys_)>);
    auto out = hands;
    const bool begins = shown_.what.empty(), opens = shown != shown_;
    shown_ = std::move(shown);
    for (size_t k = 0; k < keys_.size(); k++) {
        Key& key = keys_[k];
        const auto pressed = [&] {  // by somebody, a moment ago
            for (const int steps : key.held)
                if (steps && steps <= kPress) return true;
            return false;
        };
        if (opens) {
            key.opened = pressed();
            for (size_t p = 0; p < kSeats; p++) key.spent[p] = key.held[p] != 0;
        }
        const auto before = key.held;
        for (size_t p = 0; p < kSeats; p++)
            if (!(hands[p].*kKeys[k])) key.held[p] = 0, key.spent[p] = false;
        if (!pressed()) key.opened = false;
        for (size_t p = 0; p < kSeats; p++) {
            if (!(hands[p].*kKeys[k])) continue;
            if (!before[p]) key.spent[p] = begins || ((key.opened || !shown_.apart) && pressed());
            key.held[p]++;
        }
        for (size_t p = 0; p < kSeats; p++)
            if (key.spent[p]) out[p].*kKeys[k] = false;
    }
    return out;
}

}  // namespace rerun::shell

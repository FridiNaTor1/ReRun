#include "online/session/effects.h"

#include <algorithm>

#include "pita/parts.h"

namespace rerun::online::session {
namespace {

// A corrected collision can fall a little before or after the prediction.
// At 30 steps/s two steps are 67 ms. No two confirmed calls are merged.
constexpr uint32_t kNearby = 2;

}  // namespace

void Effects::clear() {
    advanced = false;
    heard.clear();
    spoken.clear();
    shaken.clear();
}

void Effects::replay() {
    for (auto& item : played_) item.matched = false;
}

bool Effects::first(Key key, uint32_t step, bool certain) {
    auto best = played_.end();
    uint32_t distance = kNearby + 1;
    for (auto it = played_.begin(); it != played_.end(); ++it) {
        if ((!certain && it->matched) || it->key != key) continue;
        const auto apart = it->step > step ? it->step - step : step - it->step;
        if (apart >= distance) continue;
        best = it;
        distance = apart;
        if (!distance) break;
    }
    if (best == played_.end()) {
        if (!certain) played_.push_back({key, step, true});
        return true;
    }
    if (certain) played_.erase(best);
    else best->matched = true;
    return false;
}

const pita::Object* Effects::clip(const pita::Object& sound) {
    const Clip key{pita::soundFile(sound), sound.word(0x14), sound.word(0x18), sound.word(0x1c),
                   sound.word(0x20), sound.byte(0x2c), sound.byte(0x2e)};
    auto [at, inserted] = clips_.try_emplace(key);
    if (inserted) {
        auto& copy = at->second;
        copy.info = sound.info;
        copy.behaviour = sound.behaviour;
        copy.name = sound.name;
        copy.values = std::vector<pita::Value>(sound.values);
    }
    return &at->second;
}

void Effects::take(const world::World& world, uint32_t step, bool certain) {
    advanced = true;
    // The end stops all sounds but the winner's. It is heard when the end is certain: begun earlier, it would be stopped by its own end
    if (!certain && world.result.over) return;
    if (certain) std::erase_if(played_, [step](const Played& p) { return p.step + kNearby < step; });
    // The mixer wants loop updates from the last visible step only, even
    // if this pass played a whole group of steps. Single sounds accumulate.
    std::erase_if(heard, [](const world::Heard& h) { return h.loop != 0; });
    for (auto h : world.heard) {
        h.sound = clip(*h.sound);
        if (h.loop || first({Kind::Noise, h.source, h.sound, 0}, step, certain)) heard.push_back(h);
    }
    for (const auto& s : world.spoken) {
        const uint32_t what = (uint32_t(s.character) << 16) | (uint32_t(s.line) << 8) | static_cast<uint8_t>(s.variant);
        if (first({Kind::Speech, s.once, nullptr, what}, step, certain)) spoken.push_back(s);
    }
    for (const auto& s : world.shaken)
        if (first({Kind::Pad, static_cast<uint32_t>(s.player), nullptr, s.rank}, step, certain)) shaken.push_back(s);
}

}  // namespace rerun::online::session

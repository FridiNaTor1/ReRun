#pragma once
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "world/world.h"

namespace rerun::online::session {

// One pass through a number of steps can overlap an earlier prediction.
// Count identical occurrences separately, including several on one step.
class Effects {
public:
    void clear();  // once per displayed frame
    void replay();  // once per new prediction
    void take(const world::World& world, uint32_t step, bool certain);

    bool advanced = false;  // only update the mixer after a simulation step
    std::vector<world::Heard> heard;
    std::vector<world::Spoken> spoken;
    std::vector<world::Shaken> shaken;

private:
    enum class Kind { Noise, Speech, Pad };
    struct Key {
        Kind kind;
        uint32_t source;
        const pita::Object* sound;
        uint32_t variant;
        bool operator==(const Key&) const = default;
    };
    struct Played {
        Key key;
        uint32_t step;
        bool matched;
    };
    bool first(Key key, uint32_t step, bool certain);
    std::vector<Played> played_;

    // Instance sounds can be in the slice. The sound output caches by
    // address and has to keep working even after a restore.
    using Clip = std::tuple<std::string, uint32_t, uint32_t, uint32_t, uint32_t, uint8_t, uint8_t>;
    std::map<Clip, pita::Object> clips_;
    const pita::Object* clip(const pita::Object& sound);
};

}  // namespace rerun::online::session

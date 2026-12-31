#pragma once
// Goes along the paths of a pack, one after the other (jh_PathController); what moves along them asks it for places.
#include <vector>

#include "funcs/path.h"

namespace rerun::world {

class PathController final : public Func {
public:
    using Func::Func;

    // +14: the pack with the paths, if not a target's
    Weak<Object> own;
    uint8_t kind = 0;                // +1c: nearest() looks at paths of this kind only
    bool ready = false;              // +20
    bool round = false;              // +21: the last path leads back to the first
    Weak<Pack> pack_;                // +24
    std::vector<Weak<Path>> paths;   // +28
    float stepLength = 0;            // +2c: of next(), in paths
    int32_t index = 0;               // +30
    float part = 0;                  // +34: of path `index`

    void load(Fields&) override;
    void state(StateHash&) const override;
    void packActive(bool active) override;

    void advance(double by);          // 0xfc8b0: so many paths on, or back
    void seek(float ofAll);           // 0xbd950: to this part of the whole way, 0 to 1
    physics::Pose place() const;      // where it is now
    physics::Pose next();             // 0xbdf60: a step on, and the place there
    // The place on the paths that is nearest to this one, as if they were straight. 0xfc9a0
    struct Nearest {
        physics::Pose place;
        int32_t index = 0;
        float part = 0;
    };
    Nearest nearest(const physics::V3& to) const;
    float partOfAll(const Nearest& at) const;  // 0xc1550: 0 to 1
    int count() const { return static_cast<int>(paths.size()); }

private:
    int32_t whole(double number) const;
    void find();                      // 0xfd100
    void take(Pack* pack);            // 0xfce20
    void clear();                     // 0xfcdc0
};

struct SharedPathController final : SharedFunc {
    using SharedFunc::SharedFunc;
    bool ofTarget = false;                // +34: the paths of a target's pack
    int32_t group = 0, number = 0;        // +38, +3c
    bool flat = false;                    // +40: distances without height
    void load(Fields&) override;
};

}  // namespace rerun::world

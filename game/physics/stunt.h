#pragma once
// The moves that a car has in the versions after the Xbox's (RuleSet::Overdrive): forward flip, hop, dodge to the side, turbo, and the shield that a dodge
// gives. All addresses in here are the HD version's (PS3, Europe)
#include <cstdint>

#include "physics/body.h"

namespace rerun::physics {

class Car;
struct CarControl;

enum class Stunt : uint8_t { Flip, Hop, Dodge, Boost };

// What a player's hands want in this step
struct StuntWish {
    f32 up;    // 1 a flip, -1 a hop
    f32 left;  // 1 to the left, -1 to the right
    bool boost = false;
    bool leftShoulder = false, rightShoulder = false;  // alone a dodge, but only in the third step; both together a flip
};

struct Stunts {
    static constexpr uint8_t kMost = 5;  // turbos in stock
    static constexpr uint8_t kHit = 4;   // steps

    int8_t up = 0, left = 0;  // +11c, +11d: what the stick was last taken for
    bool boost = false;       // +11e: the button is down
    uint8_t stock = 0;        // +11f: turbos
    uint8_t shield = 0;       // +120: steps that it still lasts
    bool doing = true;        // +121: since the last stunt it has not stood on all its wheels. A new car begins so (0x2891b4)
    uint8_t shoulder = 0;     // +122: steps that one of the two is held
    bool stood = false;       // +3d: in the step before it touched the ground
    bool lies = false;        // +3e: something else of it than a wheel lies on the ground
    uint8_t hit = 0;          // +3f: steps since it ran into something or was hurt in which it does not right itself
    bool backs = false;       // +3c: the brake drives it backwards

    void protect(double seconds);  // 0x287778
    void endStep(bool shoots);     // 0x28c4d4

    // 0x289cc0, 0x28a92c to 0x28aa6c, 0x28ae34: which of them begin; never `up` and `left` both
    struct Begins {
        int up = 0, left = 0;
        bool boost = false;
        f32 side;  // how far the stick is out
    };
    Begins begin(const StuntWish& wish, bool helpless);
};

// 0x28aae8: at once half of what it lacks to twice its top speed, and what the driver steers on top
void boost(Car& car);
// 0x27fd30: throws a car up and over. `way`: where to, 0: only up; `seconds`: how long the flight is to last where the ground is near; `keeps`: how much
// of its speed; `rolls`: with a `way` it goes over once in the air, and the driver loses it for longer. `gravity`: along z
void throwOver(Car& car, const V3& way, double seconds, double keeps, bool rolls, const V3& up, double gravity);
// The same for anything that stands on the ground, whose normal is `ground` (0: in the air); its driver loses it for thrown(). `rolls`: without a `way`
// it still goes over once when it stands nearly upright
void throwOver(Frame& frame, const V3& ground, const V3& way, double seconds, double keeps, bool rolls, const V3& up, double gravity);
CarControl thrown(bool rolls, double seconds);
// 0x2786d8: pushes a frame at a point until that moves so fast along `way`; nothing when it does already
void pushTo(Frame& frame, const V3& at, const V3& way, double speed);

}  // namespace rerun::physics

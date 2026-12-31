#pragma once
// piLaunch\<music>.bin: the beats of a piece of music. Loader in the original: 0x1f0ab0.
#include <vector>

#include "io/byte_reader.h"

namespace rerun {

struct BeatMarks {
    struct Mark {
        float time;      // seconds
        float strength;  // 0 to about 1
    };
    float beatsPerSecond = 0;
    std::vector<Mark> marks;
};

BeatMarks readBeatMarks(Bytes file);

}  // namespace rerun

#include "data/beat_marks.h"

namespace rerun {

BeatMarks readBeatMarks(Bytes file) {
    if (file.size() % 8 != 4) throw FormatError("not a list of beats");
    ByteReader in(file);
    BeatMarks out;
    out.beatsPerSecond = in.f32();
    while (in.left()) {
        BeatMarks::Mark mark;
        mark.time = in.f32();
        mark.strength = in.f32();
        if (!out.marks.empty() && !(mark.time >= out.marks.back().time)) throw FormatError("beats are out of order");
        out.marks.push_back(mark);
    }
    return out;
}

}  // namespace rerun

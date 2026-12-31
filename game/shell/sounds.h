#pragma once
// What the menus ask of the sound: somebody else plays it. Names are the ones of the disc without folder and ending.
#include <string_view>

namespace rerun {
class LevelData;
}

namespace rerun::shell {

class Sounds {
public:
    virtual ~Sounds() = default;
    virtual void play(std::string_view name) = 0;   // once; the same name again: once more, over the first
    virtual void music(std::string_view name) = 0;  // after what plays, again and again until something else is asked for
    virtual void once(std::string_view name, std::string_view after) = 0;  // music() of both: the second waits
    virtual void endMusic() = 0;                     // 0x1ee4d0
    virtual void endEffects(float seconds) = 0;      // 0x1ee1e0: every other sound stops so much later. The music goes on
    virtual void from(const LevelData& data) = 0;    // where the names of play() are
    virtual void film(const LevelData& film, std::string_view name, float loudness) = 0;  // a film's sound and speech, once; endEffects() ends it too
};

}  // namespace rerun::shell

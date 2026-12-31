#pragma once
// Any number of sounds at once into two channels. The game says what plays from its own thread, the sound device (or a test) takes
// the samples from another. It knows nothing of the device: what it makes goes where mix() is told.
#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

#include "audio/ears.h"
#include "audio/room.h"
#include "audio/samples.h"

namespace rerun::audio {

struct Voicing {
    float gain = 1;               // of the samples
    float pitch = 1;              // 2: twice as fast
    std::optional<Vec3> from;     // the direction it comes from: ahead, left, up. None: the same in both ears, or the samples' own two channels
    float echo = 0;               // how loud the room hears it
};

class Mixer {
public:
    static constexpr int kRate = 48000;
    using Voice = uint64_t;  // 0: none

    Voice play(std::shared_ptr<const Samples> samples, const Voicing& voicing, bool loops = false, double fromSecond = 0);
    void change(Voice voice, const Voicing& voicing);
    void end(Voice voice, float seconds = 0);  // as it is until then, and gone
    void endAll();
    void room(const std::optional<RoomSound>& sound);  // where it all sounds; none: in the open
    bool plays(Voice voice) const;
    double second(Voice voice) const;  // how far it is in its samples
    size_t count() const;

    void mix(float* out, int frames);  // interleaved, left first
    // How much the last sounds had to be made quieter so that they fit, 1 not at all
    float squeeze() const;

private:
    static constexpr int kPart = 64;     // frames that are made at a time
    static constexpr size_t kLate = 64;  // more than the way around the head
    struct Heard {  // by one ear
        float gain = 0, delay = 0, highs = 1, behind = 1;
    };
    struct Playing {
        std::shared_ptr<const Samples> samples;
        bool loops = false, placed = false;
        double at = 0;                 // the next frame of the samples
        float pitch = 1, wantedPitch = 1;
        std::array<Heard, 2> now, wanted;
        float echo = 0, wantedEcho = 0;
        int turning = 0;               // frames until `now` is what is wanted
        int64_t left = -1;             // frames until it ends; -1 it does not
        std::array<EarFilter, 2> filters;
        std::array<float, kLate> line{};  // what the ears have not heard yet
        size_t lineAt = 0;
    };

    static void want(Playing& playing, const Voicing& voicing);
    bool add(Playing& playing, float* out, float* toRoom, int frames);  // false: over

    mutable std::mutex mutex_;
    std::unordered_map<Voice, Playing> voices_;
    Voice last_ = 0;
    std::vector<float> taken_;
    std::unique_ptr<Room> room_;
    float squeeze_ = 1;
};

}  // namespace rerun::audio

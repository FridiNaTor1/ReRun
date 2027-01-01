#pragma once
// What the menus and a match let us hear: from names and World::hear to the voices of the mixer (the original's piXSound, 0x1e0000 to
// 0x1f3000). It only listens: nothing of it comes back into the game.
#include <array>
#include <future>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "audio/mixer.h"
#include "data/speech.h"
#include "shell/sounds.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun {
class Disc;
}

namespace rerun::sound {

struct Volumes {  // of the options page, 0 to 1
    float music = 0.5f, effects = 0.5f, voices = 0.5f;
};

class Output final : public shell::Sounds {
public:
    // `waits`: for a piece of music to be read, so that every run gives the same samples; else it begins when it is there
    explicit Output(const Disc& disc, bool waits = false) : disc_(disc), waits_(waits), any_(waits ? 1 : std::random_device{}()) {}

    // The one that makes the sound: for the device or a file
    audio::Mixer& mixer() { return mixer_; }
    void setVolumes(const Volumes& volumes);

    // The menus
    void play(std::string_view name) override;
    void music(std::string_view name) override;
    void once(std::string_view name, std::string_view after) override;
    void endMusic() override;
    void endEffects(float seconds) override;
    void from(const LevelData& data) override;
    void film(const LevelData& film, std::string_view name, float loudness) override;

    // A match from its first moment to its last: the arena must stay as long. The menus may be heard at any time in between
    // `from`: the disc that it is from, when that is not the menus'
    void enter(const LevelData& arena, const Disc* from = nullptr);
    // After every step. `ears`: the players who look at this machine's screen; everything is heard from the nearest of their cameras
    void step(const world::Picture& picture, std::span<const world::Heard> heard, std::span<const world::Spoken> spoken, std::span<const size_t> ears, bool over);
    // For a replay. Another moment of the match follows: what was said counts for nothing. And whether its steps come at the match's own pace, or the
    // music goes on by itself
    void jumped();
    void paced(bool on) { paced_ = on; }
    void leave();
    // Also while no match runs: a piece of the menus gives way to the next one
    void menuStep();

private:
    using Clips = std::unordered_map<std::string, std::shared_ptr<const audio::Samples>>;
    struct Loop {
        audio::Mixer::Voice voice = 0;
        const pita::Object* sound = nullptr;
        float volume = 1, pitch = 1;
        bool asked = false;
    };
    struct Reach {
        float nearest, farthest;
    };

    std::shared_ptr<const audio::Samples> clip(const LevelData* data, Clips& clips, std::string_view name);
    // Read from the disc beside the game
    struct Piece {
        std::string name;
        std::future<std::shared_ptr<const audio::Samples>> coming;
        std::shared_ptr<const audio::Samples> samples;
    };
    Piece read(std::string_view name) const;
    bool ready(Piece& piece) const;  // it is read, or there is none
    float loudness(float volume) const { return volume * effectsNow_ * scene_; }
    void hearOnce(const world::Heard& sound);
    void hearLoop(const world::Heard& sound);
    void speak(std::span<const world::Spoken> spoken, uint32_t step);
    void say(const world::Spoken& what, float distance, uint32_t step);
    void playMusic(const world::SeenMusic& music, uint32_t step);
    float musicGain() const;

    const Disc& now() const { return from_ ? *from_ : disc_; }

    const Disc& disc_;
    const Disc *from_ = nullptr, *spoke_ = nullptr;  // the arena's and the speech's, if that is not disc_
    bool paced_ = true;
    const bool waits_;
    audio::Mixer mixer_;
    Volumes volumes_;
    const LevelData *menus_ = nullptr, *arena_ = nullptr;
    Clips menuClips_, arenaClips_;
    std::unordered_map<const pita::Object*, Reach> reach_;  // that a pack has changed (dp_soundManager)
    std::unordered_map<uint32_t, Loop> loops_;
    std::vector<audio::Mixer::Voice> effects_;  // every voice but the music

    std::string wanted_;  // of the menus
    Piece piece_;         // that plays or is to begin
    audio::Mixer::Voice music_ = 0;
    float musicScene_ = 1;                // 0x2b49e0

    std::future<Speech> speechComing_;
    std::optional<Speech> speech_;
    audio::Mixer::Voice speaking_ = 0;                                // one driver at a time (0x2cb308)
    std::array<std::vector<uint8_t>, Speech::kEvents> nextLine_;      // by the driver: 0x2cb258
    std::optional<world::Spoken> waiting_;                            // 0x2cb30c
    std::set<std::array<uint32_t, 3>> said_;                          // `Spoken::once`, line, variant
    uint32_t waitsUntil_ = 0;                                         // 0x2cb310, a step
    std::mt19937 any_;

    std::vector<world::SeenCamera> ears_;
    physics::V3 earSpeed_;                // 0x2cad14
    float scene_ = 1, effectsNow_ = 0.5f;  // 0x2b49e4; 0x2b49d8
    int sinceOver_ = -1;                  // steps
};

}  // namespace rerun::sound

#include "sound/output.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#include "data/disc.h"
#include "io/text.h"
#include "pita/parts.h"
#include "platform/log.h"
#include "sim_rate.h"
#include "sound/hearing.h"
#include "sound/music.h"

namespace rerun::sound {
namespace {

using audio::Mixer;
using physics::V3;

constexpr uint8_t kPlaced = 1, kSpeech = 2, kMusic = 3;  // rt_sound +2c: 0 is heard the same everywhere
// The console's library makes sounds without a place, music too, 6 dB softer (0x24ee4f). One with a place goes through the chip's
// filters instead; what they take away is not in the program. Taken to be the same: that is what the library's difference is good for
constexpr float kRoom = 0.501187f;
constexpr float kLoopReach = 1.5f;         // 0x282cec: a loop goes on so much farther than a sound that is played once
constexpr float kAfterLoop = 0x200000 * 1e-7f, kEffectsEnd = 1.048576f;  // 0x1ee0d0; 0x1ee1e0
constexpr float kSpeechReach = 48, kSpeechFull = 16;  // 0x1efda0; 0x1ee3c0 with 128
constexpr uint32_t kSpeechWaits = kStepsPerSecond * 3 / 4;
constexpr float kBesideSpeech = 0.75f;     // 0x1f01dc
constexpr float kOpeningEffects = 0.625f;  // 0x198bcb
constexpr float kAstray = 0.25f;           // ours: the music may be so many seconds away from its beat before it is put right

Vec3 plain(const V3& v) { return {v.x.value(), v.y.value(), v.z.value()}; }

}  // namespace

void Output::setVolumes(const Volumes& volumes) {
    volumes_ = volumes;
    effectsNow_ = volumes.effects;
}

std::shared_ptr<const audio::Samples> Output::clip(const LevelData* data, Clips& clips, std::string_view name) {
    const auto [found, fresh] = clips.try_emplace(lowerText(name));
    if (fresh && data) {
        if (std::optional<Wave> wave = data->sound(name)) found->second = audio::samplesOf(std::move(*wave));
        else log::print("sound: the disc has no %s", found->first.c_str());
    }
    return found->second;
}

Output::Piece Output::read(std::string_view name) const {
    Piece out;
    out.name = name;
    if (name.empty()) return out;
    out.coming = std::async(std::launch::async, [disc = now(), title = out.name] { return readMusic(disc, title); });
    return out;
}

bool Output::ready(Piece& piece) const {
    if (!piece.coming.valid()) return true;
    if (!waits_ && piece.coming.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    try {
        piece.samples = piece.coming.get();
    } catch (const std::exception& wrong) {
        log::print("sound: %s: %s", piece.name.c_str(), wrong.what());
    }
    return true;
}

// ---- The menus

void Output::from(const LevelData& data) { menus_ = &data, menuClips_.clear(); }

// All their sounds are of the first kind, as loud as they are and at their own rate
void Output::play(std::string_view name) {
    if (const float gain = curve(volumes_.effects)) effects_.push_back(mixer_.play(clip(menus_, menuClips_, name), {gain * kRoom, 1, {}}));
}

void Output::film(const LevelData& film, std::string_view name, float loudness) {
    Clips own;  // the film goes when it is over, and is never played twice in a row
    if (const float gain = curve(volumes_.effects * loudness)) effects_.push_back(mixer_.play(clip(&film, own, name), {gain * kRoom, 1, {}}));
}

void Output::music(std::string_view name) {
    wanted_ = name;
    menuStep();
}

void Output::once(std::string_view name, std::string_view after) { music(name), music(after); }

float Output::musicGain() const { return curve(volumes_.music * musicScene_) * kRoom; }

// 0x1ee2f0: the piece that is wanted begins when the one before is at its end; without another one it begins again
void Output::menuStep() {
    if (arena_) return;
    if (mixer_.plays(music_)) return mixer_.change(music_, {musicGain(), 1, {}});
    const bool spent = music_ || (!piece_.coming.valid() && !piece_.samples);  // played, or there is none
    if (spent && wanted_ != piece_.name) piece_ = read(wanted_);
    music_ = 0;
    if (ready(piece_)) music_ = mixer_.play(piece_.samples, {musicGain(), 1, {}});
}

void Output::endMusic() {
    mixer_.end(music_);
    music_ = 0;
    wanted_.clear(), piece_ = {};
}

void Output::endEffects(float seconds) {
    for (const Mixer::Voice voice : effects_) mixer_.end(voice, seconds * kEffectsEnd);
    loops_.clear();
}

// ---- A match

void Output::enter(const LevelData& arena, const Disc* from) {
    endMusic();
    from_ = from, paced_ = true;
    if (arena_) endEffects(0);  // the match before; what the menus still have to say ends by itself
    arenaClips_.clear(), reach_.clear();
    arena_ = &arena;
    const std::optional<uint32_t> echo = pita::levelSettings(ownLevel(arena)).echo;
    mixer_.room(echo ? roomOf(*echo) : std::nullopt);
    scene_ = musicScene_ = 1, sinceOver_ = -1;
    waiting_.reset(), said_.clear();
    if (std::exchange(spoke_, from_) != from_) speech_.reset(), speechComing_ = {};
    if (speech_ || speechComing_.valid()) return;
    speechComing_ = std::async(std::launch::async, [disc = now()] { return Speech::read(disc); });
}

void Output::jumped() {
    endEffects(0.1f);
    scene_ = 1, sinceOver_ = -1, waitsUntil_ = 0;
    waiting_.reset(), said_.clear();
}

void Output::leave() {
    if (!arena_) return;
    endMusic();
    endEffects(0);
    arena_ = nullptr, from_ = nullptr;
    mixer_.room({});
    arenaClips_.clear(), reach_.clear();
    musicScene_ = 1;
}

void Output::step(const world::Picture& picture, std::span<const world::Heard> heard, std::span<const world::Spoken> spoken, std::span<const size_t> ears, bool over) {
    ears_.clear();
    if (picture.opening.touring && !picture.cameras.empty()) {  // where the picture is seen from, whoever sits here
        ears_.push_back(picture.cameras[ears.empty() ? 0 : picture.touringCamera(ears.front())]);
    } else {
        for (const size_t player : ears)
            if (player < picture.cameras.size()) ears_.push_back(picture.cameras[player]);
    }
    if (picture.end) ears_ = {picture.end->camera};
    earSpeed_ = ears_.empty() ? V3{} : ears_.front().speed;
    effectsNow_ = picture.opening.runs ? volumes_.effects * kOpeningEffects : volumes_.effects;
    std::erase_if(effects_, [&](Mixer::Voice voice) { return !mixer_.plays(voice); });

    if (over && sinceOver_ < 0) {  // 0x73f90: everything ends but the winner's sound, half as loud again
        sinceOver_ = 0;
        endEffects(0);
        scene_ = 1.5f;
        // Not simply the last one: whoever has his turn after the match's own object may still have fired in this step
        const auto winners = std::ranges::find(heard, true, &world::Heard::winners);
        heard = heard.subspan(static_cast<size_t>(winners - heard.begin()), winners == heard.end() ? 0 : 1);
    } else {
        speak(spoken, picture.step);
        scene_ = speaking_ ? kBesideSpeech : 1;
    }
    for (auto& [owner, loop] : loops_) loop.asked = false;
    for (const world::Heard& sound : heard) {
        const uint8_t kind = pita::soundLook(*sound.sound).kind;
        if (kind == kSpeech || kind >= kMusic) continue;  // speech does not come this way (0x1eed10), music by picture.music
        if (sound.farthest > 0) reach_[sound.sound] = {sound.nearest, sound.farthest};
        if (sound.loop) hearLoop(sound);
        else hearOnce(sound);
    }
    // The original's go on until somebody ends them, which its functions do whenever they stop
    std::erase_if(loops_, [&](const auto& loop) {
        if (!loop.second.asked) mixer_.end(loop.second.voice);
        return !loop.second.asked;
    });

    musicScene_ = picture.music.loudness;
    if (over) {  // 0x750ce: an eighth, and from four seconds on up again
        musicScene_ = std::clamp(0.125f + 0.2f * (static_cast<float>(sinceOver_) / kStepsPerSecond - 4), 0.125f, 1.0f);
        sinceOver_++;
    }
    playMusic(picture.music, picture.step);
}

// 0x1eed10. The place is where it is seen from the camera, and it stays there when that one turns
void Output::hearOnce(const world::Heard& sound) {
    const float gain = curve(loudness(sound.volume));
    if (gain <= 0) return;
    const pita::Object& own = *sound.sound;
    const pita::SoundLook look = pita::soundLook(own);
    audio::Voicing voicing{gain * kRoom, 1, {}};
    if (look.kind == kPlaced) {
        const auto reach = reach_.find(&own);
        const Reach r = reach == reach_.end() ? Reach{look.nearest, look.farthest} : reach->second;
        const Direction at = direction(ears_, sound.place);
        if (at.distance > r.farthest) return;
        voicing.gain *= overDistance(at.distance, r.nearest);
        voicing.echo = voicing.gain / kRoom;
        voicing.from = plain(at.from);
    }
    effects_.push_back(mixer_.play(clip(arena_, arenaClips_, pita::soundFile(own)), voicing));
}

// 0x1eefc0
void Output::hearLoop(const world::Heard& sound) {
    const auto found = loops_.find(sound.loop);
    const pita::Object& own = *sound.sound;
    const pita::SoundLook look = pita::soundLook(own);
    if (sound.ended) {  // 0x1ee0d0: half as loud for another fifth of a second
        if (found == loops_.end()) return;
        mixer_.end(found->second.voice, kAfterLoop);
        loops_.erase(found);
        return;
    }
    const auto reach = reach_.find(&own);
    const Reach r = reach == reach_.end() ? Reach{look.nearest, look.farthest} : reach->second;
    const Direction at = direction(ears_, sound.place);
    const float gain = curve(loudness(sound.volume));
    if (at.distance > r.farthest * kLoopReach || gain <= 0) return;  // not asked for: it stops, and begins anew
    audio::Voicing voicing{gain * kRoom, sound.pitch, {}};
    if (look.kind == kPlaced) {
        voicing.gain *= overDistance(at.distance, r.nearest);
        voicing.echo = voicing.gain / kRoom;
        voicing.from = plain(at.from);
        if (look.doppler) voicing.pitch *= doppler(at, sound.speed - earSpeed_);
    }
    Loop& loop = loops_[sound.loop];
    loop.asked = true;
    if (loop.voice && loop.sound == &own) return mixer_.change(loop.voice, voicing);
    if (loop.voice) mixer_.end(loop.voice);
    loop.sound = &own;
    loop.voice = mixer_.play(clip(arena_, arenaClips_, pita::soundFile(own)), voicing, true);
    effects_.push_back(loop.voice);
}

// 0x1f0020: at the end of a line comes the one that waits, said beside the camera
void Output::speak(std::span<const world::Spoken> spoken, uint32_t step) {
    if (speechComing_.valid() && (!spoken.empty() || waits_ || speechComing_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
        try {
            speech_ = speechComing_.get();
            for (uint32_t event = 0; event < Speech::kEvents; event++) {  // 0x1efb80: each driver begins anywhere
                nextLine_[event].resize(speech_->driverCount());
                for (uint8_t& line : nextLine_[event]) line = static_cast<uint8_t>(any_() % Speech::lineCount(event));
            }
        } catch (const std::exception& wrong) {
            log::print("sound: speech: %s", wrong.what());
        }
    }
    if (speaking_ && !mixer_.plays(speaking_)) {
        speaking_ = 0;
        if (const auto next = std::exchange(waiting_, {}); next && step <= waitsUntil_) say(*next, 1, step);
    }
    for (const world::Spoken& what : spoken) say(what, direction(ears_, what.place).distance, step);
}

// 0x1efda0. Without a side: only how far away it is counts (0x1ee3c0)
void Output::say(const world::Spoken& what, float distance, uint32_t step) {
    if (!speech_ || ears_.empty() || distance > kSpeechReach || what.line >= Speech::kEvents) return;
    const std::array<uint32_t, 3> key{what.once, what.line, static_cast<uint32_t>(what.variant)};
    if (what.once && said_.contains(key)) return;
    if (speaking_) {
        if (what.urgent && (!waiting_ || step > waitsUntil_)) waiting_ = what, waitsUntil_ = step + kSpeechWaits;
        return;
    }
    std::vector<uint8_t>& next = nextLine_[what.line];
    if (what.character >= next.size()) return;
    uint32_t line = static_cast<uint32_t>(what.variant);
    if (what.variant < 0) {
        line = next[what.character];
        next[what.character] = static_cast<uint8_t>((line + 1) % Speech::lineCount(what.line));
    }
    const uint32_t place = Speech::place(what.character, what.line, line);
    if (!speech_->has(place)) return;
    const float gain = curve(volumes_.voices * (distance > kSpeechFull ? std::sqrt(kSpeechFull / distance) : 1));
    speaking_ = mixer_.play(audio::samplesOf(speech_->line(place)), {gain * kRoom, 1, {}});
    effects_.push_back(speaking_);
    if (what.once) said_.insert(key);
}

// The beat leads (world/beat.h), and the music goes where it is
void Output::playMusic(const world::SeenMusic& music, uint32_t step) {
    if (music.name != piece_.name) {
        mixer_.end(music_);
        music_ = 0;
        piece_ = read(music.name);
    }
    if (!ready(piece_) || !piece_.samples) return;
    const double second = static_cast<double>(step - music.since) / kStepsPerSecond, whole = piece_.samples->seconds();
    if (mixer_.plays(music_)) {
        double astray = std::fmod(std::abs(mixer_.second(music_) - second), whole);
        astray = std::min(astray, whole - astray);
        if (astray < kAstray || !paced_) return mixer_.change(music_, {musicGain(), 1, {}});
        mixer_.end(music_, 0.05f);
    }
    music_ = mixer_.play(piece_.samples, {musicGain(), 1, {}}, true, second);
}

}  // namespace rerun::sound

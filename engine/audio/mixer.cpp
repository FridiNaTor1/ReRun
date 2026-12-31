#include "audio/mixer.h"

#include <algorithm>
#include <cmath>

namespace rerun::audio {
namespace {

constexpr int kTurn = Mixer::kRate / 100;  // a change of a voice comes in 10 ms: no steps in the sound
constexpr int kEnd = Mixer::kRate / 200;   // 5 ms to silence: no crack
constexpr float kMost = 0.97f;

// The curve through the two middle ones of four samples (Catmull, Rom)
float between(const float* s, size_t stride, float part) {
    const float a = s[0], b = s[stride], c = s[2 * stride], d = s[3 * stride];
    return b + 0.5f * part * (c - a + part * (2 * a - 5 * b + 4 * c - d + part * (3 * (b - c) + d - a)));
}

}  // namespace

void Mixer::want(Playing& playing, const Voicing& voicing) {
    playing.wantedPitch = std::max(0.0f, voicing.pitch);
    playing.wantedEcho = voicing.echo;
    for (Heard& ear : playing.wanted) ear.gain = voicing.gain;
    if (!playing.placed) return;
    const std::array<Ear, 2> ears = hear(voicing.from.value_or(Vec3{}), kRate);
    for (size_t e = 0; e < 2; e++) playing.wanted[e] = {voicing.gain, ears[e].delay, ears[e].highs, ears[e].behind};
}

Mixer::Voice Mixer::play(std::shared_ptr<const Samples> samples, const Voicing& voicing, bool loops, double fromSecond) {
    if (!samples || !samples->frames || !samples->rate) return 0;
    Playing playing;
    playing.loops = loops, playing.placed = voicing.from.has_value() && samples->channels == 1;
    playing.at = std::max(0.0, fromSecond * samples->rate);
    if (loops) playing.at = std::fmod(playing.at, static_cast<double>(samples->frames));
    playing.samples = std::move(samples);
    want(playing, voicing);
    playing.now = playing.wanted, playing.pitch = playing.wantedPitch, playing.echo = playing.wantedEcho;
    const std::lock_guard lock(mutex_);
    voices_.emplace(++last_, std::move(playing));
    return last_;
}

void Mixer::change(Voice voice, const Voicing& voicing) {
    const std::lock_guard lock(mutex_);
    const auto found = voices_.find(voice);
    if (found == voices_.end() || found->second.left >= 0) return;
    want(found->second, voicing);
    found->second.turning = kTurn;
}

void Mixer::end(Voice voice, float seconds) {
    const std::lock_guard lock(mutex_);
    const auto found = voices_.find(voice);
    if (found == voices_.end()) return;
    const int64_t left = std::max<int64_t>(kEnd, std::llround(static_cast<double>(seconds) * kRate));
    if (found->second.left < 0 || left < found->second.left) found->second.left = left;
}

void Mixer::endAll() {
    const std::lock_guard lock(mutex_);
    for (auto& [voice, playing] : voices_) playing.left = playing.left < 0 ? kEnd : std::min<int64_t>(playing.left, kEnd);
}

void Mixer::room(const std::optional<RoomSound>& sound) {
    auto room = sound ? std::make_unique<Room>(*sound, static_cast<float>(kRate)) : nullptr;
    const std::lock_guard lock(mutex_);
    room_.swap(room);
}

bool Mixer::plays(Voice voice) const {
    const std::lock_guard lock(mutex_);
    return voices_.contains(voice);
}

double Mixer::second(Voice voice) const {
    const std::lock_guard lock(mutex_);
    const auto found = voices_.find(voice);
    return found == voices_.end() ? 0 : found->second.at / found->second.samples->rate;
}

size_t Mixer::count() const {
    const std::lock_guard lock(mutex_);
    return voices_.size();
}

float Mixer::squeeze() const {
    const std::lock_guard lock(mutex_);
    return squeeze_;
}

bool Mixer::add(Playing& p, float* out, float* toRoom, int frames) {
    const Samples& samples = *p.samples;
    const size_t channels = samples.channels;
    const auto towards = [&](float& now, float wanted) { now = p.turning <= frames ? wanted : now + (wanted - now) * static_cast<float>(frames) / static_cast<float>(p.turning); };
    const std::array<Heard, 2> before = p.now;
    const float echoBefore = p.echo;
    if (p.turning > 0) {
        for (size_t e = 0; e < 2; e++) {
            towards(p.now[e].gain, p.wanted[e].gain), towards(p.now[e].delay, p.wanted[e].delay);
            towards(p.now[e].highs, p.wanted[e].highs), towards(p.now[e].behind, p.wanted[e].behind);
        }
        towards(p.pitch, p.wantedPitch), towards(p.echo, p.wantedEcho);
        p.turning = std::max(0, p.turning - frames);
    }
    const double speed = static_cast<double>(p.pitch) * samples.rate / kRate;

    // One sample before the first and two after the last are needed too; nothing sounds outside a sound that does not loop
    const auto first = static_cast<int64_t>(p.at) - 1;
    const auto count = static_cast<size_t>(static_cast<int64_t>(p.at + speed * frames) + 3 - first);
    taken_.assign(count * channels, 0.0f);
    const auto all = static_cast<int64_t>(samples.frames);
    for (int64_t at = first; at < first + static_cast<int64_t>(count);) {
        const int64_t from = p.loops ? (at % all + all) % all : at;
        if (from >= all) break;
        const int64_t many = std::min(first + static_cast<int64_t>(count) - at, from < 0 ? -from : all - from);
        if (from >= 0) samples.read(static_cast<size_t>(from), static_cast<size_t>(many), &taken_[static_cast<size_t>(at - first) * channels]);
        at += many;
    }

    const float step = 1.0f / static_cast<float>(frames);
    const auto end = [&](int i) {  // the last moments of a voice
        if (p.left < 0) return 1.0f;
        return std::clamp(static_cast<float>(p.left - i) / kEnd, 0.0f, 1.0f);
    };
    for (int i = 0; i < frames; i++) {
        const double at = p.at + speed * i - static_cast<double>(first);
        const auto whole = static_cast<size_t>(at);
        const float part = static_cast<float>(at - static_cast<double>(whole)), way = static_cast<float>(i) * step, close = end(i);
        const float* from = &taken_[(whole - 1) * channels];
        if (!p.placed) {
            for (size_t e = 0; e < 2; e++) out[2 * i + static_cast<int>(e)] += between(from + (channels > 1 ? e : 0), channels, part) * std::lerp(before[e].gain, p.now[e].gain, way) * close;
            continue;
        }
        p.line[p.lineAt] = between(from, 1, part);
        toRoom[i] += p.line[p.lineAt] * std::lerp(echoBefore, p.echo, way) * close;
        for (size_t e = 0; e < 2; e++) {
            const float delay = std::lerp(before[e].delay, p.now[e].delay, way);
            const auto late = static_cast<size_t>(delay);
            const float rest = delay - static_cast<float>(late);
            const float in = std::lerp(p.line[(p.lineAt - late) % kLate], p.line[(p.lineAt - late - 1) % kLate], rest);
            const float heard = p.filters[e].step(in, std::lerp(before[e].highs, p.now[e].highs, way), std::lerp(before[e].behind, p.now[e].behind, way));
            out[2 * i + static_cast<int>(e)] += heard * std::lerp(before[e].gain, p.now[e].gain, way) * close;
        }
        p.lineAt = (p.lineAt + 1) % kLate;
    }
    p.at += speed * frames;
    if (p.loops) p.at = std::fmod(p.at, static_cast<double>(all));
    if (p.left >= 0 && (p.left -= frames) <= 0) return false;
    // What is on its way around the head still comes
    return p.loops || p.at < static_cast<double>(all) + (p.placed ? kLate * speed : 0);
}

void Mixer::mix(float* out, int frames) {
    std::fill(out, out + 2 * frames, 0.0f);
    const std::lock_guard lock(mutex_);
    for (int done = 0; done < frames;) {
        const int part = std::min(kPart, frames - done);
        float* const here = out + 2 * done;
        std::array<float, kPart> toRoom{};
        std::erase_if(voices_, [&](auto& voice) { return !add(voice.second, here, toRoom.data(), part); });
        if (room_) room_->add(toRoom.data(), here, part);
        // Too loud for the numbers: quieter at once, and back within a fifth of a second
        float loudest = 0;
        for (int i = 0; i < 2 * part; i++) loudest = std::max(loudest, std::abs(here[i]));
        const float before = squeeze_, fits = loudest > kMost ? kMost / loudest : 1;
        squeeze_ = fits < before ? fits : std::min(fits, before + (1 - before) * static_cast<float>(part) / (0.2f * kRate));
        for (int i = 0; i < part; i++) {
            const float gain = std::lerp(before, squeeze_, std::min(1.0f, static_cast<float>(i) / 16));
            for (int e = 0; e < 2; e++) here[2 * i + e] = std::clamp(here[2 * i + e] * gain, -1.0f, 1.0f);
        }
        done += part;
    }
}

}  // namespace rerun::audio

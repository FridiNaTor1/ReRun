#pragma once
// What one player does in one step. The only thing besides MatchSetup that the simulation reads, so it is also what goes
// over the network and into a recording. The pages turn pads, keys and mouse into it.
#include <algorithm>
#include <cstdint>

namespace rerun::match {

struct PlayerInput {
    // -kFull to kFull. The original's record: 0x2bdee8, 0x2c bytes for each player
    static constexpr int16_t kFull = 32767;
    int16_t thrust = 0, turn = 0, pitch = 0, reverse = 0;  // +0, +8 (left is positive), +c, +10
    int16_t cameraX = 0, cameraY = 0;                      // +20, +24: looks to the sides and back

    enum Button : uint16_t {
        kPersonalWeapon = 1,  // +16, `trigger_0`
        kWeapon = 2,          // +17, `trigger_1`
        kTaunt = 4,           // `doTaunt` 0x18fda0
        kHorn = 8,            // `honkHorn` 0x18fe30
        kNearer = 16, kFarther = 32,  // `view_distance` 0x12dc70: the camera belongs to the game
        kSkip = 64,  // ends the opening (0x193f50): any of the pad's A, B, X, Y, start and back, or Enter, Escape, the space bar
        // The later versions' moves (RuleSet::Overdrive; with the Xbox's rules a step does not see them). A stick or a key dodges at once, a shoulder button
        // may become a flip together with the other one: which it is the game finds out
        kStuntUp = 256, kStuntDown = 512, kStuntLeft = 1024, kStuntRight = 2048, kBoost = 4096, kShoulderLeft = 8192, kShoulderRight = 16384,
    };
    // What the original calls when a button goes down. In the opening these are off (0x1847d0), and one that is still down after it does nothing
    static constexpr uint16_t kStunts = kStuntUp | kStuntDown | kStuntLeft | kStuntRight | kBoost | kShoulderLeft | kShoulderRight;
    static constexpr uint16_t kCalls = kTaunt | kHorn | kNearer | kFarther;
    // After pages or the opening, whose keys are the same, weapons wait 32 ticks (0x184dcf, 0x183390)
    static constexpr uint16_t kTriggers = kPersonalWeapon | kWeapon;
    static constexpr uint32_t kTriggersWait = 32;
    uint16_t buttons = 0;  // as long as they are held

    bool held(Button button) const { return buttons & button; }
    void release(uint16_t which) { buttons = static_cast<uint16_t>(buttons & ~which); }
    static int16_t axis(float value) {
        const float scaled = std::clamp(value, -1.0f, 1.0f) * static_cast<float>(kFull);
        return static_cast<int16_t>(scaled < 0 ? scaled - 0.5f : scaled + 0.5f);
    }
    static float value(int16_t axis) { return static_cast<float>(axis) / static_cast<float>(kFull); }

    bool operator==(const PlayerInput&) const = default;
};

}  // namespace rerun::match

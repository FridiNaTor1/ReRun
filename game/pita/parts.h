#pragma once
// What a pack of the disc says for the screen: its functions' pictures and numbers by their names
#include <string>
#include <string_view>
#include <variant>

#include "pita/pack.h"

namespace rerun::pita {

inline const Object* function(const Pack& pack, std::string_view name) {
    for (const uint32_t index : pack.functions)
        if (const Object& object = pack.objects.at(index); object.behaviour && object.behaviour->name == name) return &object;
    return nullptr;
}

inline const Object* referred(const Pack& pack, const Value* value) {
    const auto* reference = value ? std::get_if<Reference>(&value->data) : nullptr;
    return reference && reference->index < pack.objects.size() ? &pack.objects[reference->index] : nullptr;
}

inline const Object* referred(const Pack& pack, const Object& values, std::string_view field) { return referred(pack, values.find(field)); }

// The face of a car's driver; null: it has none
inline const Object* headOf(const Pack& car) {
    const Object* custom = function(car, "dp_CustomCar");
    return custom ? referred(car, *custom, "m1_IconTexture") : nullptr;
}
inline const std::string& pictureOf(const Object& texture) { return texture.text(0x44); }

// PS2 0x193880, called for both the opening and the winner. Without a
// display name, format the first 30 characters of the pack identifier.
inline std::string driverOf(const Pack& car) {
    const auto& name = car.packObject().text(0x70);
    if (!name.empty()) return name;
    std::string words = car.name.substr(0, 30);
    if (words.size() > 3) words.erase(0, 2);
    bool initial = true;
    for (char& c : words) {
        if (initial && c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        initial = c == '_';
        if (initial) c = ' ';
    }
    return words;
}
inline const Object* iconOf(const Pack& pack, const Object& weapon) { return referred(pack, weapon.find(uint16_t{0x54})); }

constexpr uint8_t kCarKind = 6;
inline uint8_t kindOf(const Pack& pack) { return pack.packObject().byte(0x3d); }

// Of dp_sprite's kin and of dwFireBallHack
inline const Object* spriteTexture(const Pack& pack, const Object& sprite) { return referred(pack, sprite.find(uint16_t{0x34})); }

struct SpriteLook {
    uint32_t width = 0, height = 0;  // numbers, or signals that give them
    uint8_t kind = 0;                // view::SpriteKind
    float nearer = 0;                // so many metres before its pack it ends
};
inline SpriteLook spriteLook(const Object& sprite) { return {sprite.word(0x38), sprite.word(0x3c), sprite.byte(0x44), sprite.number(0x48)}; }

struct SoundLook {
    float volume = 0, pitch = 0;
    float nearest = 0, farthest = 0;
    uint8_t kind = 0;
    bool doppler = false;
};
inline SoundLook soundLook(const Object& sound) {
    return {sound.number(0x14), sound.number(0x18), sound.number(0x1c), sound.number(0x20), sound.byte(0x2c), sound.byte(0x2e) != 0};
}
inline const std::string& soundFile(const Object& sound) { return sound.text(0x30); }

}  // namespace rerun::pita

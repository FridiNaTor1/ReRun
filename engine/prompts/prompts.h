#pragma once
// The pictures of buttons, keys and pads: Kenney's Input Prompts (THIRD_PARTY_NOTICES.md), for the game and the launcher
#include <array>
#include <optional>
#include <string>

#include "formats/image.h"
#include "prompts/family.h"
#include "prompts/source.h"

namespace rerun::input {

struct Prompt {
    std::string sheet;          // for promptSheet
    std::array<float, 4> part;  // of it, 0 to 1: left, top, right, bottom
};
// Keys and the mouse have the same picture whatever `family` is; a pad's part for the keyboard's is the Xbox's. Nothing: a key without a picture, for which its name must do
std::optional<Prompt> promptOf(Source source, Family family);

// A pad from the front, white with holes where its buttons are; nothing for the keyboard
struct PadPicture {
    std::string sheet;
    float shape;  // width : height
};
std::optional<PadPicture> padPictureOf(Family family);
// Where on it, 0 to 1 from the left and from the top; the shoulders' and triggers' are above its edge. The four of the cross have its middle, the press of a stick the stick's
std::optional<std::array<float, 2>> placeOf(Source source, Family family);

Image promptSheet(const std::string& sheet);  // with smaller ones of itself for small pictures

// SDL's name of it, in English; keys as the keyboard has them
std::string nameOf(Source source);

}  // namespace rerun::input

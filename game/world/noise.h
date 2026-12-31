#pragma once
// A number between 0 and 1 that wanders smoothly from place to place: what the later versions let their lightning flicker by (PS2 0x21dcf0)
namespace rerun::world {

double noise(double x, double y, double z);

}  // namespace rerun::world

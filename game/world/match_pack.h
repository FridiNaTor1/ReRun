#pragma once

namespace rerun::physics {
struct PackData;
}

namespace rerun::world {

class SharedPack;

// What a pack is and weighs, by the rules of the match and not by the disc
void matchPack(SharedPack& pack, bool overdrive);
void matchNumbers(physics::PackData& body, bool overdrive);

}  // namespace rerun::world

#pragma once
// Ours: a match with a time (match::Rules::minutes), for many cars online. When it is over the best has won, and of equal ones whoever is ahead first.
// Flag Rally by the original's rules counts no points: there nobody who is wrecked comes back from then on, until one is left or somebody has brought all
// flags home. Whoever is out looks on from behind the others
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "world/object.h"

namespace rerun::world {

class Pack;
class StateHash;
class World;

class MatchTime {
public:
    void begin(const World& world);
    void step(World& world);  // at the end of each
    // The car is wrecked: true if it does not come back. `delay`: when it would
    bool falls(const Pack& car, float delay);
    void leaves(const Pack& car);        // it is out as well, and stays so if its player comes back
    bool isOut(const Pack& car) const;

    std::optional<uint32_t> left() const;  // steps, 0 when it is over; none: the match has no time
    bool sudden() const { return sudden_; }
    uint32_t since() const { return driven_ - all_; }  // steps since the time was over
    bool isOut(size_t car) const { return car < out_.size() && out_[car]; }
    void setOut(size_t car, bool out) { if (car < out_.size()) out_[car] = out; }  // whoever hosts has said it
    size_t stillIn(const World& world) const;
    void state(StateHash& hash) const;

private:
    void decide(World& world);
    bool counts(const World& world, size_t car) const;
    void lastOnes(World& world);
    void looksOn(World& world, size_t player);

    struct Onlooker {
        uint32_t next = 0;  // when it goes on to somebody else, by `driven_`; 0: it does not
        bool begun = false, turned = false;
    };
    uint32_t all_ = 0, driven_ = 0;
    bool sudden_ = false;
    std::vector<uint8_t> out_;                      // by the cars
    std::vector<std::pair<size_t, float>> fallen_;  // in this step
    std::vector<Onlooker> onlookers_;               // by the players
    std::vector<std::pair<int, int>> decided_;      // points and gates by the cars, when the time has named the winner
};

}  // namespace rerun::world

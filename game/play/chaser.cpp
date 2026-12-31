#include "play/chaser.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "pita/pack.h"

namespace rerun::play {

using match::PlayerInput;
using physics::V3;

PlayerInput Chaser::drive(const world::Picture& picture, uint32_t player) {
    PlayerInput out;
    steps_++;
    if (picture.opening.runs || player >= picture.playerCars.size()) return out;
    const world::SeenPack* own = nullptr;
    for (const world::SeenPack& pack : picture.packs)
        if (pack.identity == picture.playerCars[player]) own = &pack;
    if (!own || !own->frames) return out;
    const world::SeenFrame& frame = picture.framesOf(*own).front();
    const V3 at = frame.place.position, moved = at - frame.before.position;
    std::optional<V3> goal;
    for (const world::SeenPointer& pointer : picture.pointers)
        if (pointer.player == player) goal = pointer.goal;
    float nearest = std::numeric_limits<float>::max();
    const auto shelf = [](const pita::Pack& pack) {
        return std::any_of(pack.functions.begin(), pack.functions.end(), [&](uint32_t f) { return pack.objects[f].behaviour && pack.objects[f].behaviour->name == "rh_unlockedWeaponSpawn"; });
    };
    if (!goal && player < picture.weapons.size() && !picture.weapons[player].pack)
        for (const world::SeenPack& pack : picture.packs) {
            if (pack.hidden || !pack.pack || !pack.frames || !shelf(*pack.pack)) continue;
            const V3 way = picture.framesOf(pack).front().place.position - at;
            if (const float far = static_cast<float>(physics::dot(way, way)); far < nearest) nearest = far, goal = at + way;
        }
    if (!goal)
        for (const world::SeenCar& car : picture.cars) {
            const V3 way = car.place - at;
            const float far = static_cast<float>(physics::dot(way, way));
            if (car.identity != own->identity && car.active && far < nearest) nearest = far, goal = car.place;
        }
    if (steps_ % 4 < 2) out.buttons = PlayerInput::kWeapon | PlayerInput::kPersonalWeapon;
    if (backs_ > 0) {
        backs_--;
        out.reverse = PlayerInput::kFull, out.turn = PlayerInput::axis(side_);
        return out;
    }
    out.thrust = PlayerInput::kFull;
    stuck_ = physics::dot(moved, moved) < 0.0025 ? stuck_ + 1 : 0;
    if (stuck_ > 30) stuck_ = 0, backs_ = 30, side_ = -side_;
    if (!goal) return out;
    const V3 way = *goal - at;
    const float ahead = static_cast<float>(physics::dot(way, physics::axisX(frame.place.turn)));
    const float left = static_cast<float>(physics::dot(way, physics::axisY(frame.place.turn)));
    out.turn = PlayerInput::axis(std::atan2(left, ahead) * 1.5f);
    return out;
}

}  // namespace rerun::play

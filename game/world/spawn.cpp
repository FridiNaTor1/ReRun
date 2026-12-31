// 0x1aee60: a message that makes packs out of a batch: shots, splinters, smoke, coins.
#include <algorithm>
#include <cmath>

#include "world/births.h"
#include "world/world.h"

namespace rerun::world {

// PS2 0x1e0610. What flies off something that ends is only a picture there for about a second, as is all that the message calls one. Under the
// Xbox rules they are things, as on its disc; but a later file may give a thing no end, because it never was one.
const pita::Pack* World::meshOf(std::string_view name) {
    const pita::Level* file = batch(name);
    return file && !file->instances.empty() ? file->instances.front().pack : nullptr;
}

const pita::Pack* World::lookOf(const Spawn& message) {
    using Shows = Spawn::Shows;
    if (message.shows == Shows::Thing || (message.shows == Shows::ThingUnlessEnding && !ending)) return nullptr;
    const pita::Pack* pack = meshOf(message.batch);
    if (!pack) return nullptr;
    if (!setup.rules.overdrive() && (message.shows == Shows::ThingUnlessEnding || pack->packObject().number(0x28) > 0)) return nullptr;
    return pack;
}

void World::spawn(const Spawn& message, const physics::Pose& place, const physics::Motion& speed, Frame* from, Object* sender,
                  std::vector<Ref<Pack>>* made) {
    enum : uint8_t { kLikeSender, kAlongSpeed, kLikeWorld };
    physics::Pose at = place;
    if (message.direction == kLikeWorld) at.turn = {};
    // Xbox has three counts. PS2 0x1e0610 always takes +6d, even in split screen.
    const bool overdrive = setup.rules.overdrive();
    const size_t crowd = overdrive ? 0 : std::clamp<size_t>(players.size(), 1, message.count.size()) - 1;
    const pita::Pack* piece = lookOf(message);
    const Ref<Message> keep = const_cast<Spawn*>(&message);
    const Ref<Frame> keepFrom = from;
    const Ref<Object> keepSender = sender;

    for (int left = message.count[crowd]; left > 0; left--) {
        const Ref<Pack> pack = piece ? nullptr : makeBatch(message.batch);
        if (!pack && !piece) return;
        const auto around = [&](const physics::f32& middle, const physics::f32& spread) {
            return (static_cast<double>(random.next()) * 6.103702e-05f - 1.0) * spread + middle;
        };
        physics::Pose offset{{}, message.place.turn};
        std::array<physics::V3, 2> own;
        for (int i = 0; i < 3; i++) {
            offset.position[i] = around(message.place.position[i], message.placeSpread[i]);
            own[0][i] = around(message.speed[0][i], message.speedSpread[0][i]);
            own[1][i] = around(message.speed[1][i], message.speedSpread[1][i]);
        }
        physics::Motion motion = speed;
        motion.linear += physics::rotate(at.turn, own[0]);
        motion.angular += physics::rotate(at.turn, own[1]);
        const physics::Pose placed = multiply(at, offset);
        physics::Pose to = placed;
        if (overdrive) {
            // PS2 0x1e0610 sets the new root directly from the sender and the message.
            // A batch may have been saved far from the origin, even for a puff of smoke.
            if (message.direction == kAlongSpeed) to.turn = physics::along(motion.linear);
        } else if (pack) {
            const physics::Motion& inFile = pack->root().speed();
            motion.linear += physics::rotate(placed.turn, inFile.linear);
            motion.angular += physics::rotate(placed.turn, inFile.angular);

            if (message.direction == kAlongSpeed) to = {point(placed, pack->root().place().position), physics::along(motion.linear)};
            else to = multiply(placed, pack->body->place);
            const physics::f32 length = stepLength_;
            to.position += motion.linear * length;  // it has flown for this step already
        }
        if (piece) {
            const float rate = piece->packObject().number(0x28);
            const double lasts = (random.next() * static_cast<double>(3.051851e-05f) * 0.5 + 0.75) * (rate >= 1 ? 1.0 / rate : 1.0);
            bursts.debris(*this, *piece, to, motion, lasts, message.shows == Spawn::Shows::Smoke ? Bursts::kSmokeSizes : Bursts::kPieceSizes);
            continue;
        }
        pack->setPlace(to);
        pack->setSpeed(motion);
        Births::record(from ? from->pack.get() : nullptr, *pack, message.batch);
        pack->activate();
        if (from && from->body && from->body->active) {
            space->ignore(*pack->body, *from->pack->rootPack()->body, 0.75);
            if (message.recoil != 0) {
                const physics::f32 share = static_cast<double>(static_cast<float>(kStepsPerSecond)) * message.recoil;
                space->push(*from->body, (from->speed().linear - motion.linear) * share, to.position);
            }
        }
        if (!message.messages.empty()) send(const_cast<Spawn&>(message).messages, sender, &pack->root());
        pack->sendSpawned(from, sender);
        if (made) made->push_back(pack);
    }
}

}  // namespace rerun::world

#pragma once
// Messages (rt_message, 0x2b28b0): small objects in lists of behaviours. One is sent to a pack, a frame, a function,
// or with a slot number to every function of a pack that has this number.
#include <array>
#include <string>
#include <vector>

#include "physics/space.h"
#include "world/object.h"

namespace rerun::world {

class Frame;
class Pack;

// A number in the files that may stand for a signal: all upper 24 bits set, the lowest 8 its number (0x19dad0).
// Kept as bits, a copy through a float register may change them. World::number reads it.
struct Scalar {
    uint32_t bits = 0;
    bool isSignal() const { return bits >= 0xffffff00u; }
};

enum class MessageKind : uint8_t {
    SetSwitch, Command, Text, PlaySound, Spawn, Damage, MoveCamera, SetState, SetScalar, Force, AttackObject, Spawned, Custom,
};

struct Message : Object {
    Message(World& w, MessageKind k) : Object(w), kind(k) {}
    void drop() override { target = {}; }
    void state(StateHash&) const override;

    const MessageKind kind;
    Ref<Object> target;        // +8
    uint16_t delay = 0;        // +c: steps; with `randomDelay` two bytes: shortest time and what is added at most (unpackTime)
    uint8_t slot = 0;          // +e: 0 the target itself, else the functions of the target pack with this slot
    // +f
    bool once = false;         // 10: leaves its list when it is sent
    bool randomDelay = false;  // 20
    bool onlyPlayers = false;  // 40: only when the sending frame's pack is a player's car
};
using MessageList = std::vector<Ref<Message>>;

struct SetSwitch final : Message {
    explicit SetSwitch(World& w) : Message(w, MessageKind::SetSwitch) {}
    uint8_t value = 0;  // 0 off, 1 on, 2 the other one, 3 now (timers)
};

struct Command final : Message {
    explicit Command(World& w) : Message(w, MessageKind::Command) {}
    void drop() override;
    uint32_t command = 0;
    std::array<MessageList, 3> lists;
};

struct TextMessage final : Message {
    explicit TextMessage(World& w) : Message(w, MessageKind::Text) {}
    std::string text;
    uint32_t value = 0;
};

struct PlaySound final : Message {
    explicit PlaySound(World& w) : Message(w, MessageKind::PlaySound) {}
    void drop() override;
    Ref<Object> sound;
};

// Makes packs from a batch: World::spawn
struct Spawn final : Message {
    explicit Spawn(World& w) : Message(w, MessageKind::Spawn) {}
    void drop() override;

    std::string batch;                     // +10
    std::array<physics::V3, 2> speed;      // +14, +20: linear and angular, in the sender's axes
    std::array<physics::V3, 2> speedSpread;  // +2c, +38: up to so much more or less
    physics::Pose place;                   // +44, in the sender's axes
    physics::V3 placeSpread;               // +60
    uint8_t direction = 0;                 // +6c: 0 the sender's, 1 along the speed, 2 the world's
    std::array<uint8_t, 3> count{};        // +6d: with one, two, three or more players
    enum class Shows : uint8_t { ThingUnlessEnding, Picture, Smoke, Thing } shows = Shows::ThingUnlessEnding;  // +6f of the later versions, which have one count
    float recoil = 0;                      // +70: a part of the speed that pushes the sender back
    MessageList messages;                  // +74
};

struct SetState final : Message {
    explicit SetState(World& w) : Message(w, MessageKind::SetState) {}
    bool setSpeed = false, setPlace = false, setTurn = false, relative = false;
    physics::Pose place;
    physics::Motion speed;
};

struct SetScalar final : Message {
    explicit SetScalar(World& w) : Message(w, MessageKind::SetScalar) {}
    uint8_t index = 0;  // 0 to 3: the pack's signals 1 to 4
    Scalar value;
};

// 0x1a73f0: something pushes a frame of its pack, in the world
struct Force final : Message {
    explicit Force(World& w) : Message(w, MessageKind::Force) {}
    physics::V3 force;  // +14
    physics::V3 torque;  // +20: about the frame's middle
};

// 0x2b1d54: tells the computer's drivers whom they are to go after
struct AttackObject final : Message {
    explicit AttackObject(World& w) : Message(w, MessageKind::AttackObject) {}
    int32_t value = 0;  // +10: how long, as Planner::blame; 0: not any more; below: only to choose anew
};

struct MoveCamera final : Message {
    explicit MoveCamera(World& w) : Message(w, MessageKind::MoveCamera) {}
    std::vector<uint8_t> data;
    uint32_t value = 0;
};

// 0x17bdb0 sends it to the functions of a pack whose state changes
struct Damage final : Message {
    explicit Damage(World& w) : Message(w, MessageKind::Damage) {}
    void drop() override;
    int32_t newState = 0;  // 5: destroyed
    Ref<Pack> victim, damager;
};

// What goes with a message on its way (0x3c bytes on the original's stack)
struct Delivery {
    physics::Pose place;
    physics::Motion speed;
    Frame* from = nullptr;     // +34: the frame that sent it
    Object* sender = nullptr;  // +38: a function, pack or frame of the copy that a shared target means
};

}  // namespace rerun::world

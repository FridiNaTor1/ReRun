#pragma once
// Packs: the things of the world (piPack 0x2b1de4). Each is a copy of a shared pack; its frames move, its functions act.
// The moving half (places, speeds, contacts) is physics::Pack, held here, never copied.
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "physics/body.h"
#include "physics/soft_body.h"
#include "pita/pack.h"
#include "world/message.h"
#include "world/note.h"
#include "world/object.h"

namespace rerun::world {

class Fields;
class Func;
struct Picture;

// Textures, sounds, shapes and what else of a pack file has no part in a step
class Resource final : public Object {
public:
    Resource(World& w, const pita::Object& d) : Object(w), data(d) {}
    const pita::Object& data;
};

class SharedFrame final : public Object {
public:
    SharedFrame(World& w, const pita::Object& d) : Object(w), data(d) {}
    const pita::Object& data;
    mutable std::optional<physics::Box> picture;  // +b8, physics::pictureBox(): only once somebody asks (funcs::boxOf)
};

// l1_rt_func: what all copies of a function share
class SharedFunc : public Object {
public:
    using Object::Object;

    std::string name;              // +8
    physics::Pose place;           // +c: in its frame
    uint16_t frame = 0;            // +28: number of the frame it sits on
    uint8_t slot = 0;              // +2a
    enum class Use : uint8_t { File, Dropped, Added, AddedAsleep } use = Use::File;  // pita/original.h: a function of the Xbox's pack, or one that it lacks
    // +2b
    bool deafToOn = false;         // 1: messages do not switch it on
    bool deafToOff = false;        // 2
    bool sleepsAttached = false;   // 10: not while its frame hangs on another
    uint8_t stepList = 0;          // bits 6, 7: 1 to 3, 0 for none
    // +2c
    uint8_t contactOrder = 0;      // bits 0 to 2: gets contacts, the highest first
    bool drawsInWorld = false, drawsOnScreen = false;  // 8, 10: vtable +1c, once per picture; without 10 only with its pack
    bool onBentFrame = false;  // 40: its place goes with the frame's soft body (0x1a58c0)
    const pita::BehaviourClass* behaviour = nullptr;
    const pita::Object* data = nullptr;
    const struct FuncClass* made = nullptr;  // null: this program does not have it yet

    std::string_view className() const;  // "rh_bomb", "rtf_timer"

    // Own fields after the common ones
    virtual void load(Fields&) {}
    void loadCommon(Fields&);
};

// rt_func: one copy's function
class Func : public Object {
public:
    using Object::Object;

    Weak<Frame> frame;       // +c
    Ref<SharedFunc> shared;  // +10
    uint8_t slot = 0;        // +8
    // What others look for on a car many times in a step (funcs::plannerOf, funcs::carOf). The class says it when it is made; ours
    enum class Sought : uint8_t { Nobody, Planner, Car, Weapon } sought = Sought::Nobody;
    // +9
    bool packInactive = false;  // 1
    bool switchedOff = false;   // 2
    bool asleep = false;        // 4
    bool running = false;       // 20: known to the lists
    bool listed = false;        // 40 in the later versions: in its step list, maybe only until that one's next turn

    Pack* pack() const;
    bool acts() const { return !packInactive && !switchedOff && !asleep; }

    virtual void load(Fields&) {}
    virtual void loaded() {}                  // builtin command 3: every object of the file is there
    // What a class adds to the builtin commands, before what all functions do with them
    virtual void runs(bool on) { (void)on; }            // 0x61: it begins to act, or ends
    virtual void packActive(bool active) { (void)active; }  // 0x62: its pack came into the world, or left it (msg +8: 0, 1)
    virtual void linksChanged() {}            // 0x62 with 2: something of its pack was hung on something, or taken off
    virtual void step() {}                    // vtable +18, if in a step list
    // What a function that draws for itself (`drawsInWorld`, `drawsOnScreen`) changes in the game while it draws: once after each step
    virtual void drawn() {}
    // What drawing has to know of it. Changes nothing
    virtual void show(Picture&) const {}
    // As these two, for one that is in World::early, whether it acts or not, also when its pack has gone. False: it wants no more
    virtual bool early() { return false; }
    virtual void showEarly(Picture&) const {}
    virtual physics::Answer contact(const physics::Contact&) { return physics::Answer::Go; }  // rtm_collision
    void receive(const Message& message, const Delivery& delivery) override;  // 0x1923a0
    void drop() override;
    void state(StateHash&) const override;

    void setPackActive(bool active);  // 0x192250
    void checkLinks();                // command 0x62, the common part
    void setAsleep(bool now);         // 0x1920d0
    enum class Switch : uint8_t { Off = 0, On = 1, Other = 3 };
    void turn(Switch to);             // 0x192330

    physics::Pose worldPlace() const;    // 0x190820
    physics::V3 worldPoint() const;      // 0x1902f0
    physics::Motion worldSpeed() const;  // 0x190370
    // What goes with the messages that a contact causes: from the other frame, at the point where they touch
    static Delivery deliveryOf(const physics::Contact& contact);
    // Another pack's contacts come to it too, or no longer. 0x191eb0: only for a function with a `contactOrder`
    // 0x17d630 with 0x190ae0: a list from this function's own place
    void send(MessageList& list, Frame* from);
    // 0x191eb0: from now on what `other` meets and how it is damaged comes to this function too (`contactOrder` tells when), or no more
    void listenTo(Pack& other, bool on);

private:
    void check();
    void setRunning(bool on);  // the common part of command 0x61
};

class Frame final : public Object {
public:
    using Object::Object;

    physics::Frame* body = nullptr;  // physics'; nothing once the pack is gone
    Ref<SharedFrame> shared;
    Weak<Pack> pack;

    const physics::Pose& place() const { return body ? body->pose : lastPlace_; }
    const physics::Motion& speed() const { return body ? body->speed : lastSpeed_; }
    void leaveBody();
    void state(StateHash&) const override;

private:
    physics::Pose lastPlace_;
    physics::Motion lastSpeed_;
};

class SharedPack final : public Object {
public:
    SharedPack(World& w, const pita::Pack& d) : Object(w), data(d) {}
    void drop() override;

    const pita::Pack& data;
    std::shared_ptr<const pita::Pack> shape;  // the same, of a pack that was not read from a file but made here: funcs/slice.h
    std::vector<Ref<Object>> objects;  // everything of the file, by its number there
    std::vector<Ref<SharedFrame>> frames;
    std::vector<Ref<SharedFunc>> funcs;
    std::unordered_map<const pita::Object*, MessageList> whenHit;  // cld_object +10: by shape, sent at a hard contact; looked up, never gone through
    MessageList whenSpawned;           // +64

    const std::string& name() const { return data.name; }
    uint8_t team = 0;            // +3c, copied to the instance at PS2 0x192bd0
    uint8_t damageScale = 32;    // +4a in the later versions, in thirty-seconds
    uint8_t kind = 0;            // +3d: 6 a car, 7 a pack for the screen
    float lifeRate = 0;          // +28: a part of its life that passes in a second; 0: no end
    MessageList whenDestroyed;   // +60
    float strength = 1;          // +20, +24: what it counts for the computer when it looks for somebody to go after
    float worth = 0;
    float seenWithin = 0;        // +14: nothing of it is drawn from here on
    float berth = 2;             // +2c: the computer's cars drive past a hazard with their own and its to the side
    physics::V3 middle;          // +30: in the root
    // +3e, as +7a of each new pack and of each that is made whole (0x180394 takes over the whole word)
    bool toyed = false;          // 1: cars, sheep, gators: alive, whoever drives. The computer goes after them, thorns puncture them, a torpedo takes them along, a portable hole swallows them
    uint8_t hazard = 0;          // 8, 10: the computer's cars keep away from it: portable holes, buzz saws, nuclear mines and fly traps have 1
    bool hidden = false;         // 80
    std::array<uint8_t, 4> places{};  // +40: the places of a car (rtf_mount) where it may hang, the best one first
    uint8_t hold = 0;            // +44: only places with the same number take it. 0 gives way to the next one, and falls off with 3 and 5 when what
                                 // it hangs on is destroyed
    // +46
    bool maySleep = false;       // 1
    bool startsAsleep = false;   // 10
    bool cuttable = false;       // 4: sharp weapons cut it in two (funcs/slice.h)
    bool needsGround = false;    // 20: comes back only when there is something right under its place
    uint8_t comesBackAfter = 0;  // +49: seconds; 0: it does not
    uint8_t brittle = 0;         // +48: 0 hard contacts take nothing off its life; above 1 its end shows (event 14)
    uint8_t importance = 0;      // +4b: above 3 it is destroyed at the end of its life, else it goes when nobody looks

    void load(Fields&);
};

// What parts of the program note on a pack (piPack +c4): the original finds the notes by the address of a class record
struct ReturnPlace {
    physics::Pose place;
    Weak<Frame> in;  // set: `place` is in this frame
};
struct LastDamage {
    Ref<Pack> by;
    Ref<Object> weapon;
    float when = 0;
    float playerHit = -3;  // PS2 0x164150, packDamageRefT +1c, for the radar
};

class Pack final : public Object {
public:
    using Object::Object;

    Ref<SharedPack> shared;             // +8
    std::unique_ptr<physics::Pack> body;
    std::vector<Ref<Frame>> frames;     // own ones, as in the file; the first is the root (+c)
    std::vector<Ref<Func>> funcs;       // +70
    std::vector<Ref<Pack>> children;    // +74: packs that hang on its frames
    std::vector<Weak<Func>> contacts;   // +c0
    MessageList whenDestroyed;          // +84: sent before the shared ones
    std::array<float, 4> signals{};     // +88: signals 1 to 4
    float life = 1;                     // +98
    uint16_t number = 0;                // +7c
    // +7e, +7f
    bool spawnedSent = false;
    uint8_t damage = 0;                 // 0 whole to 5 destroyed
    int32_t lives = 0;                  // counts up with each damage; the Xbox keeps three bits, 7 at most
    uint8_t team = 0;                   // HD +78, zero plays alone
    bool doubleDamage = false;          // HD +7f mask 80, from a freeze until the last disabling effect ends
    bool withdrawn = false;             // left the match, even if a return from a wreck is due
    bool away = false;                  // online: the host has said that this car is wrecked or gone
    uint8_t returns = 0;                // of a car to one of the start places, under the later rules; online the host's number counts
    bool player = false;                // a player's car
    bool driven = false;                // +7a, bit 0: somebody drives it (rtf_planner), or it is made so (SharedPack::toyed)
    bool hidden = false;                // +7a, bit 7: nothing of it is drawn
    bool active = false;
    bool shallBeActive = false;
    Weak<Pack> cloakedFor;              // HD +160, +164: only who drives that car sees it, and half (0x160428)

    // funcs::boxAtRest() of the frames that hung together then, the ones above the root first
    struct AtRest {
        std::vector<const physics::FrameData*> frames;
        physics::Box box;
    };
    mutable AtRest atRest;

    uint32_t jumps = 0;                 // for drawing only: how often it was put somewhere else

    std::optional<ReturnPlace> returnPlace;  // 0x2b016c
    std::optional<LastDamage> lastDamage;    // 0x2874b8
    std::optional<float> returnDelay;        // 0x28b320
    Notes notes;                             // all others

    Frame& root() const { return *frames.front(); }
    uint8_t kind() const { return shared->kind; }
    physics::V3 middle() const { return point(root().place(), shared->middle); }  // 0x17dd70
    bool isRoot() const { return body && body->isRoot(); }  // 0x17de40
    Pack* rootPack();                                       // 0x1a5980
    Pack* holder() const;                                   // 0x17ddf0: what it hangs on, or null
    void allPacks(std::vector<Pack*>& out);                 // 0x17fb40: this one, then what hangs on it
    void shownPacks(std::vector<Pack*>& out);               // 0x129df0: the same without those that are hidden, and what hangs on them

    void activate();       // 0x180e10: at the end of the step at the latest
    void deactivate();     // 0x180790
    void activateNow();    // 0x180da0
    void deactivateNow();  // 0x180720
    void restore(const physics::Pose& place);  // whole again and at once, whatever local return is due: a pickup or a car as the host has it
    void follow(bool there, const physics::Pose& place);  // the host's word on a car

    void attach(Frame& to, const physics::Pose& place);  // 0x1b71d0: `place` in that frame
    void attachLater(Frame& to, const physics::Pose& place);  // 0x1b73f0
    void detach(bool destroy);                           // 0x1b6e50
    void detachLater(bool destroy);                      // 0x1b7140
    int throwOff(bool loose, bool destroyed);            // 0x17b1b0: what hangs on it; how many
    void linksChanged();                                 // 0x17f060: something was hung on it or taken off

    // 0x17bdb0: 1 to 5 only ever goes up, 0 makes it whole again once all damages are taken back
    void setDamage(int state, Pack* damager = nullptr, Object* weapon = nullptr, int points = 0);
    void struck();  // later versions: who has hit it last counts for 16 more seconds
    // 0x1a7830: state 1 for so long
    void shock(float seconds, Pack* damager = nullptr, Object* weapon = nullptr, int points = 0);
    // 0x1a78b0: takes that off its life, which ends in state 5. `normal` looks at the hit frame
    void hurt(Frame& hit, float amount, Pack* damager, Object* weapon, const physics::V3& point, const physics::V3& normal, int points = 0);
    bool comesBack() const { return returnPlace.has_value() || kind() == 6; }  // 0x1ae4c0
    physics::Pose placeToComeBack(bool again = false);  // again: after a wreck, not at the start of a match

    void jumped();                // it and all that hangs on it is drawn where it is now, and does not slide there
    void standAside(bool aside);  // 0x17dd30: touches nothing, or again as its data says
    void fade(int asked = 0);  // 0x17e5e0, 0x17e6d0: goes as soon as nobody sees it, or by and by
    void burst();              // PS2 0x181f10: goes at once, and shows it to whoever is near
    void setPlace(const physics::Pose& place, bool jump = true);  // 0x17e130
    void setSpeed(const physics::Motion& speed);                  // 0x17e120
    void stopJoints();                                            // 0x17b330
    void setSignal(int index, float value);                       // 0x19d990: 1 to 4
    void sendSpawned(Frame* from, Object* sender);                // 0x1aecb0: once in its life
    Func* find(std::string_view behaviour, bool attached = true) const;  // 0x190f10
    Func* inSlot(uint8_t slot) const;                             // 0x17f250: the first of its own functions with that slot

    void receive(const Message& message, const Delivery& delivery) override;  // 0x17f290
    void drop() override;
    void state(StateHash&) const override;

private:
    void enter();               // 0x180460
    void beginLife();
    void setActive(bool on);    // 0x180540
    void afterActive(bool on);  // 0x17ff50
    void listen(bool on);       // 0x17fbb0, 0x17ec40: the world's lists of active packs
    void leaveAndComeBack();    // 0x17bc60
    void tellChildren();        // 0x1a81c0: damage goes for all that hangs together
    static void returnAfter(World&, Object*, int);
    void comeBack();            // 0x17bb10
    void bring();               // 0x17b920
    bool appear(Pack* carrier);  // 0x17b580
    void forgetNotes();         // 0x17dd00
    void makeWhole();           // 0x17b400
    friend class World;
    friend class MatchTime;
};

// rt_level: what an arena is besides its packs
class Level final : public Object {
public:
    using Object::Object;
    void drop() override;

    std::string name;                                             // +c
    std::vector<Ref<Pack>> packs;                                 // +8
    physics::V3 middle, half;                                     // +2c, +38: its room; what leaves it is lost
    physics::V3 gravity;                                          // +50
    physics::V3 openingFrom;                                      // introCameraC 0x2b28d0
    MessageList atStart, atIntro;                                 // +10, +14
    struct Along {
        Weak<Pack> pack;
        uint8_t road, part;
        physics::V3 at;
    };
    std::vector<Along> along;                                     // +60: what lies along a road (world/roads.h)
    std::array<std::vector<Ref<Object>>, pita::kGameModes> without;  // packs that a mode does without
    std::array<std::vector<Ref<Object>>, pita::kGameModes> silent;   // messages that lose their target
};

}  // namespace rerun::world

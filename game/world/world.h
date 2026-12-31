#pragma once
// The simulation (piSim.cpp): everything that lives in an arena, the clock, the queues and the step.
// A step takes the players' inputs and gives a new state; it knows nothing of pictures, sound or the time of day.
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "match/driver.h"
#include "match/input.h"
#include "match/deed.h"
#include "match/match.h"
#include "pita/pack.h"
#include "world/beat.h"
#include "world/bursts.h"
#include "world/camera.h"
#include "world/events.h"
#include "world/match_time.h"
#include "world/message.h"
#include "world/pack.h"
#include "world/random.h"
#include "world/state_hash.h"

namespace rerun {
class LevelData;
}

namespace rerun::funcs {
struct Particle;
}

namespace rerun::world {

// A call for later (0x174d30); holds its object until then
struct Call {
    void (*what)(World&, Object*, int) = nullptr;
    Ref<Object> object;
    int number = 0;
};

// A player in the world (0x2bf700, 0xac bytes each), with the same number as in match::MatchSetup::players
struct Player {
    Ref<Pack> car;
    match::PlayerInput input, inputBefore;  // of this step and the last one
    bool away = false;  // the seat stays but its inputs do not drive the car
};

// A place where cars start and come back (0x2bed70, 0x34 bytes each)
struct StartPlace {
    physics::Pose place;
    float used = 0;  // when a car was last put here
    static constexpr uint8_t kNobody = 255;
    uint8_t by = kNobody;  // the car (of World::matchCars) that came back here, until its next wreck
};

// What the game would play or show; the world only says it, in order. Emptied by whoever takes it.
struct Heard {
    const pita::Object* sound = nullptr;
    physics::V3 place, speed;
    bool everywhere = false;  // from no place
    float nearest = 0, farthest = 0;  // `farthest` set: in place of the sound's own (+1c, +20), from now on
    // 0x1eefc0: it goes on as long as it is asked for in every step; the number of the function that asks. 0: once, to its end
    uint32_t loop = 0;
    bool ended = false;  // 0x1ee0d0: the loop fades away
    float part = 1;      // of the sound's own volume (PS2 0x253840)
    // Set by hear(), as the numbers may be signals: +14, before the player's own volume; +18, a part of the sound's own rate
    float volume = 1, pitch = 1;
    uint32_t source = 0;  // object asking, also for one-shot sounds during replay
    bool winners = false;  // the piece of the winner's scene, with which all others end
};

// How a player's pad shall shake; emptied as the sounds are
struct Shaken {
    size_t player;
    float strong, weak;  // 0 to 1
    float seconds;
    uint8_t rank;  // it takes the place of one with a smaller or the same rank
};

// What a driver says (0x1efda0). Nobody hears it who is more than 48 m from the nearest camera; that, and which of a line's
// recordings it is, belongs to the sound
struct Spoken {
    uint8_t character;  // whose voice: l1_dw_toon_controller_1 +60
    uint8_t line;       // 0 to 9
    int8_t variant;     // -1: each time the next one
    physics::V3 place;
    bool urgent;        // waits for 0.75 s until the line before it is over
    // Not 0: who asks (`Object::id`), again in each step, for something that is said once. When that was depends on who hears it, so the
    // sound remembers it for each line and variant, and the game never knows
    uint32_t once = 0;
};

class Opening;
struct Picture;

class World final : public physics::Host {
public:
    explicit World(const LevelData& data);
    ~World() override;
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    // ---- Setting up
    void load(std::string_view level);           // 0x18eaa0: the .drl and every pack it needs; once in a world's life
    void start(const match::MatchSetup& setup);  // 0x1859c0, after load() of its level
    // 0x14e90: the level of a film, after load(). Its packs stay out, whoever shows it moves them; only what the level sends at its start happens
    void startAlone();
    Ref<Pack> makeBatch(std::string_view name);  // 0x18e280: null when there is no such batch
    const pita::Pack* meshOf(std::string_view batch);  // the pack that Bursts::debris shows (PS2 0x1800e0)
    // Things of a file, not yet active
    std::vector<Ref<Object>> make(const pita::Level& file, std::vector<Ref<Pack>>& packs);
    SharedPack& sharedPack(const pita::Pack& data);  // 0x1828d0
    // The pack itself, or under the original rules a later version's with the Xbox's numbers (pita/original.h)
    const pita::Pack& packForRules(const pita::Pack& data) const;
    // A pack without functions that is not in the world yet gets a shape of its own. 0x182a60
    void reshape(Pack& pack, std::shared_ptr<const pita::Pack> shape);

    // ---- The step
    // 0x1874d0 with the clock of 0x187c80. An input for each player
    void step(std::span<const match::PlayerInput> inputs = {}, std::span<const match::DriverChange> changes = {});
    void see(Picture& out) const;            // what drawing gets, after any step
    static constexpr uint32_t kStepsPerSecond = 30;
    uint32_t stepCount() const { return stepCount_; }
    float time() const { return time_; }         // 0x2be434
    float stepLength() const { return stepLength_; }  // 0x2be418
    uint32_t ticks() const { return ticks_; }    // 0x2be42c: 120 in a second
    uint64_t hash() const;                       // of the whole state

    // ---- Messages
    void send(const Message& message, const Delivery& delivery);  // 0x17d1f0: now, or later by its delay
    // 0x17d630: a list, in its order; without a delivery the place and speed of `from`
    void send(MessageList& list, Object* sender, Frame* from, const Delivery* delivery = nullptr);
    void later(Call call);               // 0x174db0: as soon as the running part of the step is over
    void after(float delay, Call call);  // 0x185020
    int forget(const Object* object);    // 0x185150: calls of after() for it
    int forget(const Object* object, void (*what)(World&, Object*, int));  // 0x185230: only those of one function
    int forget(const Object* object, void (*what)(World&, Object*, int), int number);  // 0x1850d0: and with that number
    void runLater();                     // 0x186e70
    // Between steps, finish only the calls queued by this correction.
    void completeCorrection(const std::function<void()>& change);
    // 0x1753e0 with 0x2be468 or 0x2be45c: in every step from the next one on, right after the contacts or before them; the last one that came
    // runs first
    enum class When : uint8_t { BeforeContacts, AfterContacts };
    void eachStep(Call call, When when = When::AfterContacts);
    int endEachStep(const Object* object, When when = When::AfterContacts);  // 0x1750f0
    // 0x1aee60
    void spawn(const Spawn& message, const physics::Pose& place, const physics::Motion& speed, Frame* from, Object* sender,
               std::vector<Ref<Pack>>* made = nullptr);

    // ---- Events: something that all who listen for its number hear at once, in the order in which they began to
    static constexpr size_t kGameEvents = 41;  // HD 0x37a7ac adds the health pickup at 40
    void raise(const GameEvent& event);  // 0x19e2d0
    std::array<std::vector<Ref<EventHandler>>, kGameEvents> listeners;  // 0x2bfd00

    // ---- Signals (0x19da60): 1 to 4 of a pack, 12 to 39 of the world; 12 is the time
    static constexpr int kFirstSignal = 12, kSignals = 28;
    void setSignal(int index, float value, Pack* pack = nullptr);
    float signal(int index, const Pack* pack = nullptr) const;
    float number(Scalar value, const Pack* pack = nullptr) const;  // 0x19dad0
    // 0x2bfce4: whose signals 1 to 4 are meant while this lives, when no pack is named
    class Speaking {
    public:
        Speaking(World& world, Pack* pack) : world_(world), before_(std::exchange(world.speaking_, pack)), pack_(pack) {}
        ~Speaking() { world_.speaking_ = before_; }
        Speaking(const Speaking&) = delete;
        Speaking& operator=(const Speaking&) = delete;

    private:
        World& world_;
        Pack* before_;
        Ref<Pack> pack_;
    };

    // ---- What is there, in the original's order
    Random random;
    // For what figures do with their limbs and voices, their steps, and shaking cameras. How long those last is in each edition's files, so under the
    // later rules, by which editions meet, they have dice of their own and leave the match's alone
    Random& gestures() { return setup.rules.overdrive() ? gestures_ : random; }
    physics::Materials materials;  // surface settings are selected when the match starts
    std::unique_ptr<physics::Space> space;
    Ref<Level> level;                          // 0x2be8f8
    match::MatchSetup setup;                   // of the running match: mode (0x2bed68), rules, how many views share a screen
    match::MatchResult result;                 // read by the menus and the displays at any time
    std::vector<Ref<Pack>> matchCars;          // those of result.standings
    MatchTime clock;
    uint32_t drivers = 0;                      // funcs::Ai made so far: their work is spread over the steps by it
    match::Standing* standingOf(const Pack& car);  // null: a car that was not there at the start
    match::NumberSet lockedWeapons;            // 0x2befcc: those of the setup, without the arena's own two
    // The order in which weapons come onto the shelves (rh_unlockedWeaponSpawn). Empty: made of the seed. For a match beside the original's, which
    // shuffles while it reads the file, with random numbers that nobody can know afterwards
    std::vector<uint32_t> shelfOrder;
    // 0x2be024: how far the original's console is behind with its picture. Ours leaves nothing out for that; only for a match beside the original's
    float behind = 0;
    std::vector<Ref<Pack>> active;             // 0x2be8fc
    std::vector<Ref<Pack>> activeScreens;      // 0x2be900: packs of kind 7
    std::array<std::vector<Ref<Func>>, 3> stepLists;  // 0x2be924
    std::vector<Ref<Func>> drawing;            // 0x2bb6e0, 0x2bb6dc: functions that draw once a picture, whatever is in view
    std::vector<Ref<Func>> early;              // 0x2bb6dc: those that put themselves there, for as long as they like; before all packs, the newest first
    std::vector<Weak<Func>> paths;             // 0x2b37e0: every rtf_path that runs, for whoever looks for a way (0x1aac90)
    std::vector<Ref<Pack>> timed;              // 0x2b03f8: packs whose life passes
    // PS2 0x3628f0, HD 0x6e9960: what lies about in the later versions. It goes in the step in which nobody sees it, and when there are too many
    std::vector<Ref<Pack>> litter;
    void leaveLying(Pack& pack);  // PS2 0x170090
    int ending = 0;  // PS2 0x362b08: the messages of something that ends are on their way, inside each other
    std::vector<Player> players;               // 0x2bf700
    float eventDifficulty = 0;  // HD 0x6e87a4, set at match start
    bool inhibitDamage = false;  // HD 0x6eeb04
    match::Difficulty difficulty = match::Difficulty::ToonPro;  // 0x2bed6c
    // The original's places; our own for more players than those will stand beside them, never among them
    std::vector<StartPlace> startPlaces;
    StartPlace& chooseStart(Pack* returning = nullptr);  // 0x189de0
    void leaveStart(const Pack& car);  // it is wrecked: its next return is another one
    // Ours: with more cars than the arena has places a stand has its next weapon, or health, when whoever took the last one is this part of the original's
    // distance away: the places by the cars, a quarter at least. Nothing else makes a stand wait
    float standsWait = 1;
    std::vector<Heard> heard;
    // 0x1eed10; a piece of music also gives the beat. `signals`: the pack whose signals 1 to 4 volume and pitch may follow (0x2bfce4)
    void hear(const Object& source, const Heard& sound, const Pack* signals = nullptr);
    std::vector<Spoken> spoken;
    std::vector<Shaken> shaken;
    std::vector<match::Deed> deeds;  // of the players, emptied as the sounds are; no hash has them
    void did(match::Deed deed, const Pack& by, const Pack* victim = nullptr);  // fills in who; nothing when `by` is no player's car
    void quiet() { heard.clear(), spoken.clear(), shaken.clear(), deeds.clear(); }  // whoever took them says so
    void shakePad(const Pack* pack, float strong, float weak, float seconds, uint8_t rank);  // of the player whose car this is, or what it hangs on
    // 0x193500: how a car (or a thing without a pack) stands on the ground up to 5 below that place
    std::optional<physics::Pose> groundBelow(const physics::Pose& place, const Pack* pack) const;

    Notes notes;  // what a class of functions keeps for all its copies in the world (static members in the original)
    std::function<void(std::string_view batch, Pack&)> onBatch;  // for tests: told of everything makeBatch() makes
    std::function<void(Pack& victim, int state, Pack* damager, Object* weapon, int points)> onDamage;  // for tools: before each setDamage()
    std::function<void(Pack&, int which, const funcs::Particle*, size_t count)> onParticles;  // for tests: told of what funcs::fill() is asked for

    // ---- What looks like picture or sound but is game
    physics::V3 gravity() const { return level ? level->gravity : physics::V3(0, 0, -10); }  // 0x2bed38
    const physics::V3& up() const { return up_; }  // 0x2bed5c: against the pull
    Beat beat;
    // Who wrecked whom with what, for the picture: three seconds each. The original keeps the last 16 (0x2b28e0); nobody sees an older one than those
    struct Wreck {
        uint32_t car = 0;  // identity of the wrecked one
        const pita::Object *face = nullptr, *weapon = nullptr;  // textures; one may be missing
        float until = 0;
        int points = 0;  // or that it has brought in flags for so many (Overdrive, PS2 0x185ad0)
        uint16_t hint = 0;  // Gate Relay, PS2 text number
    };
    std::vector<Wreck> wrecks;
    // HD 0x2490b4: what each weapon has brought in, whoever had it, for the page after a Smack Attack. None: nobody can say with what
    struct WeaponPoints {
        std::string picture;  // of the weapon, called the same in every edition
        int points = 0;
    };
    std::vector<WeaponPoints> weaponPoints;
    void tellWeaponPoints(const Pack& victim, int points);
    Bursts bursts;
    void tellWreck(const Pack& car);           // 0x17b110, 0x198200
    void tellPoints(const Pack& car, int points);
    Ref<Opening> opening;                      // while it runs: `in_intro` 0x2bf9d5
    // Light from everywhere in place of the arena's own, for as long as something flashes: blue, green, red (0x2bc554). Only for the picture
    std::optional<physics::V3> flash;
    std::vector<Ref<Camera>> cameras;          // 0x2bb6e4: one for each player
    // Ours: right before each of them is moved, for whoever shows it from elsewhere (Camera::Side). It must leave the camera as it was; no part of the state
    std::function<void(size_t, Camera&, const std::function<bool(const physics::Ray&, physics::RayHit&)>&)> besideCamera;
    Camera* cameraOf(const Pack* pack) const;  // 0x12ba80: null when none follows it
    bool onAScreen(const physics::V3& point, float distance) const;  // 0x12b620
    bool onAScreen(const Pack& pack) const;    // 0x12b670
    float cameraNearness() const;              // 0x2a340c, from match::MatchSetup::viewsOnScreen
    const pita::Level& arenaFile() const { return *levelFile_; }
    const LevelData& data() const { return data_; }
    void command(std::string_view line);  // 0x1749a0: a line of the original's console (named variables and commands)
    std::vector<std::string> commands;    // those that nothing here knows yet
    // Classes of functions that this program does not have yet, with how many there are
    const std::map<std::string, int>& missing() const { return missing_; }

    uint16_t takeNumber();            // 0x17ef80
    void giveNumber(uint16_t number); // 0x17ebf0

    // ---- physics::Host
    physics::Answer contact(physics::Pack& pack, const physics::Contact& contact) override;
    void impact(const physics::Contact& contact, float impulse) override;
    void woke(physics::Pack& pack) override;
    void pushed(physics::Frame& frame, const physics::Motion& force) override;
    void lost(physics::Pack& pack) override;
    void slept(physics::Pack& pack) override;
    double followed(physics::Pack& pack, uint8_t id) override { return signal(id, pack.owner); }

private:
    friend class Object;
    // rt_engine (0x2c9738): the last in every file's list of objects. What is sent to it is for the game as a whole.
    struct Engine final : Object {
        using Object::Object;
        void receive(const Message&, const Delivery&) override;  // 0x1c9220
    };
    struct Waiting {
        float time;
        Ref<Message> message;
    };
    struct Event {
        float time;
        Call call;
    };

    struct Repeated {
        Call call;
        bool ended = false;
    };

    void restartClock();       // 0x186940
    void deliver(const Message& message, const Delivery& delivery);  // 0x17c960
    void runDueMessages();     // 0x17cf40
    void runDueEvents();       // 0x184fb0
    void runEachStep(When when);  // 0x174ad0
    void passLives();          // 0x17fd00
    void clearLitter();        // PS2 0x16f960, HD 0x227210
    const pita::Pack* lookOf(const Spawn& message);  // null: it makes real packs
    void runList(size_t list);
    void runListLater(size_t number);
    void drawAll();
    void loadMessage(Message& message, const std::vector<pita::Value>& values, const std::vector<Ref<Object>>& objects, pita::Layout layout);
    Ref<Object> makeMessage(uint8_t classId);
    std::vector<Pack*> carsNearby() const;  // 0x1899a0
    const pita::Object& resource(const pita::InstanceObject& data);
    std::vector<const Pack*> placeCars(std::span<const Pack* const> joining);
    void makeTeams();
    void placeTeams();
    void raiseTeamFlags();
    const pita::Level* batch(std::string_view name);  // null when there is none
    void changeDriver(match::DriverChange change);
    void placePlayers();       // 0x192aa0
    void moveCameras();        // 0x12b7e0

    const LevelData& data_;
    std::unique_ptr<pita::Level> levelFile_;
    Ref<Level> loaded_;  // waits for start()
    Ref<Object> engine_;
    Object* first_ = nullptr;
    Object* last_ = nullptr;
    uint32_t nextId_ = 0;
    struct ShapeIds {
        uint32_t begin, end;
    };
    std::vector<ShapeIds> shapeIds_;  // immutable resource IDs in the recording checksum

    Pack* speaking_ = nullptr;
    physics::V3 up_{0, 0, 1};
    uint32_t stepCount_ = 0, ticks_ = 0;
    float time_ = 0, stepLength_ = 1.0f / 30.0f;
    void lightsOnTheBeat(std::array<float, kSignals>& signals) const;
    std::array<float, kSignals> signals_{};
    std::vector<Call> later_;
    Random gestures_;
    std::vector<Waiting> waiting_;  // sorted by time
    std::vector<Event> events_;     // sorted by time
    std::array<std::vector<std::shared_ptr<Repeated>>, 2> eachStep_;
    std::vector<uint16_t> freeNumbers_;
    uint16_t lastNumber_ = 0;
    void fill(SharedPack& pack);
    std::unordered_map<const pita::Pack*, Ref<SharedPack>> shared_;  // looked up, never gone through
    std::map<std::string, std::unique_ptr<pita::Level>> batches_;
    std::vector<std::shared_ptr<const pita::Pack>> madePacks_;  // of batches that the disc lacks
    std::map<std::string, int> missing_;
    std::unordered_map<const pita::InstanceObject*, std::unique_ptr<pita::Object>> resources_;  // looked up, never gone through
};

}  // namespace rerun::world

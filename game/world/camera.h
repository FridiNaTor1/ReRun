#pragma once
// A player's camera (piCamera). It belongs to the game: whether something stands on a player's screen decides whom the computer's
// drivers shoot at, when wrecks go and what damage throws up. So it is moved in the step, for every player on every
// machine, and its view is always the original's (4:3, its own angle), whatever the windows show.
#include <array>
#include <functional>
#include <optional>

#include "physics/body.h"
#include "world/object.h"

namespace rerun::match {
struct PlayerInput;
}

namespace rerun::world {

class Pack;

struct Angles {
    physics::f32 turn, tilt;
};
Angles anglesOf(const physics::V3& way);  // 0x12c1c0
physics::V3 wayOf(const Angles& angles);  // 0x12bff0: 1 long

class Camera final : public Object {
public:
    explicit Camera(World& w);
    static Ref<Camera> behind(World& world, Pack& car);  // 0x12bb30: 32 behind it and 32 above

    Weak<Pack> watched;           // +8
    physics::V3 offset;           // +c: of what is looked at, from the watched one's middle; only its height is used
    physics::V3 lookAt, wanted;   // +18, +24
    physics::Pose place;          // +30
    physics::V3 speed;            // +4c
    physics::V3 turning;          // +58: [0] is never used, tilt and turn
    physics::V3 ahead;            // +64: the way it looks from behind the car, as seen from the car
    physics::f32 distance;        // +7c
    // +78. Only the demonstration that plays by itself (0x1966e0) has another than Drive
    enum class Mode : uint8_t { Drive = 0, Watch = 1, Face = 3 } mode = Mode::Drive;

    // For drawing only: the place one step before, and how many cuts there were
    physics::Pose before;
    uint32_t jumps = 0;
    void begin();  // before each step: `before` is what the last one has shown

    // PS2 0x181470, 0x1c5480: hold back the follow for at least so long. Under Overdrive's rules only
    void shock(float seconds = 0.75f);
    float shockLeft() const { return shock_; }
    void watch(Pack* car);  // 0x12b850
    // Ours: a player without a car of their own looks on from behind another one, at once. Without a number the camera is its car's again
    void lookOn(Pack& car, std::optional<size_t> player);
    std::optional<size_t> onlooker;
    using Ray = std::function<bool(const physics::Ray&, physics::RayHit&)>;
    void step(const Ray& ray);  // 0x12c1f0
    // Where the later versions' camera comes to rest behind the watched car, and what it looks at
    physics::V3 rest() const, gaze() const;
    bool reachesRest(const Ray& ray) const;  // by its springs, with nothing that stands still in the way

    bool stuck = false;  // in the opening: something stands in its way on all sides, it has not moved

    // Orders for the next step only; one of a smaller rank than one that came before does nothing
    void goTo(const physics::V3& place, const physics::V3* lookAt, bool cut, uint8_t rank);  // 0x12c120
    void standStill(uint8_t rank);                                                            // 0x12bfa0
    void standStillFor(float seconds, uint8_t rank);                                          // 0x12b150: every step until then

    // One of nine distances and tilts (0x12c030), as seen from an angle beside the car
    static constexpr int kViews = 9, kUsualView = 6;  // `camDefaultView` 0x2a34b8
    void setView(int view, float turn);
    void changeView(int by);  // 0x12dc70: a player gets 3 to 7

    // Ours, for the picture only: the same camera with another distance and tilt, for a player who has chosen one of the later versions' views. It is stepped
    // right before the camera itself, by the same orders, and leaves the camera as it was: nothing in the world knows of it, and it holds nothing of the world
    struct Side {
        physics::V3 lookAt, wanted, speed, turning, ahead, lean;
        physics::Pose place, before;
        physics::f32 distance;
        physics::Pose cameraWas;  // the camera's own after its last step: what has been done to it since then is done to this one too
        physics::V3 speedWas;
        uint32_t jumpsWas = 0, cuts = 0;  // cuts: its own
        float shock = 0, shockWas = 0, unseen = 0;

        void see(int view);  // one of the later versions' three, the nearest first
    };
    Side side() const;
    // `view`: the same three; none is the camera's own
    void stepBeside(Side& side, const Ray& ray, std::optional<int> view);
    static constexpr int kLaterUsual = 1;

    // 0x12a880: in front, near enough and inside the view. `nearness` is World::cameraNearness
    bool sees(const physics::V3& point, float within, float nearness, float inset = 0) const;
    void drop() override { watched = {}; }
    bool held = false;  // for the tests: step() leaves it as the functions have set it
    // +74 to +77, what the orders since the last step come to
    std::array<uint8_t, 4> orders() const { return {going_, lookFixed_, still_, rank_}; }
    void state(StateHash&) const override;

    static constexpr float kView = 0.5f;      // `fov` 0x2a25e0: half the width at a distance of one, upside down
    static constexpr float kPicture = 0.75f;  // height by width

private:
    void step(const Ray& ray, float followDrive);
    void follow(const Ray& ray, int view);
    // 0x2a34f8
    enum class Behaviour : uint8_t { Cruise = 1, FromRest, FromCruise, Brake, Corner, StandStill, OutOfControl, Freeze };

    const match::PlayerInput* input() const;
    void forget();  // 0x12bf80

    bool going_ = false, lookFixed_ = false, still_ = false;  // +74, +75, +76
    float shock_ = 0;  // later camera +10
    physics::V3 lean_;  // later camera +9c: to whom the watched one is after, slowly
    // Ours, under Overdrive's rules: it has not followed yet, and for how many seconds it has been far away with something between it and its car
    bool fresh_ = false;
    float unseen_ = 0;
    uint8_t rank_ = 0;                                        // +77: 2 in the demonstration
    // For drawing only: an order to cut to the place of the step before is no new cut
    std::optional<physics::V3> cutTo_;
    std::optional<physics::Pose> shown_;
    bool cuts_ = false;
};

// Nothing that stands still is between the two places
bool openWay(const Camera::Ray& ray, const physics::V3& from, const physics::V3& to, double thick = 0.125);

const Camera* nearestCamera(const World& world, const physics::V3& to);  // 0x12b590: by what it looks at; null without cameras

}  // namespace rerun::world

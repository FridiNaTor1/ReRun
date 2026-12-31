#pragma once
// The original's physics behind the seam: the lists of bodies, sleeping and waking, what hangs on what, the order of a step.
#include <map>

#include "physics/body.h"
#include "physics/contact.h"
#include "physics/four.h"
#include "physics/ground.h"
#include "physics/integrator.h"
#include "physics/soft_body.h"

namespace rerun::physics {

class Simulation : public Space {
public:
    Simulation(Host& host, world::Random& random, const Materials& materials);

    std::unique_ptr<Pack> make(const pita::Pack& data, const pita::Instance* instance) override;
    void add(Pack& pack) override;
    void remove(Pack& pack) override;
    void setPlace(Pack& pack, const Pose& place, bool jump) override;
    void setPlaceAnew(Pack& pack, const Pose& place) override;
    void setSpeed(Pack& pack, const Motion& speed) override;
    void correctMotion(Pack&, const Pose&, const Motion&) override;
    void wake(Pack& pack) override;
    void sleep(Pack& pack) override;
    void setContactClass(Pack& pack, uint8_t to) override { changeLater(pack, to); }
    void tell(Pack& pack) override { tellChildren(pack); }
    void fade(Pack& pack, bool out) override;
    void reshape(Pack& pack, const pita::Pack& data) override;
    void resize(Frame& frame, const V3& by) override;
    void reshape(Frame& frame, std::vector<Shape> shapes) override;
    void restore(Frame& frame) override;
    void renew(Pack& pack) override;
    void setRoom(const V3& centre, const V3& half, const V3& gravity) override;
    void setLaterRules(bool on) override { time.laterRules = contacts_.laterRules = on, softBodies_.setLaterRules(on); }
    void levelReady() override { ground_.build(); }
    void attach(Pack& child, Frame& to, const Pose& place) override;
    void detach(Pack& child) override;
    void swapJoint(Frame& frame, JointKind kind) override;
    void swapBack(Frame& frame) override;
    bool loosen(Pack& pack) override;
    void wakeNeighbours(const Pack& pack) override;

    void beginStep() override;
    void collide() override;
    void ignore(Pack& a, Pack& b, double seconds) override;
    bool ray(const Ray& ray, RayHit& hit) override;
    std::vector<Near> around(const V3& at, double radius, const V3* from = nullptr) override;
    void push(Frame& frame, const V3& force, const V3& point) override;
    void push(Frame& frame, const Motion& force) override;
    void drag(Frame& frame, const Motion& speed, float rate) override { Drag::add(frame, speed, rate); }
    void spring(const Spring& spring) override { SpringForce::add(spring); }
    void clock(uint32_t ticks, float now) override;
    void move() override;
    void settleChanges() override;
    const std::vector<Pack*>& moving() const override { return stepping_; }
    SoftBodies& softBodies() override { return softBodies_; }

    static Mobility mobility(const Pack& pack) {  // 0x1a7f50
        return pack.contactClass ? static_cast<Mobility>(pack.contactClass) : pack.body->mobility;
    }

    // For the tests: a match that already runs
    void adopt(std::vector<Pack*> stepping, std::vector<Pack*> awake, std::vector<Pack*> quiet, std::vector<Pack*> led);
    void solveAlone(Pack& pack);
    Integrator& integrator() { return integrator_; }
    Ground& ground() { return ground_; }
    void surroundings(Pack& pack) { surround(pack, false); }
    Contacts& contacts() { return contacts_; }
    StepTime time{kStepSeconds, kStepRate};

private:
    static constexpr uint8_t kSameClass = 0xff;

    void ended(Pack& pack) override;

    void changeLater(Pack& pack, uint8_t to);  // 0x187440
    void change(Pack& pack, uint8_t to);       // 0x186890
    bool neverMoves(Pack& pack);               // 0x1a89c0
    static void tellChildren(Pack& pack);      // 0x1a81c0
    static void setAdded(Pack& pack, bool on);
    void intoLists(Pack& pack);                // 0x1a87f0
    void outOfLists(Pack& pack);               // 0x1a8590
    void leave(Pack& pack);                    // what taking it out means for its island and the ground
    std::vector<Pack*>* listFor(Pack& pack);   // of the three for contacts: where it belongs now
    void take(std::vector<Pack*>& list, Pack& pack);
    void file(Pack& pack);                     // into the one of the three where it belongs
    void settle(Pack& pack);                   // 0x1a7f70
    bool resting(Pack& pack);                  // 0x1cf5c0
    void moved(Pack& pack);                    // 0x18a570
    void surround(Pack& pack, bool defer = true);                 // 0x18a530
    void refresh(Pack& pack, bool defer);                  // 0x18a2c0: solids and extents, what hangs on it first
    void intoGround(Pack& pack);               // 0x1cdf80
    void outOfGround(Pack& pack, bool all);    // 0x1ce150, 0x1ce1b0: all: with what hangs on it
    void takeOver(Pack& pack, std::unique_ptr<Joint> next);  // its root's speed goes on with another joint
    void uncover(Pack& pack);                  // 0x1a69f0: the joint below the root's
    void setFree(Pack& pack);                  // 0x1a6950
    void solve(const std::vector<Pack*>& packs, std::vector<std::unique_ptr<Constraint>>& constraints);
    void hung(Pack& pack);                     // 0x17f060

    SoftBodies softBodies_;
    Host& host_;
    const Materials& materials_;
    V3 gravity_{0, 0, -10};  // 0x2bed38
    V3 centre_, half_{65536, 65536, 65536};  // the world's room: 0x2be8f8 +2c, +38
    Integrator integrator_;
    Ground ground_;
    std::vector<Pack*> bendingGround_;  // fixed joints with deformable collision shapes
    Contacts contacts_;
    uint32_t serials_ = 0;
    bool colliding_ = false;  // 0x2c0370: shapes are neither made nor moved in the ground meanwhile
    uint32_t ticks_ = 0;      // 0x2be42c: 120 in a second
    f32 now_;                 // 0x2be434
    // All in the order of coming in; it decides who moves and collides first
    std::vector<Pack*> stepping_;  // 0x2be910: whatever can move
    struct Boxes {
        std::array<Four, 3> low, high;
    };
    std::vector<Boxes> boxes_;
    bool boxesCurrent_ = false;
    std::vector<Pack*> awake_;     // 0x2be914
    std::vector<Pack*> quiet_;     // 0x2be918: asleep, or without a moving joint though not fixed
    std::vector<Pack*> led_;       // 0x2be91c
    std::vector<std::weak_ptr<Island>> left_;  // of packs that left the lists within a step
    std::vector<std::pair<Pack*, uint8_t>> changes_;  // 0x2b0ae8
    std::map<const pita::Pack*, PackData> data_;      // only looked up, never walked through
};

}  // namespace rerun::physics

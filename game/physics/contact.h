#pragma once
// Which bodies touch, where, and what comes of it (0x1b34a0 finds the pairs, 0x1b0c20 looks at two solids).
#include <array>
#include <memory>
#include <unordered_map>
#include <vector>

#include "physics/body.h"
#include "physics/constraints.h"
#include "physics/integrator.h"

namespace rerun::physics {

// Where two solids meet
struct Meeting {
    V3 a, b;     // the nearest points, without the margins
    f32 depth;   // how far they reach into each other
    Axes axes;   // z: the normal, out of b into a
    enum Face : uint8_t { Neither, Second, First } face = Second;  // whose face lies at the nearest pair; the later versions alone look
};

class Contacts {
public:
    Contacts(Host& host, const Materials& materials) : host_(host), materials_(materials) {}
    bool laterRules = false;  // contacts as in the versions after the Xbox's

    // What may touch each other by their classes (0x280fb4)
    static bool classesMeet(uint8_t a, uint8_t b);
    // Still there, in space, and of classes that touch. A contact's functions may have changed that.
    static bool mayTouch(const Pack& a, const Pack& b);

    void start(double now);  // of the search for contacts: who may touch again (0x1b34a0)
    void tidy();             // 0x1b02c0: axes of an eighth of a second ago are forgotten
    void ignore(Pack& a, Pack& b, double until);  // 0x1b0a90
    bool ignored(const Pack& a, const Pack& b) const;
    void forget(const Pack& pack);  // it ends

    // Both with everything that hangs on them (0x1b2c60)
    void pair(Pack& a, Pack& b);
    // A body and one solid of the ground (0x1b2b30)
    void pairGround(Pack& a, Solid& ground);

    // For the tests
    bool meet(const Solid& a, const Solid& b, Meeting& out);
    static void pointsLater(const Solid& a, const Solid& b, const Meeting& meeting, std::vector<ContactPoint>& out);
    static void points(const Solid& a, const Solid& b, const Meeting& meeting, std::vector<ContactPoint>& out);

private:
    enum class After { GoOn, PacksEnd };  // 0, 3

    bool meetLater(const Solid& a, const Solid& b, Meeting& out);
    After touch(Solid& a, Solid& b);
    // Each gives back whether the two may go on touching
    bool pair(Pack& a, Pack& b, unsigned with);
    Pack& child(const Pack& of, size_t i) const;
    bool pairGroundWith(Pack& a, Solid& ground);
    bool ask(const Solid& a, const Solid& b, const Meeting& meeting, const std::array<V3, 2>& points, const V3& middle, double speed, After& after);

    struct Axis {
        V3 way;
        double used = 0;
    };
    struct Ignored {
        Pack *a, *b;
        f32 until;
        bool begun = false;  // the later versions gather them when the search for contacts begins (PS2 0x16bd20, HD 0x223d54): one more counts from the next step on
    };
    Host& host_;
    const Materials& materials_;
    double now_ = 0;
    std::unordered_map<uint64_t, Axis> axes_;  // 0x2c04c0: where to look first; only looked up, its order counts for nothing
    std::vector<Ignored> ignored_;                       // 0x2b35e0
};

}  // namespace rerun::physics

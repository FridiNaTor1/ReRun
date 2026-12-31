#pragma once
// The opening before a match (0x198af0, 0x1984d0, 0x197710): the first player's camera flies from one car to the next and names the
// drivers, while no car can move. It is part of the game: the cars stand as long as it lasts, and it ends for everybody at once.
#include <optional>
#include <vector>

#include "funcs/ai.h"
#include "world/camera.h"
#include "world/note.h"
#include "world/object.h"
#include "world/pack.h"
#include "world/picture.h"

namespace rerun::world {

class Opening final : public Object {
public:
    using Object::Object;

    static void begin(World& world);  // 0x198af0, in the first step; with nobody who looks there is none
    void skip();                      // 0x193f50: somebody pressed a button

    // What is written over the picture until `until`: the driver of this car, or the greeting when it is null
    struct Words {
        const Pack* driver = nullptr;  // with teams the first one of it
        float since = 0, until = 0;
        SeenOpening::Preview preview = SeenOpening::Preview::None;
    };
    Words words;

    // The last line ("Go!") outlives the opening that posted it.
    struct Countdown final : Note {
        uint8_t item = 0;
        float since = 0;
        void state(StateHash& h) const override { h.add(item), h.add(since); }
    };
    bool touring() const { return part_ != Part::Countdown || !cameras_.empty(); }
    // Ours, with more than seven cars: every camera goes to a few drivers of its own, its car the last, and `visited` is whom it looks at
    bool shared() const { return !tours_.front().stops.empty(); }
    const Pack* visited(size_t camera) const;  // the first one of a team
    const std::vector<uint8_t>& visitedGroup(size_t camera) const;  // all it looks at, by their numbers in `cars`
    const std::vector<Ref<Pack>>& cars() const { return cars_; }

    void drop() override;
    void state(StateHash&) const override;

private:
    // The camera flies to the car; its driver sees it; it stays
    enum class Part : uint8_t { Flies = 0, Greets = 1, Stays = 2, Countdown = 3, Flags = 4, Race = 5 };
    struct Sight {
        physics::V3 at, from;  // what the camera looks at, and where it is
    };

    // What the camera of one does. All go by the same clock
    struct Tour {
        Ref<Camera> camera;         // +10
        Sight now, next;            // +20, +2c; +38, +44
        float bow = 0.25f;          // how high a flight goes, as a part of its length
        std::vector<uint8_t> stops;  // of the groups; empty: all, one after the other
        bool ready = false, cut = false;  // the way to the next one is known already, and that there is none
        bool rests = false;               // at the countdown: it gets behind its car by itself
    };

    void step();                   // 0x1984d0
    void hold();                   // 0x195830: the cars stand still
    void fly(Tour& tour);
    bool open(const Tour& tour, float bow) const;
    void cut(Tour& tour);  // to where the flight ends
    void look(Tour& tour, const Sight& at, uint8_t rank);
    bool findBow(Tour& tour) const;
    bool cuts(Tour& tour) const;  // Ours, under Overdrive: the original's height, or the next one with nothing in the way. With none it is a cut
    Sight sightOf(const Tour& tour, const Pack& car, bool flag = false) const;
    const std::vector<uint8_t>* groupOf(const Tour& tour, int stop) const;
    Pack* carOf(const Tour& tour, int stop) const;
    Sight sightOf(const Tour& tour, int stop);
    std::optional<Sight> sightOf(const std::vector<uint8_t>& group) const;
    size_t stops() const { return tours_.front().stops.empty() ? groups_.size() : tours_.front().stops.size(); }
    void shareTeams();
    void share();  // the cameras among the drivers
    void prepare();
    void previewRace();
    void previewFlags();
    void guideFlag(float elapsed);
    void startTour();
    bool soon() const;
    void startCountdown();
    void restoreCameras();
    void end();                    // 0x197710

    std::vector<Ref<Pack>> cars_;       // +8
    std::vector<std::vector<uint8_t>> groups_;       // ours: who is introduced together. Each car alone, but with teams those that stand side by side
    std::vector<std::optional<Sight>> groupSights_;  // from where all of a group are in the picture, once it is known
    float flight_ = 1, stay_ = 2.5f;                 // ours: of many teams each has less time
    std::vector<Ref<Camera>> cameras_;  // +c: of the other players, out of the way
    std::vector<Tour> tours_{1};
    Ref<Pack> eye_;                     // +14: a pack that goes with the camera, for the drivers to look at
    std::vector<Ref<Path>> route_;
    Ref<Pack> flag_;
    physics::V3 destination_;
    funcs::Navigation navigation_;
    int car_ = -1;                      // +18: -1 before the first one
    Part part_ = Part::Stays;           // +1c
    float since_ = 0, until_ = 0;       // +50, +54
    float began_ = 0;
};

}  // namespace rerun::world

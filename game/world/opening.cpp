#include "world/opening.h"

#include <algorithm>
#include <cmath>

#include "funcs/driver_orders.h"
#include "funcs/figure.h"
#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "physics/joints.h"
#include "physics/number.h"
#include "world/events.h"
#include "world/match_grid.h"
#include "world/state_hash.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

constexpr uint8_t kRank = 3, kPreviewRank = 4;
constexpr float kGreeting = 1, kFlight = 1, kStay = 2.5f, kWords = 3;  // seconds
constexpr float kFarthest = 120;  // that the camera follows in a second
constexpr float kWhole = 30;  // ours: with many cars, from the first picture to "Go!"
constexpr float kMusic = 1.5f;       // 0x2b49e0
constexpr uint32_t kOver = 0x1d;     // the event at its end
constexpr const char* kEye = "dwSmooshHandler1";

Opening::Words introduce(const World& world, const Pack* car) {
    const float duration = world.setup.rules.overdrive() || (car && world.setup.teams()) ? 2.0f : kWords;  // HD 0x24ed6c
    return {car, world.time(), world.time() + duration};
}

double shortWay(double angle) {  // 0x1df9e0
    return angle - physics::toNearest(angle * 0.15915494f) * static_cast<double>(6.2831855f);
}

}  // namespace

void Opening::begin(World& world) {
    const Ref<Opening> opening = new Opening(world);
    opening->cars_ = startingCars(world);  // HD 0x24a1cc
    if (opening->cars_.empty() || world.cameras.empty()) return;
    // The original also turns the effects down to 0.625 and the voices to 1 (0x198af0): whoever plays the sound does it as long as this lasts
    world.opening = opening;
    world.inhibitDamage = world.setup.rules.overdrive();  // HD 0x24a3b0, PS2 0x189254
    world.beat.setLoudness(kMusic);
    if (world.setup.teams()) {
        for (const auto& together : teamGroups(world)) {
            std::vector<uint8_t> group;
            for (const size_t number : together)
                if (const auto at = std::ranges::find(opening->cars_, world.matchCars[number]); at != opening->cars_.end()) group.push_back(static_cast<uint8_t>(at - opening->cars_.begin()));
            if (!group.empty()) opening->groups_.push_back(std::move(group));
        }
    } else {
        for (size_t i = 0; i < opening->cars_.size(); ++i) opening->groups_.push_back({static_cast<uint8_t>(i)});
    }
    opening->groupSights_.resize(opening->groups_.size());
    opening->hold();
    if (!world.setup.rules.overdrive()) {
        for (const Ref<Pack>& car : opening->cars_)
            if (const auto ground = world.groundBelow(car->body->place, car.get())) car->body->place = *ground;
    }
    opening->words = introduce(world, nullptr);
    Tour& tour = opening->tours_.front();
    tour.camera = world.cameras.front();
    opening->cameras_.assign(world.cameras.begin() + 1, world.cameras.end());
    world.cameras.resize(1);
    tour.now = {V3(0, 0, 24), world.level->openingFrom};
    tour.camera->goTo(tour.now.from, &tour.now.at, true, kRank);
    opening->began_ = opening->since_ = world.time(), opening->until_ = world.time() + kGreeting;
    // Ours: Team Smack Attack and 52 Pickup say what they are before the drivers come
    if (world.setup.coins()) opening->words.preview = SeenOpening::Preview::Coins;
    else if (world.setup.mode == pita::GameMode::Smacks && world.setup.teams()) opening->words.preview = SeenOpening::Preview::TeamSmacks;
    else if (world.setup.rules.overdrive() && world.setup.mode != pita::GameMode::Smacks) {
        const bool race = world.setup.mode == pita::GameMode::Race;
        opening->car_ = 0;
        opening->part_ = race ? Part::Race : Part::Flags;
        opening->until_ = world.time() + (race ? 24.0f : 16.0f);  // HD 0x24a9cc, 0x24aa90
        tour.next = tour.now;
        opening->words.preview = !race ? SeenOpening::Preview::Flags : world.setup.teams() ? SeenOpening::Preview::TeamRace : SeenOpening::Preview::Race;
    }
    if (opening->part_ == Part::Stays) opening->share();
    for (const Ref<Pack>& screen : world.activeScreens)
        if (screen->shared->name() == kEye) {
            opening->eye_ = screen;
            break;
        }
    world.eachStep({[](World&, Object* o, int) { static_cast<Opening*>(o)->step(); }, opening, 0});
}

void Opening::drop() { cars_.clear(), groups_.clear(), groupSights_.clear(), cameras_.clear(), route_.clear(), flag_ = {}, tours_.assign(1, {}), eye_ = {}; }

const std::vector<uint8_t>* Opening::groupOf(const Tour& tour, int stop) const {
    if (stop < 0 || static_cast<size_t>(stop) >= stops()) return nullptr;
    return &groups_[tour.stops.empty() ? static_cast<size_t>(stop) : tour.stops[static_cast<size_t>(stop)]];
}
Pack* Opening::carOf(const Tour& tour, int stop) const {
    const auto* group = groupOf(tour, stop);
    return group ? cars_[group->front()].get() : nullptr;
}

const std::vector<uint8_t>& Opening::visitedGroup(size_t camera) const {
    static const std::vector<uint8_t> none;
    if (!visited(camera)) return none;
    return *groupOf(tours_[camera], part_ == Part::Countdown ? static_cast<int>(stops()) - 1 : car_);
}

const Pack* Opening::visited(size_t camera) const {
    if (!words.driver || camera >= tours_.size()) return nullptr;
    return carOf(tours_[camera], part_ == Part::Countdown ? static_cast<int>(stops()) - 1 : car_);  // there car_ counts the words
}

// The original visits every car, 3.6 s each: 64 would take four minutes. With more than its seven every camera has a way of its own, to some from all over the
// list, to the next ones after its car (who play at the same machine follow each other) and to that car, so many that everything together takes half a minute.
void Opening::share() {
    if (world.setup.teams()) return shareTeams();
    if (cars_.size() <= world.setup.carsAtLeast()) return;
    restoreCameras();
    const double each = kFlight + kStay + 2.0 / World::kStepsPerSecond, left = kWhole - (world.time() - began_) - kGreeting - 2;
    const size_t count = static_cast<size_t>(std::clamp(static_cast<int>(left / each), 2, 7)), all = cars_.size();
    const Tour first = tours_.front();
    tours_.assign(world.cameras.size(), first);
    for (size_t i = 0; i < tours_.size(); ++i) {
        Tour& tour = tours_[i];
        if (tour.camera = world.cameras[i]; i) tour.camera->goTo(first.camera->place.position, &first.now.at, true, kRank);
        const auto own = std::ranges::find_if(cars_, [&](const Ref<Pack>& car) { return car.get() == tour.camera->watched.get(); });
        const size_t from = own == cars_.end() ? i % all : static_cast<size_t>(own - cars_.begin());
        const auto add = [&](size_t car) {
            while (std::ranges::find(tour.stops, static_cast<uint8_t>(car % all)) != tour.stops.end()) ++car;
            tour.stops.push_back(static_cast<uint8_t>(car % all));
        };
        for (size_t k = 0; k < std::min<size_t>(count, 4); ++k) add(from + k);
        for (size_t k = 4; k < count; ++k) add(from + (k - 3) * all / (count - 3));
        std::ranges::reverse(tour.stops);
    }
}

// Teams: every camera goes to all of them in the same order, but to its own one last. Sixteen take half a minute, a few have as long as drivers have
void Opening::shareTeams() {
    restoreCameras();
    const auto teams = static_cast<double>(groups_.size());
    const double each = (kWhole - (world.time() - began_) - kGreeting - 2) / teams - 2.0 / World::kStepsPerSecond;
    if (each < kFlight + kStay) {
        const auto whole = static_cast<float>(std::max(each, 1.45));
        flight_ = std::max(0.5f, whole * 0.3f), stay_ = whole - flight_;
    } else stay_ = std::min(static_cast<float>(each) - kFlight, 3.0f);  // four at once take longer to look at than one
    const Tour first = tours_.front();
    tours_.assign(world.cameras.size(), first);
    for (size_t i = 0; i < tours_.size(); ++i) {
        Tour& tour = tours_[i];
        if (tour.camera = world.cameras[i]; i) tour.camera->goTo(first.camera->place.position, &first.now.at, true, kRank);
        size_t own = groups_.size() - 1;
        for (size_t g = 0; g < groups_.size(); ++g)
            if (std::ranges::any_of(groups_[g], [&](uint8_t car) { return cars_[car].get() == tour.camera->watched.get(); })) own = g;
        for (size_t g = 0; g < groups_.size(); ++g)
            if (g != own) tour.stops.push_back(static_cast<uint8_t>(g));
        tour.stops.push_back(static_cast<uint8_t>(own));
    }
}

// The ways of all these cameras in one step would take too long: each has a step of its own for it, while the one before is looked at
void Opening::prepare() {
    if (tours_.front().stops.empty()) return;
    const float length = until_ - since_;
    const auto steps = static_cast<size_t>(std::max(1.0f, length * World::kStepsPerSecond - 4)), now = static_cast<size_t>((world.time() - since_) * World::kStepsPerSecond + 0.5f);
    for (size_t i = 0; i < tours_.size(); ++i) {
        Tour& tour = tours_[i];
        if (!groupOf(tour, car_ + 1) || tour.ready || i % steps > now) continue;
        tour.next = sightOf(tour, car_ + 1);
        tour.ready = true, tour.cut = cuts(tour);
    }
}

// With many cars the drivers have their turn after two thirds of the time, however long the way through the gates or of the flag is
bool Opening::soon() const {
    if (cars_.size() <= world.setup.carsAtLeast()) return false;
    float most = kWhole * 2 / 3;
    if (world.setup.teams()) most = std::clamp(kWhole - kGreeting - 2 - 1.6f * static_cast<float>(groups_.size()), 6.0f, most);
    return world.time() - began_ >= most;
}

void Opening::startTour() {  // HD 0x249f78
    tours_.front().now = tours_.front().next;
    car_ = -1;
    part_ = Part::Stays;
    since_ = world.time();
    until_ = since_ + kGreeting;
    words = introduce(world, nullptr);
    route_.clear();
    flag_ = {};
    navigation_ = {};
    share();
}

// PS2 0x1c6dc0. Walk the links in order, including ones entered at their
// far end. The look-ahead leaving the last link ends the flight.
static bool sampleRoute(const std::vector<Ref<Path>>& paths, float distance, V3& point) {
    const CheckPoint* at = paths.front()->from.get();
    for (size_t i = 0; i < paths.size(); ++i) {
        const auto& path = paths[i];
        const bool forward = path->from == at;
        if (distance <= path->length || i + 1 == paths.size()) {
            const float part = path->length > 0 ? std::min(distance * (1.0f / path->length), 1.0f) : 0;
            V3 tangent;
            path->curve().at(forward ? part : 1 - part, point, tangent);
            point.z += 2.5;
            return distance <= path->length;
        }
        distance -= path->length;
        at = (forward ? path->to : path->from).get();
    }
    return false;
}

void Opening::previewRace() {  // HD 0x24def8
    Sight& next = tours_.front().next;
    if (route_.empty()) {
        if (auto* start = dynamic_cast<CheckPoint*>(findInWorld(world, "race_rookie"))) route_ = raceRoute(*start);
        if (route_.empty()) return;
    }
    const float along = (world.time() - since_ - 2) * 1.5f;
    const float distance = std::max(along, 0.f);
    sampleRoute(route_, distance, next.from);
    const bool more = sampleRoute(route_, distance + 0.125f, next.at);
    if (along < 0) {
        V3 way = next.at - next.from;
        physics::normalize(way);
        next.from -= way * 32;
        next.from.z += 2;
    }
    look(tours_.front(), next, kPreviewRank);
    if (!more || soon()) {
        next.from.z += 4;
        next.at = cars_.front()->root().place().position;
        next.at.z += 2;
        startTour();
    }
}

void Opening::guideFlag(float elapsed) {  // HD 0x24d91c
    Sight& next = tours_.front().next;
    until_ = world.time() + 4;
    physics::Frame& root = *flag_->root().body;
    const V3 circle = destination_ - V3(0, 0, 8);
    physics::Pose goal;
    if (navigation_.guideFlag(world, root.pose.position, circle, goal.position)) {
        V3 ahead = root.speed.linear + physics::axisX(root.pose.turn);
        ahead.z *= 0.5;
        goal.turn = physics::along(ahead);
        if (const auto ground = world.groundBelow(goal, flag_.get())) goal = *ground;
        const V3 turn = physics::axisAngle(physics::turnOver(root.pose.turn, goal.turn));
        physics::pushInWorld(root, {physics::springPull(goal.position - root.pose.position, root.speed.linear, 2.5, 1),
                                    physics::springPull(turn, root.speed.angular, 3, 0.5)}, 7);
        next.at = root.pose.position;
        V3 behind = tours_.front().camera->place.position - next.at;
        physics::normalize(behind);
        next.from = next.at + behind * 8;
    }

    // It is the camera's horizontal distance that triggers the throw.
    const V3 away = tours_.front().camera->place.position - circle;
    if (away.x * away.x + away.y * away.y > 1600 && elapsed <= 64) return;
    world.raise({0x1a, flag_.get(), &flag_->root(), {root.pose, root.speed}});
    constexpr float flight = 1.5f;
    V3 speed = (circle - root.pose.position) * static_cast<double>(1.f / flight);
    speed.z -= world.gravity().z * flight * 0.5;
    physics::pushToSpeed(root, {speed, {}}, 8);
    car_ = 5;
    next.at = destination_;
    next.from.z = destination_.z;
}

void Opening::previewFlags() {  // HD 0x24d530, PS2 0x1877d0
    Sight& next = tours_.front().next;
    if (!flag_) {
        std::vector<Pack*> choices;
        for (const auto& p : world.active)
            if (p->kind() == 8 && p->driven) choices.push_back(p.get());
        if (!choices.empty()) flag_ = choices[world.random.below(static_cast<uint32_t>(choices.size()))];
    }
    const float now = world.time(), elapsed = now - since_;
    if (flag_ && (car_ == 1 || car_ == 2)) next = sightOf(tours_.front(), *flag_, true);
    if (flag_ && car_ == 3) next.at = flag_->root().place().position;
    look(tours_.front(), next, kPreviewRank);
    if (flag_) {
        Frame& frame = flag_->root();
        physics::Frame& root = *frame.body;
        if (car_ == 0 && elapsed > 1.5f) {
            car_ = 1;
            words = introduce(world, nullptr);
            words.preview = SeenOpening::Preview::Take;
        }
        if (car_ == 1 && elapsed > 3) {
            car_ = 2;
            destination_ = root.pose.position + V3(0, 0, 6);
            world.raise({0x1e});
        }
        if (car_ == 2 && elapsed > 4.5f) {
            car_ = 3;
            words = introduce(world, nullptr);
            words.preview = SeenOpening::Preview::Return;
        }
        if (car_ == 3 && elapsed > 6) {
            car_ = 4;
            world.raise({0x1a, flag_.get(), &frame, {root.pose, root.speed}});
            if (const Pack* circle = flagCircle(*cars_.front())) destination_ = circle->root().place().position + V3(0, 0, 8);
        }
        if (car_ == 4) guideFlag(elapsed);
        if (now + 3.5f <= until_) {
            if (car_ == 2 || car_ == 3) {
                const V3 turn = physics::axisAngle(physics::turnOver(root.pose.turn, {}));
                physics::pushInWorld(root, {physics::springPull(destination_ - root.pose.position, root.speed.linear, 6, 1),
                                            physics::springPull(turn, root.speed.angular, 1, 0.5)}, 7);
            } else if (car_ == 5) physics::pushInWorld(root, {world.gravity(), {}}, 7);
        }
    }
    // The flag can take twice as long to the circle
    if (now >= until_ || soon()) startTour();
}

void Opening::startCountdown() {  // HD 0x24d2cc
    part_ = Part::Countdown;
    since_ = world.time();
    until_ = 0;
    // From here HD's camera makes straight for the player's car, through hills and houses. Ours takes the bow of the other flights when they are in the way
    for (Tour& tour : tours_) {
        Camera& camera = *tour.camera;
        tour.now = {camera.lookAt, camera.place.position}, tour.next = {camera.gaze(), camera.rest()};
        tour.rests = camera.reachesRest([this](const physics::Ray& ray, physics::RayHit& hit) { return world.space->ray(ray, hit); });
        if (tour.rests) continue;
        if (!findBow(tour)) cut(tour);
        until_ = since_ + kFlight;
    }
    car_ = 0;  // reused as the index of the last line
}

void Opening::skip() {
    if (world.setup.rules.overdrive()) {  // HD 0x24f360
        if (part_ == Part::Countdown) return;
        if (part_ == Part::Race || part_ == Part::Flags) return startTour();
        startCountdown();
    } else {
        until_ = 0;
        part_ = Part::Stays;
        car_ = static_cast<int>(stops());
    }
    world.beat.endPiece(world.stepCount());
}

void Opening::hold() {
    constexpr double perSecond = World::kStepsPerSecond;  // 0x2be41c
    for (const Ref<Pack>& car : cars_) {
        physics::Frame& root = *car->root().body;
        physics::pushInWorld(root, {root.speed.linear * -perSecond, root.speed.angular * -perSecond}, 7);  // 0x1a9960 with a speed of 0
        if (funcs::Figure* driver = funcs::figureOn(*car)) driver->quietUntil = static_cast<float>(static_cast<double>(world.time()) + 4.0);  // 0x195830
    }
}

Opening::Sight Opening::sightOf(const Tour& tour, const Pack& car, bool flag) const {
    const physics::Pose& place = car.root().place();
    Sight out;
    out.at = place.position;
    if (world.setup.rules.overdrive()) {  // HD 0x24cbc0, PS2 0x187540
        out.at.z += 1.5;
        V3 side = physics::rotateBack(place.turn, tour.camera->place.position - out.at);
        if (flag) {
            if (side.x == 0 && side.y == 0) side.x = 1;
            physics::normalizeFlat(side);
            side = {side.x * 8, side.y * 8, 2};
        } else side = {3.5, side.y <= 0 ? -3.0 : 3.0, -1};
        out.from = out.at + physics::rotate(place.turn, side);
        return out;
    }
    out.at.z = out.at.z + 1.0;
    // From the front, and from the side on which the original's sum comes out: it turns the camera's place in the world, not its way to the car
    const f32 side = physics::rotateBack(place.turn, tour.now.from).y;
    out.from = physics::rotate(place.turn, V3(3.5, side <= 0 ? -3.0 : 3.0, 1.0)) + out.at;
    return out;
}

// All of a team in one picture, also on a screen of 4:3: from their front, a little from the side and from above, as near as it goes with nothing before any of
// them. The nearest to the original's angle comes first
std::optional<Opening::Sight> Opening::sightOf(const std::vector<uint8_t>& group) const {
    std::vector<V3> cars;
    V3 middle;
    for (const uint8_t car : group) cars.push_back(cars_[car]->root().place().position), middle += cars.back() * (1.0 / static_cast<double>(group.size()));
    const auto turn = cars_[group.front()]->root().place().turn;
    const V3 ahead = physics::axisX(turn);
    const double heading = physics::arcTangent(static_cast<double>(ahead.y), static_cast<double>(ahead.x));
    // Here also what can be driven over counts, and the cars of others
    const auto free = [this](const V3& from, const V3& to, double thick) {
        const auto ask = [this](const physics::Ray& r, physics::RayHit& hit) { return world.space->ray(r, hit); };
        physics::Ray ray;
        ray.from = from, ray.along = to - from, ray.length = std::sqrt(physics::squared(ray.along));
        physics::normalize(ray.along);
        ray.later = true, ray.meets = {false, true, true, true}, ray.thick = thick;
        physics::RayHit hit;
        return openWay(ask, from, to, thick) && !ask(ray, hit);
    };
    constexpr double kHalf = 0.5 / Camera::kView;  // of the picture's width, at a distance of one
    std::optional<Sight> best;
    double most = -1e9;
    for (const double high : {0.22, 0.4, 0.65, 1.0})
        for (const double side : {20, -20, 5, -5, 40, -40, 60, -60}) {
            const double angle = heading + side * 3.14159265358979 / 180;
            const auto turned = physics::sineCosine(angle);
            const V3 way(turned.cosine, turned.sine, high);
            Sight sight;
            sight.at = middle + V3(0, 0, 1);
            bool fits = false;
            for (double far = 5; !fits && far <= 24; far += 0.5) {
                sight.from = sight.at + way * far;
                V3 look = sight.at - sight.from;
                physics::normalize(look);
                V3 right(look.y, -look.x, 0);
                physics::normalize(right);
                const V3 up = physics::cross(right, look);
                fits = std::ranges::all_of(cars, [&](const V3& car) {
                    // The corners of a car, and the driver above it
                    for (const double aside : {-1.8, 1.8})
                        for (const double above : {-0.5, 3.0}) {
                            const V3 to = car + right * aside + V3(0, 0, above) - sight.from;
                            const double depth = static_cast<double>(physics::dot(to, look));
                            if (depth < 1 || std::abs(static_cast<double>(physics::dot(to, right))) > depth * kHalf * 0.85 ||
                                std::abs(static_cast<double>(physics::dot(to, up))) > depth * kHalf * Camera::kPicture * 0.72) return false;
                        }
                    return true;
                });
            }
            if (!fits || !free(sight.at + V3(0, 0, 2.5), sight.from, 0.5)) continue;
            const auto seen = static_cast<size_t>(std::ranges::count_if(cars, [&](const V3& car) {
                V3 toCar = car + V3(0, 0, 1.0) - sight.from;  // to its front; a car of the same team can hide it too
                const double far = std::sqrt(static_cast<double>(physics::squared(toCar)));
                return far > 3 && free(sight.from, sight.from + toCar * (1 - 2.6 / far), 0.25);
            }));
            // Cars of others between them and the camera, or at its lens
            V3 look = sight.at - sight.from;
            physics::normalize(look);
            double nearest = 1e9;
            for (const V3& car : cars) nearest = std::min(nearest, static_cast<double>(physics::dot(car - sight.from, look)));
            bool atLens = false;
            const auto before = std::ranges::count_if(cars_, [&](const Ref<Pack>& other) {
                const V3 place = other->root().place().position;
                if (std::ranges::any_of(cars, [&](const V3& car) { return physics::squared(car - place) < 1; })) return false;
                const V3 to = place + V3(0, 0, 1) - sight.from;
                const double depth = static_cast<double>(physics::dot(to, look)), away = std::sqrt(static_cast<double>(physics::squared(to)));
                const double aside = std::sqrt(std::max(0.0, away * away - depth * depth));
                if (away < 5) atLens = true;
                return away < 5 || (depth > 0 && depth < nearest - 1 && aside < depth * kHalf + 2);
            });
            const double worth = static_cast<double>(seen) - 0.6 * static_cast<double>(before) - (atLens ? 3 : 0);
            if (worth > most) most = worth, best = sight;
            if (seen == cars.size() && !before) return best;
        }
    return best;
}

Opening::Sight Opening::sightOf(const Tour& tour, int stop) {
    const auto& group = *groupOf(tour, stop);
    if (group.size() > 1) {
        auto& sight = groupSights_[static_cast<size_t>(&group - groups_.data())];
        if (!sight) sight = sightOf(group);
        if (sight) return *sight;
    }
    return sightOf(tour, *cars_[group.front()]);
}

void Opening::fly(Tour& tour) {
    const Sight &now = tour.now, &next = tour.next;
    if (tour.camera->stuck) return cut(tour);
    f32 part = (world.time() - since_) / (static_cast<double>(until_) - since_);
    if (part > 1) part = 1.0;
    V3 from = physics::between(now.from, part, next.from);
    // It turns faster than it goes
    f32 turned = part * 1.5;
    if (turned >= 1) turned = 1.0;
    const Angles a = anglesOf(now.at - now.from), b = anglesOf(next.at - next.from);
    const f32 tilt = b.tilt - a.tilt, turn = b.turn - a.turn;
    const V3 way = wayOf({shortWay(turn) * turned + a.turn, shortWay(tilt) * turned + a.tilt}) * 4.25;
    const V3 at = way + physics::between(now.from, turned, next.from);
    // In a bow, a quarter of the way high
    const V3 across = now.from - next.from;
    const f32 half = (part + part) - 1.0;
    from.z = (1.0 - half * half) * std::sqrt(physics::squared(across)) * tour.bow + from.z;
    tour.camera->goTo(from, &at, false, kRank);
}

// Nothing that stands still is in the way of a flight that rises by this part of its length
bool Opening::open(const Tour& tour, float bow) const {
    const Sight &now = tour.now, &next = tour.next;
    const V3 way = next.from - now.from;
    const double across = std::sqrt(physics::squared(way));
    const int pieces = std::clamp(static_cast<int>(across / 6), 8, 96);
    V3 last = now.from;
    for (int i = 1; i <= pieces; i++) {
        const double part = static_cast<double>(i) / pieces, half = part * 2 - 1;
        V3 at = now.from + way * part;
        at.z += (1 - half * half) * across * bow;
        // The camera only follows this way: leave it room
        const double thick = std::clamp(std::min(part, 1 - part) * across * 0.25, 0.125, 4.0);
        if (!openWay([this](const physics::Ray& ray, physics::RayHit& hit) { return world.space->ray(ray, hit); }, last, at, thick)) return false;
        last = at;
    }
    return true;
}

bool Opening::findBow(Tour& tour) const {
    for (const float bow : {0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 0.125f, 0.0f}) {
        tour.bow = bow;
        if (open(tour, bow)) return true;
    }
    return false;
}

// With many teams a flight has little time: farther than the camera can follow in it, it does not fly
bool Opening::cuts(Tour& tour) const {
    if (!world.setup.rules.overdrive() && !world.setup.teams()) return false;
    const float most = kFarthest * flight_;
    if (flight_ < kFlight && physics::squared(tour.next.from - tour.now.from) > most * most) return true;
    return !findBow(tour);
}

void Opening::cut(Tour& tour) {
    tour.now = tour.next, tour.bow = 0;
    tour.camera->stuck = true;
    look(tour, tour.next, kRank);
}

void Opening::look(Tour& tour, const Sight& at, uint8_t rank) {
    Camera& camera = *tour.camera;
    camera.goTo(at.from, &at.at, camera.stuck, rank);
    if (camera.stuck) camera.place.turn = physics::along(at.at - at.from);
}

void Opening::step() {
    hold();
    if (const auto* group = groupOf(tours_.front(), car_); eye_ && group) {
        eye_->setPlace(tours_.front().camera->place);
        for (const uint8_t car : *group) cars_[car]->notes.get<DriverCues>().who = eye_.get();
    }
    const float now = world.time();
    switch (part_) {
        case Part::Flags: return previewFlags();
        case Part::Race: return previewRace();
        case Part::Flies:
            for (Tour& tour : tours_) fly(tour);
            if (until_ > now) return;
            for (Tour& tour : tours_) {
                // The camera follows its way with a lag and can hang behind a rock when the time is over
                if (world.setup.teams() && physics::squared(tour.camera->place.position - tour.next.from) > 16) cut(tour);
                tour.now = tour.next;
            }
            since_ = now, until_ = static_cast<float>(static_cast<double>(world.stepLength()) + world.stepLength() + now);
            part_ = Part::Greets;
            words = introduce(world, carOf(tours_.front(), car_));
            return;
        case Part::Greets:
            for (const Tour& tour : tours_)
                for (const uint8_t car : *groupOf(tour, car_)) cars_[car]->notes.get<DriverCues>().bits |= DriverCues::kGreets;
            if (until_ <= now) since_ = now, until_ = now + stay_, part_ = Part::Stays;
            for (Tour& tour : tours_) look(tour, tour.now, kRank);
            return;
        case Part::Stays:
            for (Tour& tour : tours_) look(tour, tour.now, kRank);
            prepare();
            if (until_ > now) return;
            car_++, part_ = Part::Flies;
            if (static_cast<size_t>(car_) >= stops()) {
                if (world.setup.rules.overdrive()) return startCountdown();
                return end();
            }
            since_ = now, until_ = now + flight_;
            for (Tour& tour : tours_) {
                if (!std::exchange(tour.ready, false)) {
                    tour.next = sightOf(tour, car_);
                    tour.cut = cuts(tour);
                }
                if (std::exchange(tour.cut, false)) cut(tour);
            }
            return;
        case Part::Countdown: {  // HD 0x24d2ec, PS2 0x1877d0
            if (now < until_)
                for (Tour& tour : tours_)
                    if (!tour.rests) fly(tour);
            restoreCameras();
            const int item = static_cast<int>(std::floor((now - since_) * 2));
            if (item == car_) return;
            car_ = item;
            auto& line = world.notes.get<Countdown>();
            line.item = static_cast<uint8_t>(std::min(item, 4));
            line.since = now;
            words = {};
            if (item > 3) end();
            return;
        }
    }
}

void Opening::restoreCameras() {
    world.cameras.insert(world.cameras.end(), cameras_.begin(), cameras_.end());
    cameras_.clear();
}

void Opening::end() {
    const Ref<Opening> self = this;
    world.endEachStep(this);
    world.opening = {};
    world.inhibitDamage = false;  // HD 0x24e268, PS2 0x186844
    world.beat.setLoudness(1);
    world.raise({kOver, nullptr, nullptr, {}, 0});
    // 0x184d40: the keys do again what they do in a match
    const auto triggersWait = [](World& w, Object* level, int until) {
        if (until <= static_cast<int>(w.ticks())) w.endEachStep(level);
        else for (Player& player : w.players) player.input.release(match::PlayerInput::kTriggers);
    };
    world.eachStep({triggersWait, world.level, static_cast<int>(world.ticks() + match::PlayerInput::kTriggersWait)});
    for (const Ref<Pack>& car : cars_)
        if (Func* drives = car->find("rtf_car", false); drives && !drives->shared->deafToOn) drives->turn(Func::Switch::On);
    restoreCameras();
    if (eye_) eye_->setPlace({});
    drop();
}

void Opening::state(StateHash& h) const {
    h.add(car_), h.add(static_cast<uint8_t>(part_));
    const Tour& first = tours_.front();
    h.add(first.now.at), h.add(first.now.from), h.add(first.next.at), h.add(first.next.from);
    h.add(since_), h.add(until_);
    if (world.setup.rules.overdrive()) h.add(words.since), h.add(first.bow);
    if (part_ == Part::Race) h.add(route_);
    if (part_ == Part::Flags) h.add(flag_), h.add(destination_), navigation_.state(h);
    for (size_t i = 1; i < tours_.size(); ++i) h.add(tours_[i].now.from), h.add(tours_[i].next.from), h.add(tours_[i].bow);
}

}  // namespace rerun::world

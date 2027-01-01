#include "play/replayer.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

#include "data/disc.h"
#include "online/session/retrace.h"
#include "world/pack.h"

namespace rerun::play {

// The near and the far view of the one who is watched, beside the match's own. The match has one view for everybody, so these go along outside
// it, and begin anew at every jump: for one second before it they are stepped with what nobody sees
struct Replayer::Aside {
    std::optional<size_t> player;
    std::array<std::optional<world::Camera::Side>, match::kCarViews> of;

    // From high over the car, always looking the same way. Where a wall or the trees are between them it comes nearer, and when it has to come very near it
    // looks from another side instead
    struct Above {
        physics::V3 look;
        double turn = 0, reach = 1;
        int near = 0;  // steps
        bool covered = false;  // under a roof: the usual camera is the better one
        uint32_t cuts = 0;
        physics::Pose place, before;
    };
    std::optional<Above> above;
    std::optional<double> stood;  // so high the car was when there was ground under it

    static physics::V3 away(double turn) { return {-16 * std::cos(turn), -16 * std::sin(turn), 27}; }
    static double room(const world::Camera::Ray& ray, const physics::V3& from, double turn) {
        for (const double part : {1.0, 0.85, 0.7, 0.55, 0.4, 0.25})
            if (world::openWay(ray, from, from + away(turn) * part, 0.5)) return part;
        return 0.2;
    }
    void rise(const world::World& world, const world::Camera& camera, const world::Camera::Ray& ray) {
        const world::Pack* car = camera.watched.get();
        if (!car || world.opening) return;
        constexpr int kSides = 8, kPatience = kStepsPerSecond / 2;
        // Who sinks, or falls out of the arena, is not looked after any longer: there is nothing below it to be seen
        constexpr double kGround = 60, kSunk = 4;
        physics::V3 middle = car->middle();
        if (!world::openWay(ray, middle + physics::V3{0, 0, 1.5}, middle - physics::V3{0, 0, kGround}, 0.01)) stood = middle.z.value();
        else if (middle.z.value() < stood.value_or(camera.place.position.z.value()) - kSunk) middle = above ? above->look : camera.place.position;
        const bool fresh = !above || physics::squared(middle - above->look) > 15.0 * 15;
        if (!above) above.emplace();
        above->look = fresh ? middle : above->look + (middle - above->look) * 0.35;
        const physics::V3 from = middle + physics::V3{0, 0, 1.5};
        double open = room(ray, from, above->turn);
        above->near = open < 0.6 ? above->near + 1 : 0;
        bool cut = fresh;
        if (open < 0.6 && (fresh || above->near > kPatience)) {
            above->near = 0;
            for (int side = 0; side < kSides; side++) {
                const double turn = side * 2 * std::numbers::pi / kSides, other = room(ray, from, turn);
                if (other > open + 0.2) open = other, above->turn = turn, cut = true;
            }
        }
        if (open < 0.3 && (fresh || above->near == 0)) above->covered = true;
        else if (above->covered && open > 0.5) above->covered = false, cut = true;
        if (cut) above->reach = open;
        else above->reach += std::clamp(open - above->reach, -0.15, 0.02);
        const double down = std::atan2(27, 16), c = std::cos(above->turn), s = std::sin(above->turn);
        physics::Axes axes;
        axes.a = {physics::V3{std::cos(down) * c, std::cos(down) * s, -std::sin(down)}, physics::V3{-s, c, 0}, physics::V3{std::sin(down) * c, std::sin(down) * s, std::cos(down)}};
        above->before = above->place;
        above->place = {above->look + away(above->turn) * above->reach, physics::turnOf(axes)};
        if (cut) above->before = above->place, above->cuts++;
    }

    void drop() { of = {}, above.reset(), stood.reset(); }
    void step(const world::World& world, size_t at, world::Camera& camera, const world::Camera::Ray& ray) {
        if (at != player) return;
        if (world.opening || world.setup.demo) return drop();
        for (const match::CarView view : {match::CarView::Near, match::CarView::Far}) {
            auto& side = of[static_cast<size_t>(view)];
            if (!side) side = camera.side();
            side->see(static_cast<int>(view));
            camera.stepBeside(*side, ray, static_cast<int>(view));
        }
        rise(world, camera, ray);
    }
    void show(const world::World& world, Moment& moment) {
        moment.player = player, moment.views = {}, moment.above.reset();
        if (!player || *player >= moment.picture.cameras.size() || world.opening) return;
        const world::Camera& camera = *world.cameras[*player];
        const auto middle = camera.side();
        for (size_t view = 0; view < of.size(); view++) {
            auto& side = of[view];
            if (!side) continue;
            side->cameraWas = camera.place, side->speedWas = camera.speed, side->jumpsWas = camera.jumps, side->shockWas = middle.shock;
            world::SeenCamera seen = moment.picture.cameras[*player];
            seen.place = side->place, seen.before = side->before, seen.lookAt = side->lookAt, seen.jumps += side->cuts;
            moment.views[view] = seen;
        }
        if (!above || above->covered) return;
        moment.above = moment.picture.cameras[*player];
        moment.above->place = above->place, moment.above->before = above->before, moment.above->lookAt = above->look, moment.above->jumps += above->cuts;
    }
    // As show(), for a step that nobody sees
    void note(const world::World& world) {
        if (!player || *player >= world.cameras.size() || world.opening) return;
        const world::Camera& camera = *world.cameras[*player];
        const auto middle = camera.side();
        for (auto& side : of)
            if (side) side->cameraWas = camera.place, side->speedWas = camera.speed, side->jumpsWas = camera.jumps, side->shockWas = middle.shock;
    }
};

Replayer::Replayer(std::shared_ptr<const LevelData> level, match::Replay replay, bool whole, size_t room)
    : level_(std::move(level)), replay_(std::move(replay)), whole_(whole), room_(room), aside_(std::make_unique<Aside>()), length_(replay_.match.steps) {
    for (size_t i = 0; i < kAhead + 1; i++) free_.push_back(std::make_unique<Moment>());
    if (!replay_.about.seats.empty()) player_ = replay_.about.seats.front();
    thread_ = std::thread([this] { run(); });
}

Replayer::~Replayer() {
    {
        const std::lock_guard hold(lock_);
        stops_ = true, order_++;
    }
    wake_.notify_all();
    thread_.join();
}

Replayer::Stand Replayer::stand() const {
    const std::lock_guard hold(lock_);
    return stand_;
}
float Replayer::checked() const {
    const std::lock_guard hold(lock_);
    return checked_;
}
std::optional<uint32_t> Replayer::strayed() const {
    const std::lock_guard hold(lock_);
    return strayed_;
}
std::string Replayer::error() const {
    const std::lock_guard hold(lock_);
    return error_;
}
uint32_t Replayer::length() const {
    const std::lock_guard hold(lock_);
    return length_;
}
size_t Replayer::waiting() const {
    const std::lock_guard hold(lock_);
    return ready_.size();
}
size_t Replayer::states() const {
    const std::lock_guard hold(lock_);
    return states_;
}
bool Replayer::ends() const {
    const std::lock_guard hold(lock_);
    return last_ && ready_.empty() && !wanted_;
}
std::optional<float> Replayer::going() const {
    const std::lock_guard hold(lock_);
    if (wanted_) return 0.0f;
    return travels_ ? std::optional(way_) : std::nullopt;
}

Moment* Replayer::take() {
    {
        const std::lock_guard hold(lock_);
        if (ready_.empty() || wanted_) return nullptr;
        if (out_) free_.push_back(std::move(out_));
        out_ = std::move(ready_.front());
        ready_.pop_front();
    }
    wake_.notify_all();
    return out_.get();
}

void Replayer::go(uint32_t step) {
    {
        const std::lock_guard hold(lock_);
        wanted_ = std::clamp(step, 1u, std::max(length_, 1u));
        order_++;
        last_ = atTable_ = false;
        while (!ready_.empty()) free_.push_back(std::move(ready_.front())), ready_.pop_front();
    }
    wake_.notify_all();
}

void Replayer::watch(size_t player) {
    const std::lock_guard hold(lock_);
    player_ = player;
}
void Replayer::showTable() {
    const std::lock_guard hold(lock_);
    atTable_ = true;
}

bool Replayer::cancelled(uint64_t order) const {
    const std::lock_guard hold(lock_);
    return order_ != order;
}

void Replayer::run() {
    try {
        work();
    } catch (const std::exception& error) {
        const std::lock_guard hold(lock_);
        stand_ = Stand::Fails, error_ = error.what();
        last_ = true, travels_ = false, wanted_.reset();
    }
}

void Replayer::work() {
    match_ = std::make_unique<online::session::Retrace>(*level_, replay_);
    effects_ = std::make_unique<online::session::Effects>();
    match_->memory().beside([this](size_t i, world::Camera& camera, const world::Camera::Ray& ray) { aside_->step(match_->world(), i, camera, ray); });
    hold();
    if (!check()) return;
    for (;;) {
        std::unique_ptr<Moment> moment;
        std::optional<uint32_t> wanted;
        uint64_t order = 0;
        {
            std::unique_lock hold(lock_);
            wake_.wait(hold, [this] { return stops_ || wanted_ || (!last_ && !free_.empty()); });
            if (stops_) return;
            order = order_;
            if ((wanted = std::exchange(wanted_, std::nullopt))) travels_ = true, way_ = 0;
            else moment = std::move(free_.front()), free_.pop_front();
            if (aside_->player != player_) aside_->drop(), aside_->player = player_;
        }
        if (wanted) {
            travel(*wanted, order);
            const std::lock_guard hold(lock_);
            if (order == order_) travels_ = false;
            continue;
        }
        if (match_->done() && !match_->over()) {  // it broke off here
            const std::lock_guard hold(lock_);
            free_.push_back(std::move(moment));
            if (order == order_) last_ = true;
            continue;
        }
        produce(*moment);
        const std::lock_guard hold(lock_);
        if (order != order_) {
            free_.push_back(std::move(moment));
            continue;
        }
        if (match_->over()) length_ = match_->steps();
        if (match_->strayed()) {
            strayed_ = match_->strayed(), stand_ = Stand::Strays, last_ = true;
            free_.push_back(std::move(moment));
        } else ready_.push_back(std::move(moment));
    }
}

bool Replayer::check() {
    const uint32_t all = replay_.match.steps, most = whole_ ? all : std::min(all, kUnseen);
    while (match_->steps() < most && !match_->done() && !match_->strayed()) {
        advance();
        const std::lock_guard hold(lock_);
        if (stops_) return false;
        checked_ = static_cast<float>(match_->steps()) / static_cast<float>(most);
    }
    const std::lock_guard hold(lock_);
    if (match_->over()) length_ = match_->steps();
    if ((strayed_ = match_->strayed())) {
        stand_ = Stand::Strays, last_ = true;
        return false;
    }
    stand_ = Stand::Plays, checked_ = 1;
    if (!wanted_) wanted_ = 1;
    return length_ > 0;
}

// What is kept stays below `room_`. The further back, the wider apart: the one goes whose gap would be smallest beside its distance from here
void Replayer::hold() {
    const uint32_t steps = match_->steps();
    if (kept_.contains(steps)) return;
    const size_t each = std::max<size_t>(match_->memory().used(), 1), most = std::max<size_t>(room_ / each, 4);
    while (kept_.size() >= most) {
        auto least = kept_.end();
        double smallest = 0;
        for (auto it = std::next(kept_.begin()); it != kept_.end(); ++it) {  // not the beginning
            const auto next = std::next(it);
            const double gap = static_cast<double>(next == kept_.end() ? steps : next->first) - std::prev(it)->first;
            const double away = it->first > steps ? it->first - steps : steps - it->first;
            const double share = gap / std::max(away, 1.0);
            if (least == kept_.end() || share < smallest) least = it, smallest = share;
        }
        spare_.push_back(least->second);
        kept_.erase(least);
    }
    size_t slot = slots_;
    if (spare_.empty()) slots_++;
    else slot = spare_.back(), spare_.pop_back();
    match_->keep(slot);
    kept_.emplace(steps, slot);
    const std::lock_guard both(lock_);
    states_ = kept_.size();
}

void Replayer::note() {
    if (match_->steps() % kEvery == 0 && !match_->over()) hold();
}

void Replayer::advance() {
    match_->step();
    aside_->note(match_->world());
    note();
}

void Replayer::travel(uint32_t step, uint64_t order) {
    scene_ = 0;
    const uint32_t before = step - 1;  // have to be done: the next one is `step`
    const uint32_t run = before > kStepsPerSecond ? before - kStepsPerSecond : 0;
    const auto from = std::prev(kept_.upper_bound(run));  // the beginning is always there
    if (match_->steps() > before || match_->steps() < from->first || match_->celebrates()) {
        match_->back(from->second, from->first);
        aside_->drop();
    }
    const uint32_t start = match_->steps();
    while (match_->steps() < before && !match_->done() && !match_->strayed()) {
        advance();
        const std::lock_guard hold(lock_);
        if (order != order_) return;
        way_ = static_cast<float>(match_->steps() - start) / static_cast<float>(before - start);
    }
}

void Replayer::produce(Moment& moment) {
    effects_->clear();
    if (match_->over()) {
        bool atTable = false;
        {
            const std::lock_guard hold(lock_);
            atTable = atTable_;
        }
        match_->celebrate(moment.picture, atTable, effects_.get());
        moment.scene = ++scene_, moment.player.reset(), moment.views = {}, moment.above.reset();
    } else {
        match_->step(effects_.get());
        match_->see(moment.picture);
        aside_->show(match_->world(), moment);
        moment.scene = scene_ = 0;
        note();
    }
    moment.step = match_->steps();
    moment.heard = effects_->heard, moment.spoken = effects_->spoken;
    moment.result = match_->world().result;
}

}  // namespace rerun::play

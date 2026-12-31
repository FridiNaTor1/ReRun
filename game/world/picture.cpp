#include "world/picture.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <numeric>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "world/opening.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::Frame, physics::Pose, physics::V3;

// A wheel as it hangs on its springs, or what is fixed to one: the frames of the simulation do not know of it (Car::hanging)
struct Hung {
    const Frame* frame;
    Pose now, before;
    physics::SoftForm form;
    std::vector<V3> bend, bendBefore;  // none if it is stiff
    V3 axle;                           // as the frame sees it
    bool swings;                       // else it is where its frame is
};

Pose from(const Pose& a, const Pose& b) {
    const physics::Q4 back{a.turn.w, -a.turn.x, -a.turn.y, -a.turn.z};
    return {pointBack(a, b.position), multiply(back, b.turn)};
}

// By the way that SoftBody::find goes, with the frame above where it is seen
bool hangs(const Frame& frame, const funcs::Car* car, std::vector<Hung>& all) {
    Hung own{&frame, {}, {}, {}, {}, {}, {0, 1, 0}, false};
    const Frame* parent = frame.parent;
    const bool wheel = car && frame.body->tag == physics::Car::kWheelFrame;
    const auto above = wheel ? all.end() : std::ranges::find(all, parent, &Hung::frame);
    if (!wheel && above == all.end()) return false;
    if (!wheel) own.axle = rotateBack(from(parent->pose, frame.pose).turn, above->axle);
    own.swings = wheel ? car->car.hanging(frame, own.now, own.before) : above->swings;
    if (!own.swings) {
        all.push_back(std::move(own));
        return true;
    }
    const physics::SoftBody* soft = physics::SoftBodies::of(frame);
    const auto place = [&](bool last, const Pose& of, const Pose& on, Pose& out) {
        const Pose* up = wheel ? nullptr : last ? &above->before : &above->now;
        if (up) out = multiply(*up, from(on, of));
        const auto bent = [&](const V3& p) {  // from a place in the frame above
            if (wheel) return last ? softPointBefore(*parent, p) : softPoint(*parent, p);
            const auto& bend = last ? above->bendBefore : above->bend;
            return bend.empty() ? point(*up, p) : evaluate(above->form, bend, p);
        };
        const Pose in = wheel ? from(on, out) : from(on, of);
        if (soft) {
            const std::vector<V3> points = last && soft->stood.size() == soft->points().at.size() ? soft->stood : soft->points().at;
            std::vector<V3> there;
            for (const V3& p : points) there.push_back(bent(point(in, p)));
            (last ? own.bendBefore : own.bend) = soft->shape->coefficients(there);
        } else {
            out.position = bent(in.position);
        }
    };
    place(false, frame.pose, parent->pose, own.now);
    if (soft) own.form = soft->form();
    if (frame.jumped) own.before = own.now, own.bendBefore = own.bend;
    else place(true, frame.before, parent->jumped ? parent->pose : parent->before, own.before);
    all.push_back(std::move(own));
    return true;
}

void add(const Pack& pack, const Pack* holder, uint32_t top, const std::vector<Player>& players, bool onScreen, bool hidden, Picture& out, size_t& written,
         std::vector<Hung>& hung) {
    if (!pack.body) return;
    SeenPack seen;
    seen.number = pack.id, seen.identity = pack.body->still ? 0 : pack.id;
    seen.jumps = pack.jumps;
    seen.pack = &pack.shared->data;
    if (const auto& shape = pack.shared->shape; shape && std::ranges::find(out.made, shape) == out.made.end()) out.made.push_back(shape);
    seen.firstFrame = static_cast<uint32_t>(written);
    seen.frames = static_cast<uint32_t>(pack.frames.size());
    seen.top = holder ? top : static_cast<uint32_t>(out.packs.size());
    seen.holder = holder ? holder->id : 0;
    seen.damage = pack.damage;
    seen.signals = pack.signals;
    seen.life = pack.life;
    seen.onScreen = onScreen;
    seen.hidden = hidden = hidden || pack.hidden;  // 0x129df0, HD 0x1bda08: and what hangs on it
    if (holder && pack.shared->name().starts_with(kTeamFlag)) seen.picture = holder->team;
    seen.cloakedFor = pack.cloakedFor ? pack.cloakedFor->id : 0;
    if (pack.player)
        for (size_t i = 0; i < players.size(); i++)
            if (players[i].car == &pack) seen.player = static_cast<int32_t>(i);
    const funcs::Car* car = pack.kind() == static_cast<uint8_t>(physics::PackKind::Car) ? funcs::carOf(pack) : nullptr;
    for (const auto& frame : pack.body->frames) {
        // A picture can be reused out of order (even across a rewind). Compare the
        // actual poses, never assume this slot belonged to the same pack last time.
        if (written == out.frames.size()) out.frames.emplace_back();
        SeenFrame& f = out.frames[written++];
        const physics::Pose& before = frame->jumped ? frame->pose : frame->before;
        if (frame->still && !frame->parent && !frame->soft && !f.bend &&
            !f.axle && !std::memcmp(&frame->pose, &f.place, sizeof f.place) && !std::memcmp(&before, &f.before, sizeof before)) continue;
        f = {frame->pose, before};
        if (physics::SoftBody* soft = physics::SoftBodies::of(*frame)) {
            const std::vector<physics::V3>& now = soft->coefficients();
            SeenBend& bend = out.addBend();
            // Ground stays out of Simulation::beginStep's rigid list and keeps its
            // initial jump flag. Its soft body still saves the shape at every step.
            const bool jumped = frame->jumped && !pack.body->still;
            bend.form = soft->form(), bend.now = now, bend.before = jumped || soft->before.empty() ? now : soft->before;
            f.bend = static_cast<uint32_t>(out.bends.size());
        } else if (const std::optional<physics::StiffPlace> place = physics::placeOnBent(*frame)) {  // 0x1a5dd0, as the original draws it
            f.place = place->now, f.before = place->before;
        }
        if ((car || !hung.empty()) && hangs(*frame, car, hung)) {
            const Hung& seenAt = hung.back();
            for (uint8_t i = 0; i < 3; i++)
                if (std::abs(seenAt.axle[i]) > 0.99) f.axle = static_cast<uint8_t>(i + 1);
            if (seenAt.swings) {
                f.place = seenAt.now, f.before = seenAt.before;
                if (f.bend) out.bends[f.bend - 1].now = seenAt.bend, out.bends[f.bend - 1].before = seenAt.bendBefore;
            }
        }
        if (frame->jumped) f.before = f.place;
    }
    out.packs.push_back(seen);
    for (const Ref<Func>& func : pack.funcs)
        if (func->running) func->show(out);
    for (const Ref<Pack>& child : pack.children) add(*child, &pack, seen.top, players, onScreen, hidden, out, written, hung);
    if (car) hung.clear();
}

}  // namespace

void World::see(Picture& out) const {
    out.step = stepCount_, out.ticks = ticks_;
    out.signals = signals_;
    lightsOnTheBeat(out.signals);  // the later discs' things name these two under any rules
    out.surroundings.reset();
    if (flash) out.surroundings = {flash->z.value(), flash->y.value(), flash->x.value()};
    out.packs.clear();
    out.made.clear();
    out.textures.clear();
    size_t written = 0;
    std::move(out.bends.begin(), out.bends.end(), std::back_inserter(out.spareBends));
    out.bends.clear();
    out.cameras.clear();
    out.cars.clear();
    out.playerCars.clear();
    out.weapons.clear();
    out.ranking.clear();
    out.flags.clear();
    out.coins.clear(), out.left.reset(), out.last.reset();
    out.rain.clear();
    out.fog.clear();
    out.pointers.clear();
    out.speedLines.clear();
    out.rings.clear();
    out.stunts.clear();
    out.flashes.clear();
    out.beams.clear();
    out.bolts.clear();
    out.suctions.clear();
    out.whirls.clear();
    out.saws.clear();
    out.ghosts.clear();
    out.burns.clear();
    out.rods.clear();
    out.fumes.clear();
    out.sprites.clear();
    out.balls.clear();
    out.glows.clear();
    out.facing.clear();
    out.decided = false;
    out.beat = beat.count();
    out.beatStrength = beat.playing() || setup.rules.overdrive() ? beat.strength() : 0;
    out.music.name = beat.piece();
    out.music.since = beat.since();
    out.music.loudness = beat.loudness();
    out.opening = {};
    out.wrecks.clear();
    for (const Wreck& wreck : wrecks)
        if (wreck.until >= time_) out.wrecks.push_back({wreck.car, wreck.face, wreck.weapon, wreck.points, wreck.until - 3.0f, wreck.hint});
    out.end.reset();
    if (opening) {
        const auto& words = opening->words;
        out.opening = {true, words.until > time_, words.driver ? &words.driver->shared->data : nullptr, opening->touring(), 0, words.since, false, {}, {}, words.preview};
        for (size_t i = 0; i < cameras.size() && opening->shared(); ++i) {
            const Pack* car = opening->visited(i);
            out.opening.each = true;
            out.opening.drivers.push_back(car ? &car->shared->data : nullptr);
            if (setup.teams()) out.opening.teams.push_back(car ? car->team : uint8_t{0});
        }
    }
    if (const auto* line = notes.find<Opening::Countdown>()) {
        out.opening.countdown = line->item;
        out.opening.since = line->since;
    }
    for (const Pack* car : carsNearby()) {
        SeenCar seen;
        seen.identity = car->id, seen.pack = &car->shared->data;
        seen.place = car->root().place().position;
        seen.active = car->active, seen.damage = car->damage;
        if (setup.rules.overdrive()) {
            seen.life = car->life;
            const auto& box = funcs::boxOf(car->root());
            seen.roof = static_cast<float>(box.centre.z + box.half.z);
            seen.recentlyHit = car->lastDamage && time_ < car->lastDamage->playerHit + 3.0f;
            if (seen.recentlyHit) seen.sinceHit = time_ - car->lastDamage->playerHit;
            if (const auto* driver = funcs::carOf(*car)) seen.turbos = driver->turbos();
        }
        if (car->lastDamage && car->lastDamage->by) seen.damagedBy = car->lastDamage->by->id;
        out.cars.push_back(seen);
    }
    if (setup.mode != pita::GameMode::Flags || setup.rules.overdrive()) {
        std::vector<size_t> order(matchCars.size());
        std::iota(order.begin(), order.end(), size_t{0});
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return result.standings[a].place < result.standings[b].place; });
        for (const size_t i : order)
            if (const match::Standing& s = result.standings[i]; !matchCars[i]->withdrawn) out.ranking.push_back({matchCars[i]->id, s.score, s.gates, s.team, s.racer});
    }
    out.decided = result.winner.has_value();
    if (const auto left = clock.left()) out.left = static_cast<int>(*left);
    if (clock.sudden()) {
        out.last.emplace(SeenLast{clock.since(), clock.stillIn(*this), {}});
        for (const Player& player : players)
            for (size_t i = 0; i < matchCars.size(); i++)
                if (matchCars[i] == player.car) out.last->out.push_back(clock.isOut(i));
    }
    for (const Player& player : players) out.playerCars.push_back(player.car->id);
    std::vector<Hung> hung;
    for (const Ref<Pack>& pack : active) add(*pack, nullptr, 0, players, false, false, out, written, hung);
    for (const Ref<Pack>& pack : activeScreens) add(*pack, nullptr, 0, players, true, false, out, written, hung);
    if (setup.teams() && setup.teamCount == 2)  // these have the original's flags
        for (SeenPack& seen : out.packs)
            if (seen.holder && seen.pack->name.starts_with(kTeamFlag)) seen.picture = 0;
    out.frames.resize(written);
    for (const Ref<Func>& func : early) func->showEarly(out);
    bursts.show(*this, out);
    for (const Ref<Camera>& camera : cameras)
        out.cameras.push_back({camera->place, camera->before, camera->jumps, camera->lookAt, camera->watched ? camera->watched->root().speed().linear : camera->speed,
                               camera->watched ? camera->watched->id : 0});
}

SeenBend& Picture::addBend() {
    if (spareBends.empty()) return bends.emplace_back();
    bends.push_back(std::move(spareBends.back()));
    spareBends.pop_back();
    return bends.back();
}

void Picture::stand() {
    pulseStrength[1] = pulseStrength[0];
    for (SeenFrame& frame : frames) frame.before = frame.place;
    for (SeenBend& bend : bends) bend.before = bend.now;
    for (SeenCamera& camera : cameras) camera.before = camera.place;
    for (SeenSkid& skid : skids) skid.before = skid.now;
    for (SeenRod& rod : rods) rod.before = rod.now;
    for (SeenSprite& sprite : sprites)
        for (SeenSprite::Particle& particle : sprite.particles) particle.before = particle.now;
}

}  // namespace rerun::world

// What damage does to a pack, and how it comes back (breakage.cpp in the original, 0x17a900 to 0x17c600).
#include <algorithm>
#include <array>

#include "physics/soft_body.h"
#include "physics/swing.h"
#include "physics/constraints.h"
#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/panels.h"
#include "funcs/marks.h"
#include "funcs/match_parts.h"
#include "funcs/wound.h"
#include "funcs/weapon.h"
#include "pita/parts.h"
#include "physics/joints.h"
#include "funcs/moves.h"
#include "world/match_body.h"
#include "world/state_hash.h"
#include "world/world.h"

namespace rerun::world {

// 0x17bdb0
void Pack::setDamage(int state, Pack* damager, Object* weapon, int points) {
    // HD 0x21c840, 0x299110. Shed the weight before the next impulse in this step.
    if (state == 5 && world.setup.rules.overdrive() && !isRoot()) return detach(true);
    if (world.onDamage) world.onDamage(*this, state, damager, weapon, points);
    const Ref<Pack> keep = this, keepDamager = damager;
    const Ref<Object> keepWeapon = weapon;
    const Ref<Pack> top = rootPack();
    const bool later = world.setup.rules.overdrive();
    if (later) {
        if (kind() == 6) struck();
        if (state == 2 && funcs::shielded(*this)) state = 1;  // PS2 0x164150: who has a shield loses nothing by it
    }
    if (state == 0) {
        if (top != this || lives == 0) return;
        if (--lives) return;
        doubleDamage = false;
    } else {
        // PS2 0x164adc. Type 3 in the later game is the freeze, held here by damage state 4.
        if (later && state == 4 && marked<IsFrozen>(notes)) doubleDamage = true;
        if (kind() == 6 && (damager || weapon)) {
            if (!lastDamage) lastDamage.emplace();
            if (damager) lastDamage->by = damager;
            lastDamage->weapon = weapon;
            lastDamage->when = world.time();
            if (later && damager && damager->player) lastDamage->playerHit = world.time();
        }
        const bool scores = later ? world.setup.mode == pita::GameMode::Smacks && (damager || state == 5) && !world.inhibitDamage && !funcs::shielded(*this)
                                  : lastDamage && world.time() < static_cast<double>(lastDamage->when) + 32.0;
        if (points && kind() == 6 && lastDamage && lastDamage->by && scores) {
            const Ref<Pack> by = lastDamage->by;
            const int credited = later ? funcs::creditedPoints(*by, points) : points;
            // PS2 0x164900: stunt before slide. Only a player's points can change here solely from doubling.
            if (by->player && credited != points) {
                std::erase_if(world.wrecks, [&](const World::Wreck& w) { return w.until < world.time(); });
                const uint16_t hint = funcs::carOf(*by)->inStunt() ? 402 : 403;
                world.wrecks.push_back({by->id, nullptr, nullptr, world.time() + 3.0f, 0, hint});
            }
            if (later) world.tellWeaponPoints(*this, credited);
            world.setSignal(13, static_cast<float>(credited));
            world.raise({38, by.get(), &root(), {root().place(), root().speed(), nullptr, nullptr}, 0});
        }
        if (!later && points > 0 && state != 5 && top == this && kind() == 6 && world.setup.coins()) coinHit(*this, points);
        if (top != this) {
            if (state == 5) detachLater(true);
            return;
        }
        // Later a whole number without a limit (PS2 0x164adc, HD 0x21c840): what rolls over a car in many steps holds it until the last is over
        lives = later ? lives + 1 : std::min(lives + 1, 7);
        if (state <= damage) return;
    }

    std::vector<Pack*> all;
    allPacks(all);
    const std::vector<Ref<Pack>> packs(all.begin(), all.end());
    const Ref<Damage> message = new Damage(world);
    message->newState = state;
    message->victim = this;
    message->damager = damager;
    const Delivery delivery{root().place(), root().speed(), nullptr, nullptr};
    const int32_t count = lives;
    for (const Ref<Pack>& pack : packs) {
        pack->lives = count;
        if (pack->damage == state) continue;
        // With state 4 its bent shape stays as it is, and springs back after it. The original goes through all frames of the pack here,
        // but does it to the root each time
        if (physics::SoftBody* soft = physics::SoftBodies::of(pack->body->root()); soft && (pack->damage == 4 || state == 4)) {
            const bool springs = pack->damage == 4;
            soft->keeps = !springs;
            if (soft->moving() != springs) soft->setMoving(springs);
        }
        pack->damage = static_cast<uint8_t>(state);
        pack->body->gone = state == 5;
        const std::vector<Ref<Func>> funcs_ = pack->funcs;
        for (const Ref<Func>& func : funcs_) func->receive(*message, delivery);
        // Functions of other packs that listen to this one's contacts
        const std::vector<Weak<Func>> listeners = pack->contacts;
        for (const Weak<Func>& listener : listeners) {
            if (!listener || !listener->acts() || listener->pack() == pack.get()) continue;
            const Ref<Func> func = listener.get();
            func->receive(*message, delivery);
        }
    }
    if (later && damage == 5 && state != 5) return;  // a crystal that only got a scratch: gone meanwhile, with all that belongs to it
    if (state == 4) stopJoints();
    if (damage == 1) world.shakePad(this, 0.0625f, 0.375f, 0.25f, 4);
    if (damage == 3 || damage == 5) {
        if (damage == 5) throwOff(true, true);
        world.shakePad(this, 0.75f, 1.0f, 0.5f, 4);
        if (kind() == 6) world.tellWreck(*this);
    }
    if (damage == 5) leaveAndComeBack();
    tellChildren();
    world.space->tell(*body);
}

// PS2 0x164150: every word about its state, a repair or its end too, goes on with who has hit it last. After 16 s without any that is forgotten
void Pack::struck() {
    if (!lastDamage || static_cast<double>(lastDamage->when) + 16.0 < world.time()) lastDamage.emplace();
    lastDamage->when = world.time();
}

// Of what has hit it last
static const pita::Object* pictureOfWeapon(const Pack& car) {
    const auto* weapon = dynamic_cast<const funcs::Weapon*>(car.lastDamage->weapon.get());
    const auto* picture = weapon ? as<Resource>(weapon->common().picture.get()) : nullptr;
    return picture ? &picture->data : nullptr;
}

// Those who sit here learn who wrecked them. Who plays alone is told of the computers' cars that he or nobody
// has wrecked as well, but no camera follows those.
// `recordKills`, the program's own statistics for its makers, is off and not here
void World::tellWreck(const Pack& car) {
    std::erase_if(wrecks, [&](const Wreck& w) { return w.until < time_; });
    if (!car.lastDamage || static_cast<double>(car.lastDamage->when) + 32.0 <= time_) return;
    const Pack* by = car.lastDamage->by.get();
    const bool told = std::any_of(players.begin(), players.end(), [&](const Player& p) { return p.car == &car || (players.size() == 1 && (!by || p.car == by)); });
    if (!told) return;
    Wreck wreck{car.id, nullptr, nullptr, static_cast<float>(static_cast<double>(time_) + 3.0)};
    if (by && by != &car) wreck.face = pita::headOf(by->shared->data);
    wreck.weapon = pictureOfWeapon(car);
    if (wreck.face || wreck.weapon) wrecks.push_back(wreck);
}
void World::tellWeaponPoints(const Pack& victim, int points) {
    const pita::Object* weapon = pictureOfWeapon(victim);
    const std::string_view picture = weapon ? std::string_view(pita::pictureOf(*weapon)) : "";
    auto it = std::ranges::find(weaponPoints, picture, &WeaponPoints::picture);
    if (it == weaponPoints.end()) it = weaponPoints.insert(it, {std::string(picture), 0});
    it->points += points;
}
void World::tellPoints(const Pack& car, int points) {
    std::erase_if(wrecks, [&](const Wreck& w) { return w.until < time_; });
    if (car.player) wrecks.push_back({car.id, nullptr, nullptr, static_cast<float>(static_cast<double>(time_) + 3.0), points});
}

void Pack::shock(float seconds, Pack* damager, Object* weapon, int points) {
    setDamage(1, damager, weapon, points);
    // 0x17c4b0
    world.after(seconds, {[](World&, Object* object, int) {
        auto* pack = static_cast<Pack*>(object);
        if (pack->active) pack->setDamage(0);
    }, this, 0});
}

// Every joint shall stand still at the end of this step
void Pack::stopJoints() {
    for (const Ref<Frame>& frame : frames) {
        if (!frame->body || !frame->body->parent) continue;
        physics::Joint& joint = *frame->body->joint;
        const int ways = joint.ways();
        if (ways <= 0 || ways > 6) continue;
        std::array<physics::f32, 6> push;
        for (int i = 0; i < ways; i++) push[static_cast<size_t>(i)] = -(static_cast<double>(World::kStepsPerSecond) * joint.speeds()[i]);
        joint.push(push.data(), 9);
    }
    for (const Ref<Pack>& child : children) child->stopJoints();
}

void Pack::hurt(Frame& hit, float amount, Pack* damager, Object* weapon, const physics::V3& point, const physics::V3& normal, int points) {
    if (damage == 5) return;
    const Ref<Pack> keep = this, keepDamager = damager;
    const Ref<Object> keepWeapon = weapon;
    world.setSignal(13, amount);
    bool ends = false;
    float shaking = 0;
    if (life > 0) {
        const double left = static_cast<double>(life) - amount;
        life = static_cast<float>(left);
        if (left <= 0) {
            life = 0;
            shaking = static_cast<float>(static_cast<double>(0.00024414062f) - left);
            ends = true;
        }
    }
    shaking = std::min(shaking * 3.0f, 1.0f);
    world.shakePad(this, shaking, shaking * 0.25f, 0.25f, 4);
    const bool seen = world.onAScreen(*this);
    if (seen) {
        const World::Speaking speaking(world, this);
        world.raise({4, damager, &hit, {{point, physics::bringZ(normal)}, {}, nullptr, nullptr}, 0});
    }
    if (!ends) {
        if (kind() == 6) rerun::funcs::panels(*this, point);
        return shock(0.5f, damager, weapon, points);
    }
    if (shared->brittle > 1 && seen) {
        const physics::V3& at = hit.place().position;
        const physics::V3 middle{(static_cast<double>(at.x) + point.x) * 0.5, physics::f32(static_cast<double>(at.y) + point.y) * 0.5,
                                 physics::f32(static_cast<double>(at.z) + point.z) * 0.5};
        world.raise({14, damager, &hit, {{middle, physics::bringZ(normal)}, hit.speed(), nullptr, nullptr}, 0});
        if (damager && damager->driven) damager->notes.get<DriverCues>().bits |= DriverCues::kBrokeSomething;
    }
    setDamage(5, damager, weapon, points);
}

// 0x1a7c70: what a hard contact does to one of the two. Gives back what it was worth
static float hardContact(World& world, Frame& frame, Pack* other, uint8_t material, uint8_t otherMaterial, float force, const physics::V3& point,
                         const physics::V3& normal, bool lighter) {
    const Ref<Pack> pack = frame.pack.get();
    const bool brittle = pack->shared->brittle != 0;
    // PS2 0x16c790 and 0x16f560. The later game scales both sides equally, then applies each pack's vulnerability.
    const bool later = world.setup.rules.overdrive();
    const auto ratio = world.materials.list.at(material).ratio;
    constexpr float kScale = 1.0f / 12288.0f;  // Xbox 0x2c0060
    const float worth = later ? ratio.value() * force / 32768.0f : static_cast<float>((brittle ? 2.0 : 1.0) * ratio * kScale * force);
    if (worth <= 0.25f) return 0;
    const World::Speaking speaking(world, pack.get());
    world.setSignal(13, worth);
    world.setSignal(14, otherMaterial);
    world.setSignal(23, material);
    const Delivery delivery{{point, physics::bringZ(normal)}, {}, nullptr, nullptr};
    if (lighter) world.raise({37, other, &frame, delivery, 0});
    if (world.onAScreen(*pack)) world.raise({0, other, &frame, delivery, 0});
    if (later) {
        if (world.inhibitDamage) return 0;
        if (!pack->shared->damageScale) return worth;
        // 0x16e8d0 sets the keep-alive byte for a driven pack. Contact with kind 1 cannot take its life.
        if (pack->driven && other && other->kind() == 1) return 0;
        const float amount = pack->driven ? worth * 0.0625f : worth;
        if (pack->active && world.onAScreen(*pack)) {
            world.setSignal(13, amount);
            world.raise({4, other, &frame, delivery, 0});
        }
        funcs::contactWound(*pack, {amount, 0, other, nullptr, pack->driven}, delivery.place);
        return amount;
    }
    if (brittle) {
        pack->hurt(frame, worth, other, nullptr, point, normal);
    } else if (pack->driven) {
        world.shakePad(pack.get(), 0.4f, 0.4f, 0.5f, 4);
        pack->shock(0.5f);
    }
    return worth;
}

// 0x1b7c10
void World::impact(const physics::Contact& contact, float impulse) {
    if (!(impulse > 0)) return;
    const Ref<Frame> one = contact.frame->owner, two = contact.other->owner;
    const Ref<Pack> onePack = one->pack.get(), twoPack = two->pack.get();
    const auto& kinds = materials.list;
    // Things that cannot be moved are heavier than all others
    const auto weight = [](const physics::Frame& f) { return physics::isFixed(f) * 1048576.0 + physics::wholeBody(f).bundledMass; };
    const physics::f32 mine = weight(*contact.frame);
    const bool lighter = !(weight(*contact.other) < mine);
    const auto oneForce = static_cast<float>(static_cast<double>(impulse) * kinds.at(contact.otherMaterial).damage);
    const auto twoForce = static_cast<float>(static_cast<double>(impulse) * kinds.at(contact.material).damage);
    const physics::V3 point = contact.middle, normal = contact.normal, back = -normal;
    const float first = hardContact(*this, *one, twoPack.get(), contact.material, contact.otherMaterial, oneForce, point, normal, lighter);
    const float second = hardContact(*this, *two, onePack.get(), contact.otherMaterial, contact.material, twoForce, point, back, !lighter);
    if (!setup.rules.overdrive() && first + second > 0) {
        // The pad shakes on the side where the car was hit
        const auto shake = [&](const Pack& pack, double side) {
            shakePad(&pack, static_cast<float>((side + 1.0) * 0.375), static_cast<float>((1.0 - side) * 0.375), 0.125f, 2);
        };
        const auto along = [&](const Pack& pack) {
            const physics::V3 left = physics::axisY(pack.root().place().turn);
            return static_cast<double>(left.z) * normal.z + static_cast<double>(left.y) * normal.y + static_cast<double>(normal.x) * left.x;
        };
        if (onePack->player) shake(*onePack, along(*onePack));
        if (twoPack->player) shake(*twoPack, -along(*twoPack));
    }
    // The messages of the two shapes, both with the speed of the first one's surface there
    physics::Motion speed = one->speed();
    speed.linear += cross(speed.angular, point - one->place().position);
    const auto tell = [&](const Ref<Frame>& from, const Ref<Pack>& pack, const pita::Object* shape, const Ref<Frame>& to, const physics::V3& way) {
        if (!pack->shared) return;
        const auto list = pack->shared->whenHit.find(shape);
        if (list == pack->shared->whenHit.end()) return;
        const Delivery delivery{{point, physics::bringZ(way)}, speed, nullptr, nullptr};
        send(list->second, from.get(), to.get(), &delivery);
    };
    tell(one, onePack, contact.shape, two, normal);
    tell(two, twoPack, contact.otherShape, one, back);
}

// From the leaves up
int Pack::throwOff(bool loose, bool destroyed) {
    const std::vector<Ref<Pack>> hanging = children;
    int count = 0;
    for (const Ref<Pack>& child : hanging) {
        count += child->throwOff(loose, destroyed);
        const uint8_t hold = child->shared->hold;
        if ((loose && hold == 0) || (destroyed && (hold == 3 || hold == 5 || (child->comesBack() && !rootPack()->comesBack())))) {
            child->detachLater(true);
            count++;
        }
    }
    return count;
}

// 0x17bc60
void Pack::leaveAndComeBack() {
    body->contactClass = 0;  // at once: what dies on a touch touches nothing else in this step
    if (!active) return;
    // 0x17ab50
    const Delivery rests{root().place(), {}, nullptr, nullptr};  // no frame and no speed: what a wreck leaves does not go on with it
    world.ending++;  // PS2 0x167130
    if (!whenDestroyed.empty()) world.send(whenDestroyed, this, nullptr, &rests);
    if (!shared->whenDestroyed.empty()) world.send(shared->whenDestroyed, this, nullptr, &rests);
    world.ending--;
    if (kind() == 6) world.leaveStart(*this);
    if (comesBack()) {
        double delay = returnDelay.value_or(0.0f);
        if (delay == 0) delay = shared->comesBackAfter;
        if (delay == 0) {
            delay = 3.0;
        } else if (delay > 4.0) {
            delay = (static_cast<double>(world.random.next()) * 1.5259255e-05f + 0.75) * delay;
        }
        if (!world.clock.falls(*this, static_cast<float>(delay))) world.after(static_cast<float>(delay), {returnAfter, this, 0});
    } else {
        life = 0;
        forgetNotes();
    }
    deactivate();
}

physics::Pose Pack::placeToComeBack(bool again) {
    if (returnPlace) {
        if (returnPlace->in && returnPlace->in->body && returnPlace->in->body->active)
            return multiply(returnPlace->in->place(), returnPlace->place);
        return returnPlace->place;
    }
    const auto marker = world.chooseStart(again ? this : nullptr).place;
    if (world.setup.rules.overdrive()) {  // PAL 0x1d4b00
        if (const auto ground = world.groundBelow(marker, this)) return *ground;
    }
    return marker;
}

void Pack::returnAfter(World&, Object* pack, int) { static_cast<Pack*>(pack)->comeBack(); }

void Pack::restore(const physics::Pose& place) {
    if (active || !isRoot()) return;
    // A local catch or wreck removed the contacts and scheduled a return. That
    // timer must not bring it back again after a later one of the host's.
    world.forget(this, returnAfter);
    const auto home = returnPlace;
    makeWhole();
    setPlace(place);
    activateNow();
    returnPlace = home;
}

void Pack::follow(bool there, const physics::Pose& place) {
    if (withdrawn || !isRoot()) return;
    const bool before = std::exchange(away, !there);
    if (there) restore(place);
    else if (!before) setDamage(5);  // 0x17bdb0, with nobody to thank for it: the points come from the host
    else deactivateNow();  // its own clock was ahead
}

void Pack::comeBack() {
    if (withdrawn || active) return;
    if (shared->needsGround && returnPlace && !returnPlace->in) {
        setPlace(returnPlace->place);
        const physics::V3& at = root().place().position;
        const physics::Ray down{at, {0, 0, -1}, static_cast<double>(at.z) + 1.0 - body->extent.low[2]};
        physics::RayHit ground;
        if (!world.space->ray(down, ground)) return world.after(6.0f, {returnAfter, this, 0});
    }
    bring();
}

namespace {
// A car and the pack that brings it
struct Arrival final : Object {
    using Object::Object;
    Ref<Pack> car, carrier;
    void drop() override { car = {}, carrier = {}; }

    // 0x17ac20: in every step the car's camera stands behind its place and above, and looks at the carrier
    static void watch(World& world, Object* object, int) {
        const auto& a = static_cast<const Arrival&>(*object);
        Camera* camera = world.cameraOf(a.car.get());
        if (!camera || a.car->active) {
            world.endEachStep(object);
            return;
        }
        const physics::Pose& place = a.car->body->place;
        const physics::V3 up = physics::axisZ(place.turn), ahead = physics::axisX(place.turn);
        const physics::V3 above{up.x * 8.0 + place.position.x, up.y * 8.0 + place.position.y, up.z * 8.0 + place.position.z};
        const physics::V3 behind{above.x - ahead.x * 12.0, above.y - ahead.y * 12.0, above.z - physics::f32(ahead.z * 12.0)};
        camera->goTo(behind, &a.carrier->root().place().position, true, world.setup.rules.overdrive() ? 4 : 3);  // PS2 0x165ed0
    }
};
}  // namespace

void Pack::bring() {
    if (!comesBack()) return void(appear(nullptr));
    physics::Pose place = placeToComeBack(true);
    if (kind() == 6)
        if (const auto ground = world.groundBelow(place, this)) place.position = {ground->position.x, ground->position.y, ground->position.z + 0.125};
    setPlace(place);
    const auto* car = static_cast<const funcs::Car*>(find("rtf_car"));
    const Ref<Pack> carrier = car && !car->carrier().empty() ? world.makeBatch(car->carrier()) : Ref<Pack>();
    if (!carrier) return void(appear(nullptr));
    // High enough to touch the ground when the car stands there (PS2 0x1669d0): 35.25 with the Xbox's gravity, 51 with the later one
    place.position.z = place.position.z + (24.0 - world.gravity().z * 0.5 * 2.25);
    carrier->setPlace(place);
    carrier->setSpeed({{0, 0, -16}, {}});
    carrier->activate();
    const Ref<Arrival> arrival = new Arrival(world);
    arrival->car = this;
    arrival->carrier = carrier;
    if (world.cameraOf(this)) world.eachStep({Arrival::watch, arrival, 0});
    world.after(1.5f, {[](World& w, Object* object, int) {
        const Ref<Arrival> a = static_cast<Arrival*>(object);
        // When the car does not come after all, its camera goes on looking at the carrier
        if (a->car->appear(a->carrier.get()) && w.cameraOf(a->car.get())) w.endEachStep(object);
    }, arrival, 0});
}

// 0x193500
std::optional<physics::Pose> World::groundBelow(const physics::Pose& place, const Pack* pack) const {
    if (setup.rules.overdrive()) {  // HD 0x2bbaf0, PAL 0x1b3190
        physics::Ray ray{place.position + physics::V3(0, 0, 2), {0, 0, -1}, 8};
        ray.onlyFixed = ray.later = true;
        ray.thick = 1;
        ray.meets = {false, false, false, true};
        physics::RayHit hit;
        if (!space->ray(ray, hit)) return {};
        physics::Pose at = place;
        const auto above = pack ? overdriveClearance(*pack->body->body, funcs::boxOf(pack->root())) : physics::f32(1);
        at.position.z = hit.surface.z + above;
        if (hit.onFace) {
            physics::swingUp(at.turn, hit.normal);
        }
        return at;
    }
    const physics::V3 down = -up_;
    physics::Ray ray{place.position - down, down, 6.0};
    ray.onlyFixed = true;
    ray.meets = {false, false, false, true};
    physics::RayHit hit;
    if (!space->ray(ray, hit)) return {};
    double above = 1.0;
    if (pack) {
        const pita::Pack& data = pack->shared->data;
        const physics::Box box = physics::pictureBox(data, data.frames.front());
        above = 0.25 - (static_cast<double>(box.centre.z) - box.half.z);
    }
    return physics::Pose{{hit.point.x, hit.point.y, above + hit.point.z}, physics::bringZThenX(hit.normal, physics::axisX(place.turn))};
}

// 0x17b580
bool Pack::appear(Pack* carrier) {
    if (withdrawn || (carrier && active)) {  // or the host's car was faster
        if (carrier) carrier->deactivate();
        return true;  // stop watching this arrival
    }
    const std::optional<ReturnPlace> note = returnPlace;
    physics::Pose place = body->place;
    if (note) {
        if (note->in && !(note->in->body && note->in->body->active)) {
            life = 0;
            forgetNotes();
            return false;
        }
        place = note->in ? multiply(note->in->place(), note->place) : note->place;
    }
    makeWhole();
    returnPlace = note;
    if (!carrier) {
        // It jumps up from the ground, half as wide and flat
        physics::SoftBody& soft = world.space->softBodies().force(*root().body);
        if (soft.priority <= 2) {
            soft.priority = 2;
            soft.setSpring(8.0, 0.0);
        }
        soft.scale({0.5, 0.5, 0.0625}, {0, 0, static_cast<double>(soft.shape->centre.z) - soft.shape->half.z});
    } else if (carrier->active) {
        carrier->setPlace(place);
        carrier->setDamage(5);
    }
    if (note && note->in) {
        attachLater(*note->in, note->place);
        return true;
    }
    setPlace(place);
    setSpeed({});
    activate();
    return true;
}

// 0x17b400
void Pack::makeWhole() {
    throwOff(true, true);
    std::vector<Pack*> all;
    allPacks(all);
    for (Pack* pack : all) {  // 0x180320
        pack->lives = 0;
        pack->damage = 0;
        world.space->renew(*pack->body);
        pack->driven = pack->shared->toyed, pack->hidden = pack->shared->hidden;
        pack->life = 1;
        pack->doubleDamage = false;
        pack->forgetNotes();
        for (const Ref<Frame>& frame : pack->frames) {
            world.space->restore(*frame->body);
            physics::Frame& bone = *frame->body;
            world.space->softBodies().release(bone);
            // Whatever held it meanwhile lets go: a chipper or a hole that swallowed it, a wreck that lies stiff
            while (!bone.under.empty()) world.space->swapBack(bone);
            const physics::JointKind kind = physics::jointOf(bone).kind();
            if (bone.parent && (kind == physics::JointKind::Free || kind == physics::JointKind::FreePoint)) world.space->swapJoint(bone, physics::JointKind::Rigid);
        }
    }
}

// 0x17dd00
void Pack::forgetNotes() {
    lastDamage.reset();
    returnPlace.reset();
    returnDelay.reset();
    notes.clear();
}

// 0x17e5e0: with a single player what is worn out stays as long as it is on the screen, asked every 2 seconds
void Pack::fade(int asked) {
    if (!active) return;
    if (world.setup.rules.overdrive()) return world.leaveLying(*this);  // PS2 0x255140, 0x2976f0
    const bool seen = world.onAScreen(*this);
    const auto again = [&] {
        world.after(2.0f, {[](World&, Object* pack, int n) { static_cast<Pack*>(pack)->fade(n); }, this, asked + 1});
    };
    if (world.players.size() < 2 && asked < 5 && seen) return again();
    const auto motion = physics::jointOf(body->root()).kind();
    if (asked < 7 && seen && (motion == physics::JointKind::Free || motion == physics::JointKind::FreePoint)) {  // free to move: it sinks into the ground (0x17dd30)
        world.space->wake(*body);
        standAside(true);
        return again();
    }
    setDamage(5);
}

void Pack::burst() {
    const Ref<Pack> keep = this;
    const physics::V3 at = root().place().position;
    if (shared->brittle > 1 && world.onAScreen(at, std::min(shared->seenWithin, 128.0f)))  // PS2 0x16f420
        world.raise({14, this, &root(), {{at, {}}, root().speed(), nullptr, nullptr}, 0});
    setDamage(5);
}

}  // namespace rerun::world

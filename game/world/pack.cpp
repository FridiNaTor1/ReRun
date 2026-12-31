// Packs: coming and going, what hangs on them, what they hear.
#include "world/pack.h"

#include <algorithm>
#include <bit>

#include "physics/soft_body.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

template <typename T>
void takeOut(std::vector<Ref<T>>& list, const T* item) {
    if (const auto it = std::find(list.begin(), list.end(), item); it != list.end()) list.erase(it);
}

}  // namespace

void SharedPack::load(Fields& f) {
    seenWithin = f.number(0x14);
    strength = f.number(0x20);
    worth = f.number(0x24);
    lifeRate = f.number(0x28);
    berth = f.number(0x2c);
    middle = f.vector(0x30);
    if (data.layout != pita::Layout::Xbox) {
        team = f.byte(0x3c);
        damageScale = f.byte(0x4a);
    }
    kind = f.byte(0x3d);
    toyed = f.byte(0x3e) & 1;
    hazard = f.byte(0x3e) >> 3 & 3;
    hidden = f.byte(0x3e) & 0x80;
    for (uint16_t i = 0; i < places.size(); i++) places[i] = f.byte(static_cast<uint16_t>(0x40 + i));
    hold = f.byte(0x44);
    const uint8_t how = f.byte(0x46);
    maySleep = how & 1;
    startsAsleep = how & 0x10;
    cuttable = how & 4;
    needsGround = how & 0x20;
    brittle = f.byte(0x48);
    // PS2 0x17c0e0, command 3. The serialized scale defaults to 32 even on unbreakable objects.
    if (world.setup.rules.overdrive() && kind != 6 && !brittle) damageScale = 0;
    comesBackAfter = f.byte(0x49);
    importance = f.byte(0x4b);
    whenDestroyed = f.messages(0x60);
    whenSpawned = f.messages(0x64);
}

void SharedPack::drop() {
    whenSpawned.clear();
    whenDestroyed.clear();
    whenHit.clear();
    funcs.clear();
    frames.clear();
    objects.clear();
}

void Level::drop() {
    packs.clear();
    atStart.clear();
    atIntro.clear();
    for (auto& list : without) list.clear();
    for (auto& list : silent) list.clear();
}

void Frame::leaveBody() {
    if (!body) return;
    lastPlace_ = body->pose;
    lastSpeed_ = body->speed;
    body = nullptr;
}

void Frame::state(StateHash& h) const {
    if (!body) return;
    h.add(body->pose);
    h.add(body->speed);
    h.add(body->active);
    h.add(body->still);
    if (const physics::SoftBody* soft = physics::SoftBodies::of(*body)) soft->state(h);
}

void Pack::drop() {
    children.clear();
    contacts.clear();
    cloakedFor = {};  // the car watches itself until its cloak expires
    whenDestroyed.clear();
    for (const Ref<Func>& func : funcs)
        for (auto& list : world.stepLists) {
            if (world.setup.rules.overdrive()) std::replace(list.begin(), list.end(), func, Ref<Func>());  // its place counts until the list's next turn
            else takeOut(list, func.get());
        }
    funcs.clear();
    for (const Ref<Frame>& frame : frames) frame->leaveBody();
    frames.clear();
    lastDamage.reset();
    returnPlace.reset();
    notes.clear();  // they hold other packs, and those this one
    if (body) {
        if (body->isRoot()) world.space->remove(*body);
        body.reset();
    }
    shared = {};
}

void Pack::state(StateHash& h) const {
    h.add(active);
    h.add(shallBeActive);
    h.add(spawnedSent);
    h.add(damage);
    h.add(static_cast<uint8_t>(lives));
    h.add(player);
    if (world.setup.rules.overdrive()) h.add(team), h.add(doubleDamage);
    if (withdrawn) h.add(withdrawn);
    if (away) h.add(away);
    if (returns) h.add(returns);
    h.add(driven);
    h.add(hidden);
    h.add(number);
    h.add(life);
    for (const float s : signals) h.add(s);
    if (body) {
        h.add(body->place);
        h.add(static_cast<uint8_t>(body->rest));
        h.add(body->contactClass);
        h.add(body->still);
    }
    h.add(contacts);
    h.add(children);
    h.add(returnPlace.has_value());
    if (returnPlace) h.add(returnPlace->place), h.add(returnPlace->in);
    h.add(lastDamage.has_value());
    if (lastDamage) h.add(lastDamage->by), h.add(lastDamage->weapon), h.add(lastDamage->when);
    if (lastDamage && lastDamage->playerHit >= 0) h.add(lastDamage->playerHit);
    h.add(returnDelay.value_or(0.0f));
    notes.state(h);
    if (cloakedFor) h.add(cloakedFor);
}

Pack* Pack::rootPack() {
    const physics::Frame* frame = &body->root();
    while (frame->parent) frame = frame->parent;
    return frame->pack->owner;
}

Pack* Pack::holder() const {
    const physics::Frame* parent = body->root().parent;
    return parent ? parent->pack->owner : nullptr;
}

void Pack::allPacks(std::vector<Pack*>& out) {
    out.push_back(this);
    for (const Ref<Pack>& child : children) child->allPacks(out);
}

void Pack::shownPacks(std::vector<Pack*>& out) {
    if (hidden) return;
    out.push_back(this);
    for (const Ref<Pack>& child : children) child->shownPacks(out);
}

Func* Pack::find(std::string_view className, bool attached) const {
    for (const Ref<Func>& func : funcs)
        if (func->shared->className() == className) return func.get();
    if (!attached) return nullptr;
    for (const Ref<Pack>& child : children)
        if (Func* found = child->find(className)) return found;
    return nullptr;
}

Func* Pack::inSlot(uint8_t slot) const {
    for (const Ref<Func>& func : funcs)
        if (func->slot == slot) return func.get();
    return nullptr;
}

void Pack::jumped() {
    std::vector<Pack*> all;
    allPacks(all);
    for (Pack* pack : all) pack->jumps++;
}

void Pack::setPlace(const physics::Pose& place, bool jump) {
    if (!isRoot()) return;
    if (jump) jumped();
    world.space->setPlace(*body, place, jump);
}
void Pack::setSpeed(const physics::Motion& speed) { world.space->setSpeed(*body, speed); }
void Pack::setSignal(int index, float value) {
    if (index < 1 || index > 4) return;
    signals[static_cast<size_t>(index - 1)] = value;
    // The later versions wake the pack with every signal (PS2 0x1b6fb0), so what turns slowly behind one never rests. Xbox 0x19d990 does not.
    if (active && world.setup.rules.overdrive()) world.space->wake(*body);
}

// ---- Coming and going

void Pack::activate() {
    std::vector<Pack*> all;
    allPacks(all);
    for (Pack* pack : all) pack->shallBeActive = pack->body->wanted = true;
    world.later({[](World&, Object* pack, int) { static_cast<Pack*>(pack)->activateNow(); }, this, 0});
}

void Pack::deactivate() {
    std::vector<Pack*> all;
    allPacks(all);
    for (Pack* pack : all) pack->shallBeActive = pack->body->wanted = false;
    world.later({[](World&, Object* pack, int) { static_cast<Pack*>(pack)->deactivateNow(); }, this, 0});
}

void Pack::activateNow() {
    if (withdrawn || active || !isRoot()) return;
    enter();
    setActive(true);
}

void Pack::enter() {
    if (shared->startsAsleep) body->rest = physics::Rest::Asleep;
    world.space->add(*body);
    beginLife();
}

// Later: PS2 0x194af0. What passes slowly there does not pass at all, but lies about until nobody sees it.
void Pack::beginLife() {
    if (!world.level) return;
    const float rate = shared->lifeRate;
    const bool lies = shared->data.layout != pita::Layout::Xbox && !(rate > 0) && (shared->importance == 3 || shared->importance == 4);
    if (lies || (world.setup.rules.overdrive() && rate > 0 && rate <= 0.125f)) world.leaveLying(*this);
    else if (rate > 0) world.timed.emplace_back(this);
}

void Pack::deactivateNow() {
    if (!active) return;
    if (!isRoot()) return detach(true);
    setActive(false);
    world.space->remove(*body);
}

void Pack::listen(bool on) {
    auto& list = kind() == 7 ? world.activeScreens : world.active;
    if (on) list.emplace_back(this);
    else takeOut(list, this);
}

void Pack::setActive(bool on) {
    if (active == on) return;
    active = shallBeActive = on;
    for (const Ref<Frame>& frame : frames) {  // 0x1a54a0
        frame->body->active = on;
        frame->body->priority = 0;
        frame->body->joint->stop();
    }
    const std::vector<Ref<Pack>> hanging = children;
    for (const Ref<Pack>& child : hanging) child->setActive(on);
    if (!isRoot()) return;
    listen(on);
    afterActive(on);
}

void Pack::afterActive(bool on) {
    if (on) number = world.takeNumber();
    else world.giveNumber(std::exchange(number, uint16_t{0}));
    if (!spawnedSent) sendSpawned(nullptr, nullptr);
    const std::vector<Ref<Func>> all = funcs;
    for (const Ref<Func>& func : all) func->setPackActive(on);
    if (on && shared->comesBackAfter)
        returnPlace = {body->place, body->root().parent ? body->root().parent->owner : nullptr};
    const std::vector<Ref<Pack>> hanging = children;
    for (const Ref<Pack>& child : hanging) child->afterActive(on);
}

// The file's messages first, then each function hears of it
void Pack::sendSpawned(Frame* from, Object* sender) {
    if (spawnedSent) return;
    spawnedSent = true;
    const Delivery delivery{root().place(), root().speed(), from ? from : &root(), sender};
    if (!shared->whenSpawned.empty()) world.send(shared->whenSpawned, this, delivery.from, &delivery);
    const Ref<Message> spawned = new Message(world, MessageKind::Spawned);
    const std::vector<Ref<Func>> all = funcs;
    for (const Ref<Func>& func : all) func->receive(*spawned, delivery);
}

// ---- Hanging on something

void Pack::attach(Frame& to, const physics::Pose& place) {
    const Ref<Pack> keep = this;
    if (damage == 5) return;
    if (!isRoot()) detach(false);
    if (!to.pack || to.pack->rootPack() == this) return;
    if (to.body->active != active) {
        if (active) {
            deactivateNow();
        } else {
            setPlace(multiply(to.place(), place));
            activateNow();
        }
    }
    if (active) listen(false);
    jumped();
    world.space->attach(*body, *to.body, place);
    to.pack->children.emplace_back(this);
    rootPack()->linksChanged();
}

void Pack::attachLater(Frame& to, const physics::Pose& place) {
    struct Hanging final : Object {  // 0x281e04
        using Object::Object;
        Ref<Pack> what;
        Ref<Frame> to;
        physics::Pose place;
    };
    const Ref<Hanging> hanging = new Hanging(world);
    hanging->what = this;
    hanging->to = &to;
    hanging->place = place;
    world.later({[](World&, Object* object, int) {
        const auto& h = static_cast<const Hanging&>(*object);
        h.what->attach(*h.to, h.place);
    }, hanging, 0});
}

void Pack::detach(bool destroy) {
    if (isRoot()) return;
    const Ref<Pack> keep = this, top = rootPack();
    takeOut(body->root().parent->pack->owner->children, this);
    world.space->detach(*body);
    jumped();
    if (active) {
        beginLife();
        damage = 0;
        body->gone = false;
        lives = 0;
        listen(true);
        if (destroy && kind() == 7) deactivate();
        else if (destroy) setDamage(5);
    }
    linksChanged();
    top->linksChanged();
}

// 0x1a81c0
void Pack::tellChildren() {
    for (const Ref<Pack>& child : children) {
        child->damage = damage;
        child->body->gone = body->gone;
        child->lives = lives;
        child->tellChildren();
    }
}

void Pack::standAside(bool aside) {
    world.space->fade(*body, aside);
    rootPack()->tellChildren();
}

void Pack::linksChanged() {
    tellChildren();
    driven = false;  // whoever drives says it again
    // 0x17efe0
    std::vector<Pack*> all;
    allPacks(all);
    const std::vector<Ref<Pack>> packs(all.begin(), all.end());
    for (const Ref<Pack>& pack : packs) {
        const std::vector<Ref<Func>> list = pack->funcs;
        for (const Ref<Func>& func : list) {
            func->linksChanged();
            func->checkLinks();
        }
    }
}

void Pack::detachLater(bool destroy) {
    world.later({[](World&, Object* pack, int how) { static_cast<Pack*>(pack)->detach(how != 0); }, this, destroy});
}

// ---- Messages

void Pack::receive(const Message& message, const Delivery& delivery) {
    if (message.slot) {
        const std::vector<Ref<Func>> all = funcs;
        for (const Ref<Func>& func : all)
            if (func->slot == message.slot) func->receive(message, delivery);
        return;
    }
    switch (message.kind) {
        case MessageKind::SetSwitch:
            if (static_cast<const SetSwitch&>(message).value == 0) setDamage(5, delivery.from ? delivery.from->pack.get() : nullptr);
            return;
        case MessageKind::Command:
            if (static_cast<const Command&>(message).command == 1) world.space->sleep(*body);
            return;
        case MessageKind::SetScalar: {
            const auto& m = static_cast<const SetScalar&>(message);
            setSignal(m.index + 1, std::bit_cast<float>(m.value.bits));
            return;
        }
        case MessageKind::SetState: {
            const auto& m = static_cast<const SetState&>(message);
            if (m.setPlace || m.setTurn) {
                // The original looks at `setPlace` for the turn as well (0x17f42e): with `setTurn` alone the pack stays as it is
                physics::Pose to = body->place;
                if (m.setPlace) {
                    to.position = m.relative ? m.place.position + to.position : m.place.position;
                    to.turn = m.relative ? multiply(m.place.turn, to.turn) : m.place.turn;
                }
                if (active && isRoot()) jumped();
                if (active) world.space->setPlaceAnew(*body, to);
                else setPlace(to);
            }
            if (m.setSpeed) {
                physics::Motion to = m.speed;
                if (m.relative) to.linear += root().speed().linear, to.angular += root().speed().angular;
                setSpeed(to);
            }
            return;
        }
        default: Object::receive(message, delivery);
    }
}

}  // namespace rerun::world

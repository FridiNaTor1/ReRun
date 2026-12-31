// The world's clock, queues and step.
#include "world/world.h"

#include <algorithm>
#include <bit>
#include <stdexcept>

#include "data/disc.h"
#include "funcs/car.h"
#include "funcs/moves.h"
#include "physics/soft_body.h"
#include "pita/parts.h"
#include "sim_rate.h"
#include "world/opening.h"
#include "world/state_hash.h"

namespace rerun::world {

World::World(const LevelData& data)
    : materials(physics::Materials::parse(data.materials)), space(physics::makeSpace(*this, random, materials)), data_(data) {
    engine_ = new Engine(*this);
    restartClock();
}

World::~World() {
    // Things hold one another in rings, so each is told to let go before the first of them ends
    std::vector<Ref<Object>> all;
    for (Object* object = first_; object; object = object->next_)
        if (!object->gone()) all.emplace_back(object);
    later_.clear();
    waiting_.clear();
    events_.clear();
    for (auto& list : eachStep_) list.clear();
    notes.clear();
    for (const Ref<Object>& object : all) object->drop();
    active.clear();
    activeScreens.clear();
    for (auto& list : stepLists) list.clear();
    early.clear();
    timed.clear();
    litter.clear();
    players.clear();
    matchCars.clear();
    cameras.clear();
    level = {};
    loaded_ = {};
    engine_ = {};
    shared_.clear();
}

// ---- The step

// 0x186940: at each level's start. Time begins at 8192 s, so its smallest step stays 1/1024 s
void World::restartClock() {
    ticks_ = 0;
    stepCount_ = kStepsPerSecond * 8192;
    time_ = timeAtStep(stepCount_, stepLength_);
    setSignal(kFirstSignal, time_);
    space->clock(ticks_, time_);
}

void World::step(std::span<const match::PlayerInput> inputs, std::span<const match::DriverChange> changes) {
    if (inputs.size() != players.size()) throw std::logic_error("a step needs the input of every player");
    if (result.over) {  // the winner's scene: only the music goes on
        beat.goOn(1);
        beat.step(stepCount_, setup.rules.overdrive());
        return;
    }
    for (const auto change : changes) changeDriver(change);
    for (size_t i = 0; i < players.size(); i++) {
        if (players[i].away) continue;
        players[i].inputBefore = players[i].input;
        players[i].input = inputs[i];
        if (!setup.rules.overdrive()) players[i].input.release(match::PlayerInput::kStunts);
        if (opening) {
            if (inputs[i].held(match::PlayerInput::kSkip) && !players[i].inputBefore.held(match::PlayerInput::kSkip)) opening->skip();
            players[i].inputBefore.buttons |= inputs[i].buttons & match::PlayerInput::kCalls;
        }
        // 0x1f3490: the pads' commands come before the clock moves
        const auto pressed = [&](match::PlayerInput::Button button) { return inputs[i].held(button) && !players[i].inputBefore.held(button); };
        if (Camera* camera = cameraOf(players[i].car.get())) {
            if (pressed(match::PlayerInput::kNearer)) camera->changeView(-1);
            if (pressed(match::PlayerInput::kFarther)) camera->changeView(1);
        }
        if (pressed(match::PlayerInput::kTaunt)) players[i].car->notes.get<DriverCues>().bits |= DriverCues::kTaunts;  // 0x18fda0
        if (pressed(match::PlayerInput::kHorn)) players[i].car->notes.get<DriverCues>().bits |= DriverCues::kHonks;    // 0x18fe30
    }
    // 0x187c80 moves the clock before each step
    stepCount_++;
    ticks_ += 120 / kStepsPerSecond;
    time_ = timeAtStep(stepCount_, stepLength_);
    setSignal(kFirstSignal, time_);
    space->clock(ticks_, time_);

    beat.step(stepCount_, setup.rules.overdrive());  // 0x1f0750
    // HD 0x24efb4, PS2 0x1863c0 play event 30 when the incoming line crosses 0.45 at twice speed.
    if (setup.rules.overdrive()) {
        lightsOnTheBeat(signals_);
        const auto cue = [&](float since) {
            const float age = time_ - since;
            if (age >= 0.225f && age - stepLength_ < 0.225f) raise({0x1e});
        };
        for (const Wreck& line : wrecks)
            if (line.points || line.hint) cue(line.until - 3.0f);
        if (opening && opening->words.until > time_) cue(opening->words.since);
        if (const auto* line = notes.find<Opening::Countdown>()) {
            if (time_ >= line->since + 2) notes.remove<Opening::Countdown>();
            else cue(line->since);
        }
    }
    runLater();
    space->beginStep();
    if (setup.rules.overdrive())  // also for a car that does nothing in this step
        for (const Ref<Pack>& pack : active)
            if (funcs::Car* car = pack->kind() == static_cast<uint8_t>(physics::PackKind::Car) ? funcs::carOf(*pack) : nullptr)
                for (physics::Car::Wheel& wheel : car->car.wheels) wheel.hung = wheel.hangs;
    runEachStep(When::BeforeContacts);
    space->collide();
    runEachStep(When::AfterContacts);
    passLives();
    runList(0);
    runList(1);
    runDueMessages();
    runDueEvents();
    const bool looksLater = setup.rules.overdrive();  // the later versions' cameras follow where the cars have come to (HD 0x261200)
    if (!looksLater) moveCameras();
    space->softBodies().step(ticks_);
    space->move();
    if (looksLater) moveCameras();
    runLater();
    runList(2);
    clock.step(*this);
    clearLitter();
    runLater();
    space->settleChanges();
    space->softBodies().endStep();
    drawAll();
    bursts.step(*this);  // later discs also emit torch flames under the Xbox rules
    space->softBodies().endStep(true);  // these bent some more: the hash is the same whether a picture is made now or not
}

// Here the original draws its picture: with each pack that is in view its functions (piPack +bc), then those that draw whatever is in view.
// Here every pack counts as in view: what is on a screen must not change anything
void World::drawAll() {
    const std::vector<Ref<Func>> before = early;
    for (const Ref<Func>& func : before)
        if (!func->early())
            if (const auto it = std::find(early.begin(), early.end(), func); it != early.end()) early.erase(it);
    std::vector<Ref<Func>> inWorld;
    std::vector<Pack*> packs;
    for (const Ref<Pack>& root : active) root->shownPacks(packs);
    for (const Pack* pack : packs)
        for (const Ref<Func>& func : pack->funcs)
            if (func->shared->drawsInWorld && !func->shared->drawsOnScreen) inWorld.push_back(func);
    for (const Ref<Func>& func : inWorld)
        if (func->acts()) func->drawn();
    const std::vector<Ref<Func>> all = drawing;
    for (const Ref<Func>& func : all)
        if (func->acts()) func->drawn();
}

// PS2 0x1989b0: who does not act any more leaves when its turn comes, and the last one of the list takes its place. Who begins meanwhile waits
void World::runListLater(size_t number) {
    std::vector<Ref<Func>> list = std::exchange(stepLists[number], {});
    const auto ended = [](const Ref<Func>& func) { return !func || !func->acts(); };
    size_t end = list.size();
    for (size_t i = 0; i < end;) {
        if (ended(list[i])) std::swap(list[i], list[--end]);
        else list[i++]->step();
    }
    if (end < list.size())  // 0x198770: and so do those that ended after their turn
        for (size_t i = list.size(); i-- > 0;) {
            if (!ended(list[i])) continue;
            if (list[i]) list[i]->listed = false;
            list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
        }
    list.insert(list.end(), stepLists[number].begin(), stepLists[number].end());
    stepLists[number] = std::move(list);
}

void World::runList(size_t list) {
    if (setup.rules.overdrive()) return runListLater(list);
    const std::vector<Ref<Func>> all = stepLists[list];
    for (const Ref<Func>& func : all)
        if (func->acts()) func->step();
}

uint64_t World::hash() const {
    StateHash h;
    h.add(stepCount_);
    if (setup.rules.overdrive()) h.add(eventDifficulty), h.add(inhibitDamage);
    h.add(random.state());
    if (setup.rules.overdrive()) h.add(gestures_.state());
    for (const float s : signals_) h.add(s);
    // Recordings include the IDs of generated geometry for the rest of
    // the match. Its immutable resources contribute only their numbers.
    // Fill gaps between live objects without keeping the meshes alive.
    auto shape = shapeIds_.begin();
    uint32_t next = 0;
    const auto retired = [&](uint32_t until) {
        while (shape != shapeIds_.end() && shape->begin < until) {
            for (uint32_t id = std::max(next, shape->begin); id < std::min(until, shape->end); ++id) h.add(id);
            if (shape->end > until) break;
            ++shape;
        }
    };
    for (const Object* object = first_; object; object = object->next_) {
        if (object->gone()) continue;
        retired(object->id);
        h.add(object);
        object->state(h);
        next = object->id + 1;
    }
    retired(nextId_);
    h.add(active);
    h.add(activeScreens);
    for (const auto& list : stepLists) h.add(list);
    h.add(drawing);
    h.add(early);
    h.add(timed);
    if (!litter.empty()) h.add(litter);  // nothing lies there with an Xbox disc under its own rules
    h.add(opening);
    for (const match::Standing& s : result.standings) h.add(static_cast<int32_t>(s.score)), h.add(static_cast<int32_t>(s.deaths)), h.add(static_cast<int32_t>(s.place));
    if (setup.rules.overdrive())
        for (const WeaponPoints& w : weaponPoints) h.add(static_cast<int32_t>(w.points));
    h.add(static_cast<uint32_t>(result.winner ? *result.winner + 1 : 0));
    h.add(result.wonAtStep);
    h.add(result.over);
    for (const uint32_t word : lockedWeapons.words()) h.add(word);
    for (const uint8_t looks : result.looksFound) h.add(looks);
    h.add(static_cast<uint32_t>(later_.size()));
    for (const Waiting& w : waiting_) h.add(w.time), h.add(w.message);
    for (const Event& e : events_) h.add(e.time), h.add(e.call.object), h.add(e.call.number);
    for (const auto& list : eachStep_)
        for (const auto& r : list) h.add(r->call.object), h.add(r->call.number);
    notes.state(h);
    for (const StartPlace& p : startPlaces) h.add(p.place), h.add(p.used);
    if (setup.rules.overdrive())
        for (const StartPlace& p : startPlaces) h.add(p.by);
    if (standsWait != 1) h.add(standsWait);
    clock.state(h);
    beat.state(h, setup.rules.overdrive());
    for (const Player& p : players) {
        for (const int16_t axis : {p.input.thrust, p.input.turn, p.input.pitch, p.input.reverse, p.input.cameraX, p.input.cameraY})
            h.add(static_cast<uint16_t>(axis));
        h.add(static_cast<uint8_t>(p.input.buttons));
        if (const auto more = static_cast<uint8_t>(p.input.buttons >> 8)) h.add(more);  // the same number as before there were any
    }
    return h.value();
}

// ---- Messages

void World::send(const Message& message, const Delivery& delivery) {
    if (message.onlyPlayers && !(delivery.from && delivery.from->pack && delivery.from->pack->player)) return;
    if (!message.delay) return deliver(message, delivery);
    double when;
    if (message.randomDelay) {
        // Two bytes, each the upper bits of a float: at least so long, and up to so much more
        const auto seconds = [](uint32_t byte) { return static_cast<double>(std::bit_cast<float>((byte + 0x780) << 19)); };
        const double r = random.next();
        when = r * seconds(message.delay >> 8) * 3.051851e-05f + time_ + seconds(message.delay & 0xff);
    } else {
        when = static_cast<double>(message.delay) * 0.033333335f + time_;
    }
    const float time = static_cast<float>(when);
    // 0x17d2c9: before those of the same time
    const auto at = std::find_if(waiting_.begin(), waiting_.end(), [&](const Waiting& w) { return !(w.time < time); });
    waiting_.insert(at, {time, const_cast<Message*>(&message)});
}

void World::send(MessageList& list, Object* sender, Frame* from, const Delivery* delivery) {
    const Ref<Object> keepSender = sender;
    const Ref<Frame> keepFrom = from;
    Delivery own;
    if (delivery) own = *delivery;
    else if (from) own.place = from->place(), own.speed = from->speed();
    own.from = from;
    own.sender = sender;
    const MessageList all = list;
    for (const Ref<Message>& message : all) {
        send(*message, own);
        const bool sent = !message->onlyPlayers || (from && from->pack && from->pack->player);
        if (message->once && sent)
            if (const auto it = std::find(list.begin(), list.end(), message); it != list.end()) list.erase(it);
    }
}

void World::deliver(const Message& message, const Delivery& delivery) {
    const Ref<Message> keep = const_cast<Message*>(&message);
    const Ref<Object> target = message.target;
    if (!target) return;
    if (target->gone()) keep->target = {};
    else target->receive(message, delivery);
}

// What was sent with a delay has forgotten where it came from
void World::runDueMessages() {
    while (!waiting_.empty() && waiting_.front().time <= time_) {
        const Ref<Message> message = waiting_.front().message;
        waiting_.erase(waiting_.begin());
        deliver(*message, {});
    }
}

void World::Engine::receive(const Message& message, const Delivery& delivery) {
    if (message.slot || message.kind == MessageKind::SetState) {
        if (delivery.from && delivery.from->pack) delivery.from->pack->receive(message, delivery);
        return;
    }
    switch (message.kind) {
        case MessageKind::Text: {
            const auto& text = static_cast<const TextMessage&>(message);
            if ((text.value & 0xff) == 1) world.command(text.text);  // else a line for the original's debug output
            return;
        }
        case MessageKind::PlaySound:
            if (const auto* sound = as<Resource>(static_cast<const PlaySound&>(message).sound.get())) {
                // 0x1c9311, PS2 0x1af900, HD 0x2b6a68: from where the message comes. A sound of the kind without a place is heard as loud everywhere
                world.hear(delivery.sender ? *delivery.sender : static_cast<const Object&>(message),
                           {&sound->data, delivery.place.position, delivery.speed.linear, pita::soundLook(sound->data).kind != 1});
            }
            return;
        case MessageKind::Spawn:
            world.spawn(static_cast<const Spawn&>(message), delivery.place, delivery.speed, delivery.from, nullptr);  // 0x1c933f
            return;
        case MessageKind::MoveCamera:
            // 0x12b150: the first player's camera stands still, for 31 seconds or one step. The message's own data are for drawing (piCamera +70)
            if (!world.cameras.empty()) world.cameras.front()->standStillFor(static_cast<const MoveCamera&>(message).value & 0xff ? 31.0f : 0.0f, 2);
            return;
        default: Object::receive(message, delivery);
    }
}

void World::hear(const Object& source, const Heard& sound, const Pack* signals) {
    Heard& one = heard.emplace_back(sound);
    one.source = source.id;
    one.volume = number({sound.sound->word(0x14)}, signals) * sound.part;
    // 0x1eefc0
    one.pitch = std::clamp(number({sound.sound->word(0x18)}, signals), 0.125f, 4.0f);
    if (sound.loop) return;
    // Kinds from 3 on (+2c) are streamed: a new piece takes the place of the one before, and begins again at its end (0x1ef450)
    if (sound.sound->byte(0x2c) < 3) return;
    if (const Piece* piece = data_.piece(sound.sound->text(0x30))) beat.start(piece->marks, piece->seconds, sound.sound->text(0x30), stepCount_);
    else beat.stop();
}

void World::command(std::string_view line) { commands.emplace_back(line); }

// ---- Calls

void World::later(Call call) { later_.push_back(std::move(call)); }

void World::runLater() {
    while (!later_.empty()) {
        const std::vector<Call> now = std::exchange(later_, {});
        for (const Call& call : now)
            if (!call.object || !call.object->gone()) call.what(*this, call.object.get(), call.number);
    }
}

void World::completeCorrection(const std::function<void()>& change) {
    struct Pending {
        std::vector<Call>& queue;
        std::vector<Call> saved;
        ~Pending() { queue.swap(saved); }
    } pending{later_, std::exchange(later_, {})};
    change();
    runLater();
}

void World::after(float delay, Call call) {
    const float time = static_cast<float>(static_cast<double>(time_) + delay);
    const auto at = std::find_if(events_.begin(), events_.end(), [&](const Event& e) { return !(e.time < time); });
    events_.insert(at, {time, std::move(call)});
}

int World::forget(const Object* object) {
    return static_cast<int>(std::erase_if(events_, [&](const Event& e) { return e.call.object == object; }));
}

int World::forget(const Object* object, void (*what)(World&, Object*, int)) {
    return static_cast<int>(std::erase_if(events_, [&](const Event& e) { return e.call.object == object && e.call.what == what; }));
}

int World::forget(const Object* object, void (*what)(World&, Object*, int), int number) {
    return static_cast<int>(std::erase_if(events_, [&](const Event& e) { return e.call.object == object && e.call.what == what && e.call.number == number; }));
}

void World::runDueEvents() {
    while (!events_.empty() && events_.front().time <= time_) {
        const Call call = std::move(events_.front().call);
        events_.erase(events_.begin());
        if (!call.object || !call.object->gone()) call.what(*this, call.object.get(), call.number);
    }
}

void World::eachStep(Call call, When when) {
    auto& list = eachStep_[static_cast<size_t>(when)];
    list.insert(list.begin(), std::make_shared<Repeated>(Repeated{std::move(call)}));
}

int World::endEachStep(const Object* object, When when) {
    int ended = 0;
    for (const auto& r : eachStep_[static_cast<size_t>(when)])
        if (r->call.object == object && !r->ended) r->ended = true, ended++;
    return ended;
}

void World::runEachStep(When when) {
    auto& list = eachStep_[static_cast<size_t>(when)];
    const std::vector<std::shared_ptr<Repeated>> all = list;
    for (const auto& r : all)
        if (!r->ended && !r->call.object->gone()) r->call.what(*this, r->call.object.get(), r->call.number);
    std::erase_if(list, [](const auto& r) { return r->ended || r->call.object->gone(); });
}

// ---- Signals

// PS2 0x2544b0, music signals for the packs, independent of output volume.
void World::lightsOnTheBeat(std::array<float, kSignals>& signals) const {
    signals[24 - kFirstSignal] = beat.pulse() ? 1 : 0.375f;
    signals[25 - kFirstSignal] = beat.pulse() ? beat.strength() : 0;
}

void World::setSignal(int index, float value, Pack* pack) {
    if (!pack) pack = speaking_;
    if (index >= kFirstSignal && index < kFirstSignal + kSignals) signals_[static_cast<size_t>(index - kFirstSignal)] = value;
    else if (index > 0 && index < kFirstSignal && pack) pack->setSignal(index, value);
}

float World::signal(int index, const Pack* pack) const {
    if (index >= kFirstSignal && index < kFirstSignal + kSignals) return signals_[static_cast<size_t>(index - kFirstSignal)];
    if (!pack) pack = speaking_;
    if (index >= 1 && index <= 4 && pack) return pack->signals[static_cast<size_t>(index - 1)];
    if (index == 5 && pack) return pack->life;  // 0x19daa0 reads on past the four, which nothing can write (0x19d990)
    return 0;
}

float World::number(Scalar value, const Pack* pack) const {
    return value.isSignal() ? signal(static_cast<int>(value.bits & 0xff), pack) : std::bit_cast<float>(value.bits);
}

uint16_t World::takeNumber() {
    if (freeNumbers_.empty()) return ++lastNumber_;
    const uint16_t number = freeNumbers_.back();
    freeNumbers_.pop_back();
    return number;
}
void World::giveNumber(uint16_t number) { freeNumbers_.push_back(number); }

// ---- Lives

void World::passLives() {
    std::vector<Ref<Pack>> ended;
    for (size_t i = timed.size(); i-- > 0;) {
        const Ref<Pack> pack = timed[i];
        if (!pack->active || pack->life <= 0) {
            if (!pack->shallBeActive || pack->life <= 0) timed.erase(timed.begin() + static_cast<ptrdiff_t>(i));
        } else if (pack->isRoot()) {
            pack->life = static_cast<float>(static_cast<double>(pack->life) - static_cast<double>(stepLength_) * pack->shared->lifeRate);
            if (pack->life <= 0) {
                pack->life = 0.00024414062f;
                ended.push_back(pack);
                timed.erase(timed.begin() + static_cast<ptrdiff_t>(i));
            }
        }
    }
    for (const Ref<Pack>& pack : ended) {
        if (pack->shared->lifeRate > 0.125f || pack->shared->importance > 3) pack->setDamage(5);
        else pack->fade(0);
    }
}

void World::leaveLying(Pack& pack) {
    if (std::ranges::find(litter, &pack, &Ref<Pack>::get) == litter.end()) litter.emplace_back(&pack);
}

void World::clearLitter() {
    std::vector<Ref<Pack>> unseen;
    for (size_t i = litter.size(); i-- > 0;) {
        if (litter[i]->active && onAScreen(*litter[i])) continue;
        unseen.push_back(litter[i]);
        litter.erase(litter.begin() + static_cast<ptrdiff_t>(i));
    }
    for (const Ref<Pack>& pack : unseen)
        if (pack->active) pack->setDamage(5);
    // The original keeps fewer, down to 8, while its picture comes late. Ours never drops things for that: every machine must keep the same ones.
    constexpr size_t kMost = 32;
    while (litter.size() > kMost) {  // all of them are seen, so the oldest goes, and shows it
        const Ref<Pack> oldest = litter.front();
        litter.erase(litter.begin());
        const Frame& root = oldest->root();
        raise({14, oldest.get(), &oldest->root(), {root.place(), root.speed(), nullptr, nullptr}, 0});
        oldest->setDamage(5);
    }
}

// ---- What the players see

// Set by the original while it draws (0x10f5d0): with several views at one screen things count as farther away
float World::cameraNearness() const { return setup.viewsOnScreen < 2 ? 1.0f : setup.viewsOnScreen == 2 ? 1.75f : 3.0f; }

bool World::onAScreen(const physics::V3& point, float distance) const {
    const float nearness = cameraNearness();
    return std::any_of(cameras.begin(), cameras.end(), [&](const Ref<Camera>& c) { return c->sees(point, distance, nearness); });
}

bool World::onAScreen(const Pack& pack) const {
    return onAScreen(pack.root().place().position, static_cast<float>(pack.shared->seenWithin * 0.75));
}

Camera* World::cameraOf(const Pack* pack) const {
    for (const Ref<Camera>& camera : cameras)
        if (camera->watched.get() == pack && !camera->onlooker) return camera.get();
    return nullptr;
}

void World::moveCameras() {
    const std::vector<Ref<Camera>> all = cameras;
    const Camera::Ray ask = [&](const physics::Ray& ray, physics::RayHit& hit) { return space->ray(ray, hit); };
    for (size_t i = 0; i < all.size(); i++) {
        if (besideCamera) besideCamera(i, *all[i], ask);
        all[i]->begin();
        all[i]->step(ask);
    }
}

// 0x192630. The original leaves out a pad that nobody has touched for 6 seconds, and changes the strengths for its motors (0x1f1ad0): both is
// for who gives it to the pads
void World::shakePad(const Pack* pack, float strong, float weak, float seconds, uint8_t rank) {
    while (pack && !pack->player) pack = pack->isRoot() ? nullptr : pack->body->root().parent->pack->owner;
    if (!pack) return;
    for (size_t i = 0; i < players.size(); i++)
        if (players[i].car == pack) shaken.push_back({i, strong, weak, seconds, rank});
}

// ---- physics::Host

physics::Answer World::contact(physics::Pack& pack, const physics::Contact& contact) {
    const std::vector<Weak<Func>> all = pack.owner->contacts;
    physics::Answer answer = physics::Answer::Go;
    for (const Weak<Func>& func : all) {
        if (!func || !func->acts()) continue;
        const Ref<Func> keep = func.get();
        answer = keep->contact(contact);
        // 0x1b18f9: what a function did may have ended the contact, whatever it answers
        if (!physics::stillMeet(*contact.frame->pack, *contact.other->pack)) return physics::Answer::Stop;
        if (answer != physics::Answer::Go) break;
    }
    return answer;
}

// 0x1a7890: it has left the arena's room
void World::pushed(physics::Frame& frame, const physics::Motion& force) {
    Pack& pack = *frame.pack->owner;
    if (pack.contacts.empty()) return;
    const Ref<Frame> on = frame.owner;
    const Ref<Pack> held = &pack;
    const Ref<Force> message = new Force(*this);
    message->target = on.get();
    message->force = force.linear;
    message->torque = force.angular;
    const Delivery delivery{on->place(), on->speed(), nullptr, nullptr};
    std::vector<Ref<Func>> all;
    for (const Weak<Func>& func : pack.contacts) all.emplace_back(func.get());
    for (const Ref<Func>& func : all)
        if (func && func->acts()) func->receive(*message, delivery);
}

void World::lost(physics::Pack& pack) { pack.owner->rootPack()->setDamage(5); }

// Functions do not hear of it: the "asleep" of a function (0x1920d0) comes from what its pack hangs on
void World::woke(physics::Pack&) {}
void World::slept(physics::Pack&) {}

}  // namespace rerun::world

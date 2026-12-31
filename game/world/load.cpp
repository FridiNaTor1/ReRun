// From files to things: shared packs (0x182660), batches (0x18d010) and levels (0x18d460).
#include <algorithm>
#include <bit>

#include "data/disc.h"
#include "io/text.h"
#include "pita/arena_poses.h"
#include "pita/match_numbers.h"
#include "pita/original.h"
#include "pita/overdrive.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/match_body.h"
#include "world/match_pack.h"
#include "world/match_routes.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using pita::ClassInfo;

// Numbers of the original's message classes
enum MessageClass : uint8_t { kSetSwitch = 1, kCommand, kText, kPlaySound, kSpawn = 6, kDamage, kMoveCamera, kSetState, kSetScalar = 0x5d };

std::string_view withoutShared(std::string_view name) { return name.starts_with("l1_") ? name.substr(3) : name; }

std::string what(const ClassInfo* info, const pita::BehaviourClass* behaviour) {
    return std::string(behaviour ? behaviour->name : withoutShared(info->name));
}

}  // namespace

Ref<Object> World::makeMessage(uint8_t classId) {
    switch (classId) {
        case kSetSwitch: return new SetSwitch(*this);
        case kCommand: return new Command(*this);
        case kText: return new TextMessage(*this);
        case kPlaySound: return new PlaySound(*this);
        case kSpawn: return new Spawn(*this);
        case kDamage: return new Damage(*this);
        case kMoveCamera: return new MoveCamera(*this);
        case kSetState: return new SetState(*this);
        case kSetScalar: return new SetScalar(*this);
        default: return {};
    }
}

void World::loadMessage(Message& message, const std::vector<pita::Value>& values, const std::vector<Ref<Object>>& objects, pita::Layout layout) {
    Fields f(values, objects, "message");
    message.target = f.reference(0x08);
    message.delay = f.half(0x0c);
    message.slot = f.byte(0x0e);
    const uint8_t how = f.byte(0x0f);
    message.once = how & 0x10;
    message.randomDelay = how & 0x20;
    message.onlyPlayers = how & 0x40;
    switch (message.kind) {
        case MessageKind::SetSwitch: static_cast<SetSwitch&>(message).value = f.byte(0x10); break;
        case MessageKind::Command: {
            auto& m = static_cast<Command&>(message);
            m.command = f.byte(0x10);  // the three behind it are rubbish on the disc
            m.lists = {f.messages(0x14), f.messages(0x18), f.messages(0x1c)};
            break;
        }
        case MessageKind::Text: {
            auto& m = static_cast<TextMessage&>(message);
            m.text = f.text(0x10);
            m.value = f.word(0x14);
            break;
        }
        case MessageKind::PlaySound: static_cast<PlaySound&>(message).sound = f.reference(0x10); break;
        case MessageKind::Spawn: {
            auto& m = static_cast<Spawn&>(message);
            m.batch = f.text(0x10);
            m.speed = {f.vector(0x14), f.vector(0x20)};
            m.speedSpread = {f.vector(0x2c), f.vector(0x38)};
            m.place = f.place(0x44);
            m.placeSpread = f.vector(0x60);
            m.direction = f.byte(0x6c);
            m.count = {f.byte(0x6d), f.byte(0x6e), f.byte(0x6f)};
            if (layout != pita::Layout::Xbox) {
                const auto shows = m.count[2];
                if (shows > static_cast<uint8_t>(Spawn::Shows::Thing)) throw FormatError("a message makes something unknown");
                m.shows = static_cast<Spawn::Shows>(shows);
                m.count.fill(m.count[0]);
            }
            m.recoil = f.number(0x70);
            m.messages = f.messages(0x74);
            break;
        }
        case MessageKind::MoveCamera: {
            auto& m = static_cast<MoveCamera&>(message);
            m.data = f.data(0x10);
            m.value = f.word(0x14);
            break;
        }
        case MessageKind::SetScalar: {
            // Only the later class has the four words. Index four is
            // the vector handled at pack creation, outside signals 0–3.
            if (std::ranges::find(values, 0x10, &pita::Value::offset) == values.end()) break;
            auto& m = static_cast<SetScalar&>(message);
            const auto index = f.word(0x10);
            if (index > 4) throw FormatError("unknown scalar index");
            m.index = static_cast<uint8_t>(index);
            m.value.bits = f.word(0x14);
            break;
        }
        case MessageKind::SetState: {
            auto& m = static_cast<SetState&>(message);
            m.setSpeed = f.byte(0x10);
            m.setPlace = f.byte(0x11);
            m.setTurn = f.byte(0x12);
            m.relative = f.byte(0x13);
            m.place = f.place(0x14);
            m.speed = {f.vector(0x30), f.vector(0x3c)};
            break;
        }
        default: break;
    }
}

const pita::Pack& World::packForRules(const pita::Pack& data) const { return setup.rules.overdrive() ? data_.later(data) : data_.original(data); }

SharedPack& World::sharedPack(const pita::Pack& data) {
    if (const auto it = shared_.find(&data); it != shared_.end()) return *it->second;
    if (const pita::Pack& own = packForRules(data); &own != &data) {
        SharedPack& pack = sharedPack(own);
        shared_.emplace(&data, &pack);
        return pack;
    }
    const Ref<SharedPack> pack = new SharedPack(*this, data);
    shared_.emplace(&data, pack);
    fill(*pack);
    return *pack;
}

void World::reshape(Pack& pack, std::shared_ptr<const pita::Pack> shape) {
    const pita::Pack& now = pack.shared->data;
    if (((now.original && !shape->original) || (now.later && !shape->later)) && (shape->name.empty() || sameText(shape->name, now.name))) {  // read anew from the file
        auto own = std::make_shared<pita::Pack>(*shape);
        own->name = now.name;
        now.original ? pita::makeOriginal(*own) : pita::makeLater(*own);
        shape = std::move(own);
    }
    space->reshape(*pack.body, *shape);
    const Ref<SharedPack> shared = new SharedPack(*this, *shape);
    shared->shape = std::move(shape);
    fill(*shared);
    shapeIds_.push_back({shared->id, nextId_});
    // The root slot resolves references during fill. A generated shape
    // belongs to just this pack and must not keep itself alive afterwards.
    shared->objects.at(shared->data.root) = {};
    pack.shared = shared;
    for (size_t i = 0; i < pack.frames.size(); i++) pack.frames[i]->shared = shared->frames.at(i);
}

void World::fill(SharedPack& pack) {
    const pita::Pack& data = pack.data;
    // Everything is made first, then filled: anything may refer to anything
    std::vector<const FuncClass*> known(data.objects.size());
    pack.objects.resize(data.objects.size());
    for (size_t i = 0; i < data.objects.size(); i++) {
        const pita::Object& object = data.objects[i];
        if (i == data.root) {
            pack.objects[i] = &pack;
        } else if (!object.info) {
            continue;
        } else if (object.info->id == pita::kSharedFrame) {
            pack.objects[i] = new SharedFrame(*this, object);
        } else if (pita::isA(*object.info, pita::kSharedFunc)) {
            known[i] = findFuncClass(object.behaviour ? object.behaviour->name : withoutShared(object.info->name));
            SharedFunc* func = known[i] ? known[i]->makeShared(*this) : new SharedFunc(*this);
            func->behaviour = object.behaviour;
            func->data = &object;
            func->made = known[i];
            pack.objects[i] = func;
        } else if (const Ref<Object> message = makeMessage(object.info->id)) {
            pack.objects[i] = message;
        } else {
            pack.objects[i] = new Resource(*this, object);
        }
    }
    const bool made = data.engine != pita::kNothing;  // with objects of the Xbox's pack behind the file's own
    if (made) pack.objects[data.engine] = engine_;
    else pack.objects.push_back(engine_);
    for (const pita::Frame& frame : data.frames) pack.frames.emplace_back(static_cast<SharedFrame*>(pack.objects.at(frame.object).get()));
    for (const uint32_t index : data.functions) {
        auto* func = as<SharedFunc>(pack.objects.at(index).get());
        if (!func) throw FormatError("pack " + data.name + " lacks a function");
        pack.funcs.emplace_back(func);
    }
    for (const uint32_t index : data.dropped) as<SharedFunc>(pack.objects.at(index).get())->use = SharedFunc::Use::Dropped;
    for (auto it = data.added.rbegin(); it != data.added.rend(); ++it) {
        auto* func = as<SharedFunc>(pack.objects.at(it->object).get());
        func->use = it->asleep ? SharedFunc::Use::AddedAsleep : SharedFunc::Use::Added;
        pack.funcs.emplace(pack.funcs.begin() + static_cast<std::ptrdiff_t>(std::min(it->at, pack.funcs.size())), func);
    }
    std::vector<pita::Value> scratch;
    // The original has the fissures of JG3 a second time for the course, with other times
    const bool course = setup.mode == pita::GameMode::Race && data.layout != pita::Layout::Xbox && lowerText(data.name).starts_with("jhjg3flamefissure");
    const std::string called = course ? data.name + "Race" : data.name;
    for (size_t i = 0; i < data.objects.size(); i++) {
        const pita::Object& object = data.objects[i];
        if (i == data.root) {
            Fields f(object.values, pack.objects, data.name);
            pack.load(f);
            matchPack(pack, setup.rules.overdrive());
        } else if (auto* func = as<SharedFunc>(pack.objects[i].get())) {
            const std::string name = data.name + ": " + what(object.info, object.behaviour);
            const bool own = made && i > data.engine;
            const auto* values = own ? &object.values : &pita::matchFields(object.behaviour, object.values, scratch, setup.rules.overdrive(), called,
                                                                          object.info->id, data.layout);
            if (made && !own && (data.later || !setup.rules.overdrive())) {
                if (values != &scratch) scratch = std::vector<pita::Value>(object.values), values = &scratch;
                pita::original(data, static_cast<uint32_t>(i), scratch);
            }
            Fields f(*values, pack.objects, name);
            func->loadCommon(f);
            func->load(f);
            if (setup.rules.overdrive() && data.layout != pita::Layout::HD && object.info->name == "l1_rtf_mount") {
                const physics::V3 at = func->place.position, later = overdriveMount(data.name, at);
                func->place.position = squared(later - at) == 0 && object.byte(0x28) == 0 ? at + physics::V3(data.moved) : later;
            }
            if (known[i])
                if (const auto left = f.unused(); !left.empty()) throw FormatError(name + " leaves out " + std::string(left.front()));
        } else if (auto* message = as<Message>(pack.objects[i].get())) {
            loadMessage(*message, object.values, pack.objects, made && i > data.engine ? pita::Layout::Xbox : data.layout);
        } else if (object.info && object.info->name.starts_with("cld_") && object.find(uint16_t{0x10}) && !object.references(0x10).empty()) {
            Fields f(object.values, pack.objects, data.name);
            pack.whenHit.emplace(&object, f.messages(0x10));
        }
    }
}

// Sounds and the like that a level's or a batch's own file holds, in the form in which packs hold them
const pita::Object& World::resource(const pita::InstanceObject& data) {
    std::unique_ptr<pita::Object>& out = resources_[&data];
    if (!out) {
        out = std::make_unique<pita::Object>();
        out->info = data.info;
        out->behaviour = data.behaviour;
        out->values = std::vector<pita::Value>(data.values);
    }
    return *out;
}

std::vector<Ref<Object>> World::make(const pita::Level& file, std::vector<Ref<Pack>>& packs) {
    std::vector<Ref<Object>> objects(file.objects.size());
    std::vector<Ref<Pack>> made;
    std::vector<Ref<Func>> extra;  // that the file's list of objects does not know
    for (const pita::Instance& instance : file.instances) {
        SharedPack& shared = sharedPack(*instance.pack);
        const Ref<Pack> pack = new Pack(*this);
        pack->shared = &shared;
        pack->body = space->make(shared.data, &instance);
        pack->body->owner = pack.get();
        pack->body->kind = shared.kind;
        if (setup.rules.overdrive() && squared(shared.middle) == 0 && !shared.frames.empty() && !shared.frames.front()->picture) {
            const auto& box = shared.frames.front()->picture.emplace(physics::pictureBox(shared.data, shared.data.frames.front()));
            shared.middle = overdriveMiddle(*pack->body->body, box);
        }
        pack->team = shared.team;
        pack->driven = shared.toyed, pack->hidden = shared.hidden;
        size_t at = instance.firstObject;
        objects.at(at++) = pack.get();
        for (size_t i = 0; i < shared.frames.size(); i++) {
            const Ref<Frame> frame = new Frame(*this);
            frame->shared = shared.frames[i];
            frame->pack = pack.get();
            frame->body = pack->body->frames.at(i).get();
            frame->body->owner = frame.get();
            pack->frames.push_back(frame);
            objects.at(at) = frame.get();
            at += 2;  // the joint beside it is physics' own
        }
        for (const Ref<SharedFunc>& half : shared.funcs) {
            if (half->use == SharedFunc::Use::Dropped) {
                at++;
                continue;
            }
            const Ref<Func> func = half->made ? half->made->make(*this) : new Func(*this);
            if (!half->made) missing_[what(half->data->info, half->behaviour)]++;
            func->shared = half;
            func->slot = half->slot;
            func->frame = pack->frames.at(half->frame).get();
            pack->funcs.push_back(func);
            if (half->use >= SharedFunc::Use::Added) extra.push_back(func);
            else objects.at(at++) = func.get();
        }
        const physics::Pose place{physics::V3(instance.pose.position), physics::Q4(instance.pose.rotation)};
        if (instance.parent == pita::kNothing) {
            packs.push_back(pack);
            space->setPlace(*pack->body, place);
        } else {
            Pack& holder = *made.at(instance.parent);
            auto there = place;
            const pita::Pack& on = holder.shared->data;
            if (!instance.parentFrame) there.position = seatOf(on, shared.data).value_or(place.position + physics::V3(on.moved));
            space->attach(*pack->body, *holder.frames.at(instance.parentFrame)->body, there);
            holder.children.push_back(pack);
        }
        made.push_back(pack);
    }
    for (size_t i = 0; i < objects.size(); i++) {
        const pita::InstanceObject& data = file.objects[i];
        if (!objects[i] && data.info && data.info->id == pita::kRtLevel) objects[i] = new Level(*this);
        if (!objects[i] && data.info) objects[i] = makeMessage(data.info->id);
        if (!objects[i] && data.info && data.instance == pita::kNothing) objects[i] = new Resource(*this, resource(data));
    }
    objects.push_back(engine_);
    std::vector<pita::Value> scratch;
    for (size_t i = 0; i < file.objects.size(); i++) {
        const pita::InstanceObject& data = file.objects[i];
        if (auto* func = as<Func>(objects[i].get())) {
            const std::string name = file.instances.at(data.instance).pack->name + " in the arena: " + what(data.info, data.behaviour);
            const auto layout = file.instances.at(data.instance).pack->layout;
            const auto& values = pita::matchFields(data.behaviour, data.values, scratch, setup.rules.overdrive(), {},
                                                   data.info->id, layout);
            Fields f(values, objects, name, data.speedLines);
            func->switchedOff = data.switchedOff;
            func->load(f);
            if (func->shared->made)
                if (const auto left = f.unused(); !left.empty()) throw FormatError(name + " leaves out " + std::string(left.front()));
        } else if (auto* message = as<Message>(objects[i].get())) {
            loadMessage(*message, data.values, objects, file.instances.front().pack->layout);
        } else if (auto* pack = as<Pack>(objects[i].get())) {
            Fields f(data.values, objects, "pack");
            if (pack->shared->data.layout == pita::Layout::Xbox) pack->whenDestroyed = f.messages(0x84);
            else {
                if (!f.messages(0x44).empty()) throw FormatError(pack->shared->data.name + ": unresolved pack messages");
                // SLES 194220: index four scales the root's soft body. Both
                // cashbag batches send a single immediate message to themselves.
                const auto entry = std::ranges::find(data.values, 0x48, &pita::Value::offset);
                if (entry == data.values.end()) throw FormatError("missing pack message list");
                const auto& list = std::get<pita::References>(entry->data);
                if (!list.empty()) {
                    const auto& command = file.objects.at(list.front());
                    if (list.size() != 1 || !command.info || command.info->id != kSetScalar)
                        throw FormatError(pack->shared->data.name + ": unresolved pack messages");
                    Fields scale(command.values, objects, "pack scale");
                    if (scale.reference(0x08) != pack || scale.half(0x0c) || scale.byte(0x0e) || scale.word(0x10) != 4)
                        throw FormatError(pack->shared->data.name + ": unsupported pack scale");
                    space->softBodies().force(*pack->root().body).scale(scale.vector(0x14));
                }
            }
        }
    }
    // What the Xbox's pack has beside the later one's functions. Their halves in the arena hold nothing but empty lists there
    for (const Ref<Func>& func : extra) {
        const std::vector<pita::Value> none = pita::emptyValues(*func->shared->data);
        Fields f(none, objects, func->shared->name);
        func->load(f);
        func->switchedOff = func->shared->use == SharedFunc::Use::AddedAsleep;
    }
    for (const Ref<Func>& func : extra) func->loaded();
    for (const Ref<Object>& object : objects)
        if (auto* func = as<Func>(object.get())) func->loaded();
    return objects;
}

// HD's batch of the runner that leaps out of Violet's car has nobody in it. The Xbox's and the PS2's have the driver, 1/32 above the root
// (dwMeganRunner.drl); HD has the same figure with the same functions in the car
static void putDriverIn(pita::Level& runner, const pita::Level& car) {
    const auto driver = std::ranges::find_if(car.instances, [](const pita::Instance& i) { return sameText(i.pack->name, "dwSkullyAnim0"); });
    if (driver == car.instances.end()) throw FormatError("no driver in the car");
    const uint32_t from = driver->firstObject, to = static_cast<uint32_t>(runner.objects.size());
    const auto count = static_cast<uint32_t>(1 + 2 * driver->pack->frames.size() + driver->pack->functions.size());
    const auto moved = [&](uint32_t& index) { index = index >= from && index - from < count ? index - from + to : pita::kNothing; };
    for (uint32_t i = 0; i < count; i++) {
        pita::InstanceObject object = car.objects.at(from + i);
        object.instance = static_cast<uint32_t>(runner.instances.size());
        for (pita::Value& value : object.values) {
            if (auto* one = std::get_if<pita::Reference>(&value.data)) moved(one->index);
            if (auto* all = std::get_if<pita::References>(&value.data))
                for (uint32_t& index : *all) moved(index);
        }
        runner.objects.push_back(std::move(object));
    }
    runner.instances.push_back(*driver);
    pita::Instance& own = runner.instances.back();
    own.firstObject = to, own.parent = 0, own.parentFrame = 0;
    own.pose = {{0, 0, 0.03125f}, {1, 0, 0, 0}};
}

const pita::Level* World::batch(std::string_view name) {
    const std::string key = lowerText(name);
    auto it = batches_.find(key);
    if (it == batches_.end()) {
        auto read = data_.batch(key, setup.rules.overdrive());
        for (const auto& made : pita::madeBatches()) {
            if (read || !sameText(made.name, key)) continue;
            read = data_.batch(made.from, setup.rules.overdrive());
            if (!read) break;
            const auto& like = *read->instances.front().pack;
            const auto bytes = data_.file("rtd/" + like.name + ".drp");
            if (!bytes) throw FormatError("missing blast " + like.name);
            auto copy = std::make_shared<pita::Pack>(pita::readPack(*bytes, like.layout));
            copy->name = made.pack;
            read->instances.front().pack = copy.get();
            madePacks_.push_back(std::move(copy));
        }
        if (read && sameText(name, "dwMeganRunner") && read->instances.size() == 1)
            if (const auto car = data_.batch("jh_violet", setup.rules.overdrive())) putDriverIn(*read, *car);
        if (read)
            for (pita::Instance& instance : read->instances) instance.pack = &packForRules(*instance.pack);
        it = batches_.emplace(key, read ? std::make_unique<pita::Level>(std::move(*read)) : nullptr).first;
    }
    return it->second.get();
}

Ref<Pack> World::makeBatch(std::string_view name) {
    const pita::Level* file = batch(name);
    if (!file) return {};
    std::vector<Ref<Pack>> packs;
    make(*file, packs);
    if (packs.empty()) return {};
    if (onBatch) onBatch(name, *packs.front());
    return packs.front();
}

void World::load(std::string_view name) {
    const std::string file = "rtd\\" + lowerText(name) + ".drl";
    const auto bytes = data_.file(file);
    if (!bytes) throw FormatError("there is no level " + std::string(name));
    if (levelFile_) throw std::logic_error("a world is for one level");
    space->adjustBody = setup.rules.overdrive() ? overdriveBody : xboxBody;
    const auto readArena = setup.rules.overdrive() ? pita::readOverdriveArena : pita::readLevel;
    levelFile_ = std::make_unique<pita::Level>(readArena(*bytes, data_.packs()));
    for (pita::Instance& instance : levelFile_->instances) instance.pack = &packForRules(*instance.pack);
    std::vector<Ref<Pack>> packs;
    const std::vector<Ref<Object>> objects = make(*levelFile_, packs);
    for (const auto& pack : packs) matchRoutes(*pack, setup.rules.overdrive());
    auto* made = as<Level>(objects.at(0).get());
    if (!made) throw FormatError(std::string(name) + " is no level");
    Fields f(levelFile_->objects[0].values, objects, "level");
    made->name = f.text(0x0c);
    made->atStart = f.messages(0x10);
    made->atIntro = f.messages(0x14);
    made->packs = std::move(packs);
    for (const pita::LevelRecord& r : levelFile_->objects[0].levelRecords)
        if (auto* pack = as<Pack>(objects.at(r.reference).get()))
            made->along.push_back({pack, r.bytes[0], r.bytes[1], {std::bit_cast<float>(r.words[0]), std::bit_cast<float>(r.words[1]), std::bit_cast<float>(r.words[2])}});
    const pita::LevelSettings settings = pita::levelSettings(*levelFile_);
    made->middle = physics::V3(settings.middle);
    made->half = physics::V3(settings.half);
    made->gravity = physics::V3(settings.gravity);
    made->openingFrom = physics::V3(settings.openingFrom.value_or(pita::Vec3{-64, 0, 128}));  // 0x2b28d0
    up_ = -made->gravity;
    normalize(up_);
    for (size_t m = 0; m < pita::kGameModes; m++) {
        for (const uint32_t index : settings.without[m]) made->without[m].push_back(objects.at(index));
        for (const uint32_t index : settings.silent[m]) made->silent[m].push_back(objects.at(index));
    }
    loaded_ = made;
}

}  // namespace rerun::world

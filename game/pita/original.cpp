#include "pita/original.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>

#include "io/number.h"
#include "io/text.h"
#include "match_memory.h"
#include "pita/overdrive.h"

namespace rerun::pita {
namespace {

// A pack and its lines:
//   root PLACE VALUE               of the pack
//   CLASS#N PLACE VALUE            of the pack's Nth function of that class
//   -CLASS#N                       the Xbox's pack has no such function
//   $NAME WORDS                    a sound that only the Xbox's names, and how it is heard (+14)
//   frame N WORDS                  mass, inertia, gravity, damping, spring and gain of the pack's Nth frame
//   joint N K,F,G,H,S              how it moves: kind, flags, flags2, follows, signal
//   turn N WORDS                   how it stands in its parent. What is drawn on it and what hangs on it stay where they were
//   stands N WORDS                 where and how it stands in its parent, and all on it with it
//   ends N WORDS                   least and most angle about x, y, z
//   box N K,A WORDS                the box with which it grows and bends, in place of its picture's: kind and axis; middle, half
//   still N K,F,G,H,S              a frame that only the later pack has: it weighs next to nothing and moves like this
//   shape N K,M,P,T,F WORDS LIST   a shape on that frame, instead of the later ones: kind, material, priority, type, flags; radius, line, points; messages
//   noshapes                       it has none
//   +CLASS#N AT PLACE VALUE; ...   only the Xbox's has it, behind AT others; AT off: and it is switched off at first
// A place is a field's name, or + and the offset in hex. Values: w words, each a number or x and its bits, *N for N zeros; b one byte; i, f numbers;
// v numbers of a vector; t yes or no; s a text; r one object; l a list of messages in (). A message is its class and its places with their values.
// Objects: - none, E the engine, P the pack, CLASS#N a function, $NAME a sound, T the weapon's picture.
struct Row {
    std::string_view pack, lines;
};
constexpr Row kRows[] = {
#include "pita/original_packs.inc"
};

// Blasts that the later versions lack, and the ones of theirs that are changed into them
struct Blast {
    std::string_view name, from;
};
constexpr Blast kBlasts[] = {
    {"jh_ExplosionTnt", "dw_ExplosionMortar"}, {"jh_ExplosionTntShack", "dw_ExplosionNuclear"}, {"dp_ExplosionSpring", "dw_ExplosionMortar"}};

struct Reader {
    Pack& pack;
    std::string_view text;
    std::unordered_map<std::string_view, uint32_t> made;  // functions that only the Xbox's pack has, by their name there

    [[noreturn]] void wrong(const std::string& what) const { throw FormatError("original values of " + pack.name + ": " + what); }
    void blanks() {
        while (!text.empty() && (text[0] == ' ' || text[0] == '\n')) text.remove_prefix(1);
    }
    std::string_view word(std::string_view ends = " \n;)") {
        blanks();
        const size_t n = std::min(text.find_first_of(ends), text.size());
        const std::string_view out = text.substr(0, n);
        text.remove_prefix(n);
        return out;
    }
    bool take(char c) {
        blanks();
        if (text.empty() || text[0] != c) return false;
        text.remove_prefix(1);
        return true;
    }
    template <typename T>
    T number(std::string_view from, int base = 10) const {
        T out{};
        std::from_chars_result r{};
        if constexpr (std::is_floating_point_v<T>) r = readFloat(from.data(), from.data() + from.size(), out);
        else r = std::from_chars(from.data(), from.data() + from.size(), out, base);
        if (r.ec != std::errc{} || r.ptr != from.data() + from.size()) wrong("no number " + std::string(from));
        return out;
    }

    // The Nth function of a class, in the order of the file. Places for things on a car are told apart by what they are for
    uint32_t function(std::string_view name) const {
        if (const auto one = made.find(name); one != made.end()) return one->second;
        const size_t cut = name.find('#');
        const std::string_view type = name.substr(0, cut);
        size_t left = number<size_t>(name.substr(cut + 1));
        for (uint32_t i = 0; i < pack.engine; i++) {
            const Object& object = pack.objects[i];
            if (!object.info || !isA(*object.info, kSharedFunc)) continue;
            std::string_view own = object.behaviour ? object.behaviour->name : object.info->name;
            if (own.starts_with("l1_")) own.remove_prefix(3);
            if (own != type) continue;
            if (left-- == 0) return i;
        }
        return kNothing;
    }
    // The picture of a weapon (+54), which the later launcher has too
    uint32_t sign() const {
        for (uint32_t i = 0; i < pack.engine; i++)
            for (const Value& v : pack.objects[i].values)
                if (const auto* at = std::get_if<Reference>(&v.data); at && v.name.empty() && v.offset == 0x54 && at->index < pack.engine) return at->index;
        return kNothing;
    }
    uint32_t object(std::string_view name) const {
        if (name == "-") return kNothing;
        if (name == "P") return pack.root;
        if (name == "E") return pack.engine;
        if (name == "T") return sign();
        if (name[0] != '$') return function(name);
        for (uint32_t i = 0; i < pack.objects.size(); i++) {
            const Object& one = pack.objects[i];
            if (one.info && one.info->id == kSound && sameText(baseName(one.text(0x30)), name.substr(1))) return i;
        }
        return kNothing;
    }

    std::vector<uint8_t> words() {
        std::vector<uint8_t> out;
        const auto put = [&](uint32_t bits) {
            for (int i = 0; i < 4; i++) out.push_back(static_cast<uint8_t>(bits >> 8 * i));
        };
        std::string_view all = word();
        while (!all.empty()) {
            const size_t n = std::min(all.find(','), all.size());
            const std::string_view one = all.substr(0, n);
            all.remove_prefix(std::min(n + 1, all.size()));
            if (one[0] == '*') out.resize(out.size() + 4 * number<size_t>(one.substr(1)));
            else if (one[0] == 'x') put(number<uint32_t>(one.substr(1), 16));
            else put(std::bit_cast<uint32_t>(number<float>(one)));
        }
        return out;
    }
    std::string quoted() {
        if (!take('"')) wrong("no text");
        const size_t n = text.find('"');
        std::string out(text.substr(0, n));
        text.remove_prefix(n + 1);
        return out;
    }

    std::vector<float> floats() {
        const std::vector<uint8_t> bytes = words();
        std::vector<float> out(bytes.size() / 4);
        std::memcpy(out.data(), bytes.data(), bytes.size());
        return out;
    }

    // A message that has nobody to go to stays away
    std::optional<uint32_t> message() {
        Object out;
        out.info = findClass(number<uint32_t>(word(), 16));
        bool lost = false;
        while (!take(')')) {
            Value v = value();
            if (const auto* reference = std::get_if<Reference>(&v.data)) lost |= reference->index == kNothing;
            out.values.push_back(std::move(v));
        }
        if (lost) return std::nullopt;
        pack.objects.push_back(std::move(out));
        return static_cast<uint32_t>(pack.objects.size() - 1);
    }

    void bytes(std::span<uint8_t> into) {
        std::string_view all = word();
        for (uint8_t& one : into) {
            const size_t n = std::min(all.find(','), all.size());
            one = number<uint8_t>(all.substr(0, n));
            all.remove_prefix(std::min(n + 1, all.size()));
        }
    }

    References messages() {
        References list;
        while (take('('))
            if (const auto one = message()) list.push_back(*one);
        return list;
    }

    Value value(const BehaviourClass* behaviour = nullptr) {
        Value out;
        const std::string_view at = word();
        if (at.starts_with('+')) out.offset = number<uint16_t>(at.substr(1), 16);
        else {
            if (!behaviour) wrong("no class for " + std::string(at));
            const auto field = std::ranges::find(behaviour->fields, at, &BehaviourField::name);
            if (field == behaviour->fields.end()) wrong("no field " + std::string(at));
            out.name = field->name, out.offset = field->offset;
        }
        blanks();
        const char kind = text.empty() ? '?' : text[0];
        text.remove_prefix(1);
        const auto numbers = [&]<size_t N>(std::array<float, N>& into) {
            std::string_view all = word();
            for (float& f : into) {
                const size_t n = std::min(all.find(','), all.size());
                f = number<float>(all.substr(0, n));
                all.remove_prefix(std::min(n + 1, all.size()));
            }
        };
        switch (kind) {
            case 'w': out.data = words(); break;
            case 'b': out.data = std::vector<uint8_t>{number<uint8_t>(word(), 16)}; break;
            case 'i': out.data = number<int32_t>(word()); break;
            case 'f': out.data = number<float>(word()); break;
            case 't': out.data = word() == "yes"; break;
            case 's': out.data = quoted(); break;
            case 'r': out.data = Reference{object(word())}; break;
            case 'v': {
                std::array<float, 3> all{};
                numbers(all);
                out.data = Vec3{all[0], all[1], all[2]};
                break;
            }
            case 'p': {
                std::array<float, 2> all{};
                numbers(all);
                out.data = all;
                break;
            }
            case 'l': out.data = messages(); break;
            default: wrong("no value at " + std::string(at));
        }
        return out;
    }
};

// Into a block of bytes only the part that the value has; anything else as a whole
void put(std::vector<Value>& values, const Value& own) {
    for (Value& v : values) {
        const auto* part = std::get_if<std::vector<uint8_t>>(&own.data);
        if (own.name.empty() && part) {
            auto* block = v.name.empty() ? std::get_if<std::vector<uint8_t>>(&v.data) : nullptr;
            if (!block || own.offset < v.offset || own.offset + part->size() > v.offset + block->size()) continue;
            std::ranges::copy(*part, block->begin() + (own.offset - v.offset));
            return;
        }
        if (v.name != own.name || (own.name.empty() && v.offset != own.offset)) continue;
        v.data = own.data;
        return;
    }
    throw FormatError("original values: nothing at " + (own.name.empty() ? std::to_string(own.offset) : std::string(own.name)));
}

// The later cars' roots lie elsewhere in the car. Their contacts and mounts get the Xbox's places (world/match_body.cpp, the table), so what is drawn on
// the root, and what else hangs there, goes along: how much further back the later file has it
struct Moved {
    std::string_view xbox, car;
    Vec3 by;
};
constexpr Moved kMoved[] = {
    {"rhBT", "jhBTBruno", {.0138f, .006f, -.248f}}, {"rhShtumpy", "jhSinder", {0, 0, -.0625f}}, {"rhDominique", "jhDominique", {0, 0, .3125f}},
    {"rhFowlMouth", "jhFowlMouth", {.1f, 0, 0}}, {"rhKungPow", "jhFlemming", {0, 0, .58865f}}, {"rhChuck", "jhWhackAngus", {0, -.0041f, 0}},
    {"rhRodzilla", "jhTWrecks", {.5f, 0, .09375f}}, {"rhWackula", "jhCountEarl", {-.5f, 0, .25f}}, {"rhBrain", "jhBrain", {.3125f, 0, 0}},
    {"rhSkully", "jhViolet", {0, 0, .21875f}}};

void move(Pack& pack, const Vec3& by) {
    const auto add = [&](Vec3& to) { to = to + by; };
    pack.moved = by;
    for (Object& object : pack.objects) {
        if (object.mesh) {
            const Mesh* const old = object.mesh.get();
            auto own = std::make_shared<Mesh>(*old);
            for (Vertex& v : own->vertices)
                if (!v.frame) add(v.position);
            for (MeshOutline& outline : own->outlines)
                for (size_t i = 0; i < std::min<size_t>(outline.positions.size(), outline.frameCounts.empty() ? outline.positions.size() : outline.frameCounts.front()); i++)
                    add(outline.positions[i]);
            std::ranges::replace(pack.meshes, old, static_cast<const Mesh*>(own.get()));
            if (pack.mesh == old) pack.mesh = own.get();
            object.mesh = std::move(own);
        }
        if (!object.info || !isA(*object.info, kSharedFunc)) continue;
        if (pack.later && object.info->name == "l1_rtf_mount") continue;  // each has its own: world/match_body.cpp, overdriveMount
        for (Value& value : object.values) {  // +c its place, +28 its frame
            auto* block = value.name.empty() && value.offset == 0x0c ? std::get_if<std::vector<uint8_t>>(&value.data) : nullptr;
            if (!block || block->size() < 30 || (*block)[28] || (*block)[29]) continue;
            for (size_t i = 0; i < 3; i++) {
                float at;
                std::memcpy(&at, block->data() + 4 * i, 4);
                at += by[i];
                std::memcpy(block->data() + 4 * i, &at, 4);
            }
        }
    }
    for (Frame& frame : pack.frames)
        if (frame.parent == 0) add(frame.rest.position);
    if (!pack.later) return;
    Object& root = pack.objects.at(pack.frames.front().object);  // the box that it bends in, too
    Vec3 middle{root.number(0x90), root.number(0x94), root.number(0x98)};
    add(middle);
    std::vector<uint8_t> size(6 * sizeof(float));
    const float all[]{middle[0], middle[1], middle[2], root.number(0x9c), root.number(0xa0), root.number(0xa4)};
    std::memcpy(size.data(), all, size.size());
    put(root.values, {.offset = 0x90, .data = std::move(size)});
}

// A later frame gets the Xbox's axes. Its functions have the Xbox's places from the table
void turn(Pack& pack, uint32_t at, const Quat& to) {
    Frame& frame = pack.frames.at(at);
    const Quat& from = frame.rest.rotation;
    const auto times = [](const Quat& a, const Quat& b) {
        return Quat{a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3], a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2],
                    a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1], a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0]};
    };
    const Quat back = times({to[0], -to[1], -to[2], -to[3]}, from);  // from the old axes to the new ones
    const Transform by = Transform::from({}, back);
    const auto turned = [&](const Vec3& v) { return by.turn(v); };
    for (Object& object : pack.objects) {
        if (!object.mesh) continue;
        const Mesh* const old = object.mesh.get();
        auto own = std::make_shared<Mesh>(*old);
        for (Vertex& v : own->vertices) {
            if (v.frame != at) continue;
            v.position = turned(v.position);
            const Vec3 normal = turned({static_cast<float>(v.normal[0]), static_cast<float>(v.normal[1]), static_cast<float>(v.normal[2])});
            for (size_t i = 0; i < 3; i++) v.normal[i] = static_cast<int16_t>(std::lround(std::clamp(normal[i], -32767.0f, 32767.0f)));
        }
        for (MeshOutline& outline : own->outlines) {
            size_t first = 0;
            for (size_t f = 0; f < outline.frameCounts.size(); first += outline.frameCounts[f++])
                if (f == at)
                    for (size_t i = first; i < std::min<size_t>(outline.positions.size(), first + outline.frameCounts[f]); i++) outline.positions[i] = turned(outline.positions[i]);
        }
        std::ranges::replace(pack.meshes, old, static_cast<const Mesh*>(own.get()));
        if (pack.mesh == old) pack.mesh = own.get();
        object.mesh = std::move(own);
    }
    for (Frame& child : pack.frames)
        if (child.parent == at) child.rest.position = turned(child.rest.position), child.rest.rotation = times(back, child.rest.rotation);
    frame.rest.rotation = to;
}

// The other way round: what an Xbox pack gets under the later rules. The later flag has legs and two larger balls (PS2 and HD rhaiFlag); the bed of
// T. Wrecks' truck slides down less far, Flemming's middle is that of his box, two cars carry the flag at another place, Violet's ball
// leaves from one, and three steering wheels, on which the driver's hands lie, stand otherwise
constexpr Row kLater[] = {
    {"rhaiflag", R"~(-rtf_car#0
-jh_MetadataFlagger#0
+rtf_biped#0 392 +44 w12,2,0.5,1,0,1,0.5,1,1,1,0.5,-0.5,1,0,0.75,0.200000003,1,0.25,0.125,1,xff00; +98 r-; +9c r-; +a0 r-; +a4 l; +34 w8,24,0; +8 s"Walker"; +c w*3,1,*3,x80000000,xa
root +2c w3
root +3e b43
frame 0 w712,493.288116,493.288116,493.288116,1,0,4,11
rtf_ai#0 +34 w2
rtf_ai#0 +38 w0.5
rtf_ai#0 +3c w0.25
shape 0 0,4,60,0,128 w3,*3,1.75 l
shape 0 0,6,55,3,136 w1.25,*3,-0.675000012 l)~"},
    {"rhkungpow", "root +38 w0"},
    {"rhskully", "rh_flagHandler#0 +c w-1.60125005,-0.568749964,0.526749969\ndwTennisThrower#0 +c w2.01250005,0.251562506,-0.153125018\n"
                 "stands 1 w-0.262500018,0,0.984375,0.707106769,0,-0.707106769,0"},
    {"rhdominique", "rh_flagHandler#0 +c w-0.540000021,0.674999952,0.125\nstands 1 w0.316000015,0.446799994,0.09375,0.850650787,0,-0.525731087,0"},
    {"rhfowlmouth", "stands 1 w0.216056868,0.290283203,0.33984375,0.819152057,0,-0.573576391,0"},
    {"rhrodzilla", "ends 5 w-3.14159274,3.14159274,-3.14159274,3.14159274,-0.225,0.25"},
};

const auto& rows() {
    static const auto all = [] {
        const OutsideMatch outside;
        std::unordered_map<std::string_view, std::string_view> out;
        for (const Row& row : kRows) out.emplace(row.pack, row.lines);
        return out;
    }();
    return all;
}

}  // namespace

void original(const Pack& pack, uint32_t object, std::vector<Value>& values) {
    for (const auto& [index, value] : pack.originals)
        if (index == object) put(values, value);
}

namespace {

Value emptyValue(const BehaviourField& field) {
    Value out{field.name, field.offset, Reference{}};
    switch (field.kind) {
        case BehaviourKind::Int: case BehaviourKind::Byte: out.data = int32_t{}; break;
        case BehaviourKind::Float: out.data = 0.0f; break;
        case BehaviourKind::Vec3: out.data = Vec3{}; break;
        case BehaviourKind::Messages: out.data = References{}; break;
        case BehaviourKind::Bool: out.data = false; break;
        case BehaviourKind::Text: case BehaviourKind::PackName: out.data = std::string{}; break;
        case BehaviourKind::FloatPair: out.data = std::array<float, 2>{}; break;
        case BehaviourKind::Texture: case BehaviourKind::Sound: case BehaviourKind::Reference: break;
    }
    return out;
}

Value emptyValue(const RawField& field) {
    Value out{{}, static_cast<uint16_t>(field.offset()), Reference{}};
    switch (static_cast<RawKind>(field.kind & 7)) {
        case RawKind::References: case RawKind::WeakReferences: out.data = References{}; break;
        case RawKind::Bytes: out.data = std::vector<uint8_t>(1); break;
        case RawKind::Words: out.data = std::vector<uint8_t>(size_t{4} * (field.kind >> 3)); break;
        case RawKind::Text: out.data = std::string{}; break;
        case RawKind::Reference: break;
    }
    return out;
}

}  // namespace

std::vector<Value> emptyValues(const Object& function) {
    std::vector<Value> out;
    if (function.behaviour) {
        for (const BehaviourField& field : function.behaviour->fields)
            if (!field.shared) out.push_back(emptyValue(field));
    } else if (const ClassInfo* own = findClass(function.info->name.substr(3))) {  // without l1_
        for (const RawField& field : own->fields) out.push_back(emptyValue(field));
    }
    return out;
}

std::string_view originalSource(std::string_view batch) {
    const auto it = std::ranges::find_if(kBlasts, [&](const Blast& one) { return sameText(one.name, batch); });
    return it == std::end(kBlasts) ? std::string_view{} : it->from;
}

bool hasOriginal(const Pack& pack) { return pack.layout != Layout::Xbox && !pack.original && rows().contains(lowerText(pack.name)); }

std::string_view laterCar(std::string_view xbox) {
    for (const Moved& one : kMoved)
        if (sameText(one.xbox, xbox)) return one.car;
    return {};
}

static void change(Pack& pack, std::string_view lines);

void makeOriginal(Pack& pack) {
    if (pack.layout == Layout::Xbox || pack.original) return;
    pack.original = true;
    for (const Moved& one : kMoved)
        if (sameText(one.car, pack.name)) move(pack, one.by);
    if (const auto row = rows().find(lowerText(pack.name)); row != rows().end()) change(pack, row->second);
    // Their steering wheels, the other way round
    static constexpr Row kWheels[] = {
        {"jhviolet", "stands 1 w-0.300000012,0,1.375,0.707106769,0,-0.707106769,0"},
        {"jhdominique", "stands 1 w0.25,0.372999996,0.352999985,0.850650847,0,-0.525731146,0"},
        {"jhfowlmouth", "stands 1 w0.316056877,0.25904426,0.361687779,0.707106769,0,-0.707106769,0"},
    };
    for (const Row& row : kWheels)
        if (sameText(row.pack, pack.name)) change(pack, row.lines);
}

static const Row* laterRow(const Pack& pack) {
    if (pack.layout != Layout::Xbox || pack.later) return nullptr;
    const auto row = std::ranges::find_if(kLater, [&](const Row& one) { return sameText(one.pack, pack.name); });
    return row == std::end(kLater) ? nullptr : &*row;
}

// Its body is the later car's (world/match_body.cpp), so its picture and what hangs on it go the way back
static const Moved* laterPlace(const Pack& pack) {
    if (pack.layout != Layout::Xbox || pack.later) return nullptr;
    const auto it = std::ranges::find_if(kMoved, [&](const Moved& one) { return sameText(one.xbox, pack.name); });
    return it == std::end(kMoved) ? nullptr : &*it;
}

bool hasLater(const Pack& pack) { return laterRow(pack) || laterPlace(pack); }

void makeLater(Pack& pack) {
    const Row* row = laterRow(pack);
    const Moved* place = laterPlace(pack);
    if (!row && !place) return;
    pack.later = true;
    if (place) move(pack, place->by * -1.0f);
    if (row) change(pack, row->lines);
}

static void change(Pack& pack, std::string_view lines) {
    pack.keepEngine();
    Reader in{pack, lines, {}};
    // The sounds and added functions first: messages may name any of them
    for (size_t at = 0; at != std::string_view::npos && at < lines.size(); at = lines.find('\n', at)) {
        if (lines[at] == '\n') at++;
        const std::string_view name = lines.substr(at + 1, lines.find(' ', at) - at - 1);
        if (lines[at] == '$') {
            Reader how{pack, lines.substr(at + name.size() + 3), {}};
            Object sound;
            sound.info = findClass(uint32_t{kSound});
            sound.values.push_back({{}, 0x14, how.words()});
            sound.values.push_back({{}, 0x30, std::string(name)});
            pack.objects.push_back(std::move(sound));
        }
        if (lines[at] != '+') continue;
        if (in.function(name) != kNothing) continue;  // one of the later files lacks it, this one has it
        const std::string_view type = name.substr(0, name.find('#'));
        Object own;
        own.behaviour = findBehaviour(type);
        own.info = own.behaviour ? findClass(own.behaviour->sharedClass) : findClass("l1_" + std::string(type));
        if (!own.info) in.wrong("no class " + std::string(type));
        pack.objects.push_back(std::move(own));
        in.made.emplace(name, static_cast<uint32_t>(pack.objects.size() - 1));
    }
    for (in.blanks(); !in.text.empty(); in.blanks()) {
        if (in.take('$')) {
            in.word(), in.word();
            continue;
        }
        if (in.take('-')) {
            if (const uint32_t index = in.function(in.word()); index != kNothing) pack.dropped.push_back(index);
            continue;
        }
        if (in.take('+')) {
            const std::string_view name = in.word();
            const auto at = in.number<size_t>(in.word());
            const auto made = in.made.find(name);
            in.blanks();
            const bool asleep = in.text.starts_with("off ");
            if (asleep) in.word();
            if (made != in.made.end()) pack.added.push_back({made->second, at, asleep});
            const BehaviourClass* behaviour = findBehaviour(name.substr(0, name.find('#')));
            do {
                Value v = in.value(behaviour);
                if (made != in.made.end()) pack.objects[made->second].values.push_back(std::move(v));
            } while (in.take(';'));
            continue;
        }
        const std::string_view whose = in.word();
        if (whose == "frame") {
            Pack::OtherFrame own;
            own.frame = in.number<uint32_t>(in.word());
            in.take('w');
            const std::vector<float> all = in.floats();
            if (all.size() != own.numbers.size()) in.wrong("a frame has eight numbers");
            std::ranges::copy(all, own.numbers.begin());
            pack.otherFrames.push_back(own);
            continue;
        }
        if (whose == "joint" || whose == "still") {
            Pack::OtherJoint own;
            own.frame = in.number<uint32_t>(in.word());
            in.bytes(own.kind);
            pack.otherJoints.push_back(own);
            constexpr float kLeast = 0x1p-10f;
            if (whose == "still") pack.otherFrames.push_back({own.frame, {kLeast, kLeast, kLeast, kLeast}});
            continue;
        }
        if (whose == "stands") {
            Frame& frame = pack.frames.at(in.number<uint32_t>(in.word()));
            in.take('w');
            const std::vector<float> all = in.floats();
            if (all.size() != 7) in.wrong("a place has seven numbers");
            frame.rest = {{all[0], all[1], all[2]}, {all[3], all[4], all[5], all[6]}};
            continue;
        }
        if (whose == "turn" || whose == "ends") {
            const auto frame = in.number<uint32_t>(in.word());
            in.take('w');
            const std::vector<float> all = in.floats();
            if (all.size() != (whose == "turn" ? 4 : 6)) in.wrong("a turn has four numbers and ends have six");
            if (whose == "turn") {
                turn(pack, frame, {all[0], all[1], all[2], all[3]});
            } else {
                std::vector<uint8_t> bytes(6 * sizeof(float));
                std::memcpy(bytes.data(), all.data(), bytes.size());
                put(pack.objects.at(pack.frames.at(frame).object).values, {.offset = 0x70, .data = std::move(bytes)});
            }
            continue;
        }
        if (whose == "box") {
            const auto frame = in.number<uint32_t>(in.word());
            Object& object = pack.objects.at(pack.frames.at(frame).object);
            std::vector<uint8_t> form(3), size(6 * sizeof(float));
            in.bytes(std::span(form).first(2));
            in.take('w');
            const std::vector<float> all = in.floats();
            if (all.size() != 6) in.wrong("a box has six numbers");
            std::memcpy(size.data(), all.data(), size.size());
            form[2] = object.byte(0x30) & ~0x40;  // not the picture's
            put(object.values, {.offset = 0x2e, .data = std::move(form)});
            put(object.values, {.offset = 0x90, .data = std::move(size)});
            continue;
        }
        if (whose == "noshapes") {
            pack.noShapes = true;
            continue;
        }
        if (whose == "shape") {
            Pack::OtherShape own;
            own.frame = in.number<uint32_t>(in.word());
            in.bytes(own.kind);
            in.take('w');
            own.numbers = in.floats();
            in.take('l');
            own.messages = in.messages();
            own.object = static_cast<uint32_t>(pack.objects.size());  // whom the functions ask for its type and flags
            pack.objects.emplace_back().info = findClass(std::array{"cld_point", "cld_line", "cld_hull", "cld_plane"}.at(own.kind[0]));
            pack.objects.back().values.push_back({.offset = 0x0c, .data = std::vector<uint8_t>(own.kind.begin() + 1, own.kind.end())});
            if (!own.messages.empty()) pack.objects.back().values.push_back({.offset = 0x10, .data = own.messages});  // what a hard contact sends off
            pack.otherShapes.push_back(std::move(own));
            continue;
        }
        const uint32_t index = whose == "root" ? pack.root : in.function(whose);
        const Value v = in.value(index == kNothing || !pack.objects[index].behaviour ? nullptr : findBehaviour(pack.objects[index].behaviour->name));
        if (index == kNothing) in.wrong("no " + std::string(whose));
        if (index == pack.root) put(pack.objects[index].values, v);
        else pack.originals.emplace_back(index, v);
    }
}

}  // namespace rerun::pita

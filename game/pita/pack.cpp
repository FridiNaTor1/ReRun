#include "pita/pack.h"

#include "io/text.h"
#include "pita/gamecube.h"
#include "pita/object_reader.h"
#include "pita/pack_index.h"

namespace rerun::pita {

const std::array<uint8_t, 9> kMotionClasses{0x48, 0x4d, 0x4c, 0x4e, 0x4f, 0x4b, 0x47, 0x50, 0x49};

namespace {

template <typename Item, typename Read>
std::vector<Item> readArray(ByteReader& in, size_t itemSize, Read read) {
    std::vector<Item> out;
    if (!in.bit()) return out;
    const uint32_t count = in.count(itemSize);
    out.reserve(count);
    for (uint32_t i = 0; i < count; i++) out.push_back(read());
    return out;
}

// 0x11f2a0
std::unique_ptr<Mesh> readMesh(ByteReader& in, Layout layout) {
    const bool ownParts = layout == Layout::Xbox;
    auto mesh = std::make_unique<Mesh>();
    mesh->vertices = readArray<Vertex>(in, 24, [&] { return readVertex(in); });
    mesh->triangles = readArray<Triangle>(in, ownParts ? 8 : 6, [&] {
        Triangle t;
        for (uint16_t& c : t.corner) c = in.u16();
        t.part = ownParts ? in.u16() : 0;
        return t;
    });
    mesh->parts = readArray<MeshPart>(in, 36, [&] {
        MeshPart p;
        p.id = in.u16();
        p.flags = in.u16();
        for (uint32_t& u : p.unknown) u = in.u32();
        p.frameBegin = in.u32();
        p.frameEnd = in.u32();
        p.vertexBegin = in.u32();
        p.vertexEnd = in.u32();
        p.triangleBegin = in.u32();
        p.triangleEnd = in.u32();
        p.textures = readReferences(in);
        return p;
    });
    for (const MeshPart& part : mesh->parts) {
        if (part.triangleEnd > mesh->triangles.size() || part.vertexEnd > mesh->vertices.size())
            throw FormatError("mesh part outside its arrays");
        if (layout == Layout::GameCube)
            for (size_t i = part.vertexBegin; i < part.vertexEnd; ++i) mesh->vertices[i].part = static_cast<uint8_t>(&part - mesh->parts.data());
        if (ownParts) continue;  // its triangles say it themselves
        for (size_t i = part.triangleBegin; i < part.triangleEnd; ++i) mesh->triangles[i].part = part.id;
    }
    for (const Triangle& t : mesh->triangles)
        for (const uint16_t c : t.corner)
            if (c >= mesh->vertices.size()) throw FormatError("triangle without its vertices");
    const auto four = [&] {
        OutlineEdge e;
        for (uint16_t& i : e.index) i = in.u16();
        return e;
    };
    // PS2 and GameCube have the outline only. HD also carries the shadow geometry.
    for (size_t i = layout == Layout::Overdrive || layout == Layout::GameCube ? 1 : 0; i < mesh->outlines.size(); ++i) {
        MeshOutline& outline = mesh->outlines[i];
        outline.positions = readArray<Vec3>(in, 12, [&] { return readVec3(in); });
        outline.edges = readArray<OutlineEdge>(in, 8, four);
        outline.faces = readArray<OutlineEdge>(in, 8, four);
        outline.frameCounts = readArray<uint32_t>(in, 4, [&] { return in.u32(); });
        uint64_t counted = 0;
        for (const uint32_t count : outline.frameCounts) counted += count;
        if (counted != outline.positions.size()) throw FormatError("outline without its frames");
        for (const OutlineEdge& face : outline.faces)
            for (size_t k = 0; k < 3; ++k)
                if (!outline.positions.empty() && face.index[k] >= outline.positions.size()) throw FormatError("outline without its corners");
    }
    mesh->strip = readArray<uint16_t>(in, 2, [&] { return in.u16(); });
    return mesh;
}

// PS2 0x1c9400. In each position component bit zero is the sign.
// The second word is a signed 11/10/11 rotation vector.
CompactPose readCompactPose(ByteReader& in) {
    const auto component = [](uint32_t bits, unsigned shift) {
        if (!bits) return 0.0f;
        return std::bit_cast<float>((bits << 31) | (0x3b800000u + ((bits >> 1) << shift)));
    };
    const uint32_t p = in.u32(), r = in.u32();
    constexpr float unit = std::bit_cast<float>(0x3b490fdbu);
    return {{component(p & 2047, 17), component(p >> 11 & 1023, 18), component(p >> 21, 17)},
            {static_cast<float>(static_cast<int32_t>(r << 21) >> 21) * unit,
             static_cast<float>(static_cast<int32_t>(r << 11) >> 22) * (2 * unit),
             static_cast<float>(static_cast<int32_t>(r) >> 21) * unit}};
}

// Xbox 0x1d4280, PS2 0x1c9d30
std::unique_ptr<KeyFrames> readKeyFrames(ByteReader& in, Layout layout) {
    auto out = std::make_unique<KeyFrames>();
    out->frames = readArray<uint32_t>(in, 4, [&] { return in.u32(); });
    const uint32_t keys = in.count(4);
    for (uint32_t i = 0; i < keys; i++) {
        PoseKey key;
        key.time = in.f32();
        if (layout == Layout::Xbox) key.poses = readArray<FramePose>(in, 28, [&] { return readKeyPose(in); });
        else if (layout == Layout::GameCube) key.poses = readArray<FramePose>(in, 8, [&] { return readCubePose(in); });
        else key.compact = readArray<CompactPose>(in, 8, [&] { return readCompactPose(in); });
        out->keys.push_back(std::move(key));
    }
    return out;
}

// The later versions put new bits into two words of flags: how a frame bends with the one above it stands in front of its own flags, and what was
// bit 0 there says that a joint has ends (0x18f6f0 of the PS2's); a pack has a new bit 3. Here all of them are as on the Xbox. On the
// 2,500 frames and 437 packs that both discs have, the bits differ only where the thing itself was changed.
void sortFlags(Object& object) {
    const auto at = [&](uint16_t offset) -> uint8_t* {
        for (Value& v : object.values) {
            auto* words = v.name.empty() ? std::get_if<std::vector<uint8_t>>(&v.data) : nullptr;
            if (words && offset >= v.offset && offset + size_t{2} <= v.offset + words->size()) return words->data() + (offset - v.offset);
        }
        throw FormatError("object without its flags");
    };
    if (object.info->id == kSharedFrame) {
        constexpr unsigned kHasEnds = 4, kNoEnds = 0x10;
        uint8_t* const b = at(0x30);
        unsigned flags = b[0] | unsigned{b[1]} << 8;
        if (!(flags & kHasEnds)) flags |= kNoEnds;
        b[0] = static_cast<uint8_t>((flags & ~kHasEnds) >> 2), b[1] = flags & 3;
    } else if (object.info->id == kSharedPack) {
        uint8_t* const b = at(0x46);
        const unsigned flags = b[0] | unsigned{b[1]} << 8;
        b[0] = static_cast<uint8_t>((flags & 7) | (flags >> 1 & 0xf8)), b[1] = 0;
    }
}

void readObject(ByteReader& in, Object& object, Layout layout, std::vector<CutPlace>* cut, bool bare) {
    // What a GameCube pack brings itself (pita/gamecube.h)
    const auto cuttable = [&](const auto& read) {
        CutPlace place{in.at()};
        auto out = bare ? decltype(read())(new std::remove_reference_t<decltype(*read())>) : read();
        if (bare) in.setBitPlace(in.u16());
        place.end = in.at(), place.bits = static_cast<uint16_t>(in.bitPlace());
        if (cut) cut->push_back(place);
        return out;
    };
    readFields(in, *object.info, object.values, layout);
    if (layout == Layout::Overdrive || layout == Layout::HD) sortFlags(object);
    if (object.info->id == kMesh) {
        object.mesh = cuttable([&] { return readMesh(in, layout); });
        object.mesh->flags = object.word(0x08);
        for (uint16_t i = 0; i < 4; i++) object.mesh->outlineColour[i] = object.byte(static_cast<uint16_t>(0x0c + i));
        object.mesh->outlineScale = object.number(0x10);
        object.mesh->filmTime = object.number(0x1c);
        object.mesh->opacity = object.word(0x20);
    }
    if (!isA(*object.info, kSharedFunc)) return;
    if (object.behaviour) readBehaviourFields(in, *object.behaviour, true, object.values);
    if (object.info->id == kSharedKeyFrame) object.keyFrames = cuttable([&] { return readKeyFrames(in, layout); });
    if (object.info->id == kSharedFactory) {
        const uint8_t count = in.u8();
        for (uint8_t i = 0; i < count; i++) object.factoryPacks.push_back(in.zstring());
    }
}

Frame readFrame(const Object& object, uint32_t index) {
    // l1_frame's words start at +14: mass, inertia, radius, then bytes at +28, the rest position at +34 and rotation at +40
    Frame out;
    out.object = index;
    out.name = object.text(0x10);
    out.mass = object.number(0x14);
    out.parent = object.byte(0x29);
    out.motion = object.byte(0x2d);
    out.flags = object.byte(0x30);
    if (out.motion >= kMotionClasses.size()) throw FormatError("frame with an unknown kind of motion");
    for (uint16_t i = 0; i < 3; i++) out.rest.position[i] = object.number(static_cast<uint16_t>(0x34 + 4 * i));
    for (uint16_t i = 0; i < 4; i++) out.rest.rotation[i] = object.number(static_cast<uint16_t>(0x40 + 4 * i));
    return out;
}

const Bytes wordsAt(const Object& object, uint16_t offset, size_t size) {
    for (const Value& v : object.values) {
        const auto* words = v.name.empty() ? std::get_if<std::vector<uint8_t>>(&v.data) : nullptr;
        if (words && offset >= v.offset && offset + size <= v.offset + words->size()) return Bytes(*words).subspan(offset - v.offset, size);
    }
    throw FormatError("object without the field at " + std::to_string(offset));
}

}  // namespace

const Value* Object::find(uint16_t offset) const {
    for (const Value& v : values)
        if (v.name.empty() && v.offset == offset) return &v;
    return nullptr;
}

const Value* Object::find(std::string_view field) const {
    for (const Value& v : values)
        if (v.name == field) return &v;
    return nullptr;
}

uint32_t Object::word(uint16_t offset) const { return le32(wordsAt(*this, offset, 4).data()); }
float Object::number(uint16_t offset) const { return leFloat(wordsAt(*this, offset, 4).data()); }
uint8_t Object::byte(uint16_t offset) const { return wordsAt(*this, offset, 1)[0]; }

const std::string& Object::text(uint16_t offset) const {
    const Value* v = find(offset);
    if (!v || !std::holds_alternative<std::string>(v->data)) throw FormatError("object without a text at " + std::to_string(offset));
    return std::get<std::string>(v->data);
}

const References& Object::references(uint16_t offset) const {
    const Value* v = find(offset);
    if (!v || !std::holds_alternative<References>(v->data)) throw FormatError("object without a list at " + std::to_string(offset));
    return std::get<References>(v->data);
}

namespace {

// Everything of the file but the lists that follow from it. `cut`: the places of the shapes' and poses' own data are noted there; `bare`: they were taken out
Pack readObjects(Bytes file, Layout layout, std::vector<CutPlace>* cut, bool bare) {
    ByteReader in(file);
    Pack out;
    const auto header = readPackHeader(in);
    out.layout = layout == Layout::GameCube ? Layout::Xbox : layout;
    out.version = header.version;
    out.flags = header.flags;

    for (uint32_t i = 0; i < header.objects; i++) {
        auto entry = readPackEntry(in);
        Object object;
        object.name = std::move(entry.name);
        switch (entry.storage) {
            case Storage::Empty: break;
            case Storage::ByClass:
                object.info = findClass(entry.id);
                if (!object.info) throw FormatError("pack with an object of class " + std::to_string(entry.id));
                break;
            case Storage::External: break;
            case Storage::Behaviour: {
                std::string_view name = object.name;
                const bool shared = name.starts_with("l1_");
                if (shared) name.remove_prefix(3);
                object.behaviour = layout == Layout::Xbox ? findBehaviour(name) : layout == Layout::GameCube ? gameCubeBehaviour(name) : overdriveBehaviour(name);
                if (!object.behaviour) throw FormatError("unknown behaviour " + object.name);
                object.info = findClass(uint32_t{shared ? object.behaviour->sharedClass : object.behaviour->instanceClass});
                break;
            }
        }
        out.objects.push_back(std::move(object));
    }
    // Class records follow the objects in the numbering: messages sent to the engine itself refer to one
    in.bytes(size_t{2} * header.classes);

    for (Object& object : out.objects)
        if (object.info) readObject(in, object, layout, cut, bare);
    if (in.left()) throw FormatError("pack has " + std::to_string(in.left()) + " bytes left");
    return out;
}

void finishPack(Pack& out) {
    for (uint32_t i = 0; i < out.objects.size(); i++)
        if (out.objects[i].info && out.objects[i].info->id == kSharedPack) out.root = i;
    if (out.root == kNothing) throw FormatError("pack without its l1_pack");
    const Object& root = out.packObject();
    const auto listed = [&](uint32_t i) -> const Object& {
        if (i >= out.objects.size()) throw FormatError("pack that lists what it does not have");
        return out.objects[i];
    };
    out.name = root.text(0x6c);
    for (const uint32_t i : root.references(0x78)) out.frames.push_back(readFrame(listed(i), i));
    out.functions = root.references(0x7c);
    for (const uint32_t i : out.functions) listed(i);
    for (const uint32_t i : root.references(0x80)) {
        const Mesh* mesh = listed(i).mesh.get();
        if (!mesh) throw FormatError("pack with a picture that is none");
        for (const Vertex& v : mesh->vertices)
            if (v.frame >= out.frames.size()) throw FormatError("corner on a frame that the pack does not have");
        out.meshes.push_back(mesh);
    }
    if (!out.meshes.empty()) out.mesh = out.meshes[0];
    out.distances = {root.number(0x08), root.number(0x0c), root.number(0x10), root.number(0x14)};
    out.film = root.byte(0x45);
    out.hidesNear = root.byte(0x46) & 0x40;
    out.shadowLength = root.number(0x84);
}

}  // namespace

Pack readPack(Bytes file, Layout layout) {
    if (isGameCubePack(file)) return readGameCubePack(file);
    Pack out = readObjects(file, layout, nullptr, false);
    finishPack(out);
    return out;
}

Pack readRawPack(Bytes file, std::vector<CutPlace>& places, bool gameCube) { return readObjects(file, gameCube ? Layout::GameCube : Layout::Xbox, &places, false); }

Pack readBarePack(Bytes file, const std::function<void(Pack&)>& attach) {
    Pack out = readObjects(file, Layout::Xbox, nullptr, true);
    attach(out);
    finishPack(out);
    return out;
}

std::array<size_t, 2> Pack::filmPictures(float time) const {
    if (meshes.size() < 2) return {0, 0};
    size_t from = meshes[0]->filmTime == 0 ? 1 : 0, to = meshes.size() - 1;
    while (to - from > 1) {
        const size_t middle = (from + to) / 2;
        (meshes[middle]->filmTime <= time ? from : to) = middle;
    }
    return {from, to};
}

TextureLook textureLook(const Object& texture) {
    TextureLook out;
    for (uint16_t i = 0; i < 3; i++) {
        out.dark[i] = texture.number(static_cast<uint16_t>(0x08 + 4 * i));
        out.light[i] = texture.number(static_cast<uint16_t>(0x14 + 4 * i));
    }
    out.brightness = texture.word(0x30), out.cover = texture.word(0x34);
    out.file = texture.text(0x44);
    out.flags = texture.word(0x3c);
    return out;
}

}  // namespace rerun::pita

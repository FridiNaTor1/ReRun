#include "pita/gamecube.h"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <string>

#include "io/inflate.h"
#include "io/text.h"

namespace rerun::pita {
namespace {

constexpr uint8_t kMark = 0x47;  // a file of the disc begins with its version, 1

constexpr uint8_t kChanges[] = {
#include "gamecube_changes.inc"
};

struct Entry {
    std::string level;  // of the Xbox, where one file of the GameCube stands for several of the same name; else empty
    std::string name;  // below rtd, as on the Xbox's disc; empty: the Xbox has no such file
    Bytes lengths, added, fresh;
    Shapes shapes;
};

struct Table {
    std::vector<uint8_t> bytes;
    std::vector<Entry> entries;
    std::multimap<std::pair<uint32_t, uint32_t>, uint32_t> files;  // by checksum and size of the GameCube's

    Table() {
        ByteReader head(kChanges);
        const uint32_t size = head.u32();
        bytes = inflate(head.bytes(head.left()), size);
        ByteReader in(bytes);
        const auto part = [&] { return ByteReader(in.bytes(in.u32())); };
        ByteReader list = part(), lengths = part(), added = part(), fresh = part();
        const auto numbers = [&] {
            const Bytes from = list.bytes(readNumber(list));
            return std::vector<uint8_t>(from.begin(), from.end());
        };
        while (list.left()) {
            const uint32_t crc = list.u32(), length = list.u32();
            files.emplace(std::pair{crc, length}, static_cast<uint32_t>(entries.size()));
            Entry& one = entries.emplace_back();
            one.level = list.zstring(), one.name = list.zstring();
            one.lengths = lengths.bytes(readNumber(list));
            one.added = added.bytes(readNumber(list));
            one.fresh = fresh.bytes(readNumber(list));
            const uint8_t has = list.u8();
            if (has & 1) one.shapes.meshes = numbers();
            if (has & 2)
                for (uint32_t left = readNumber(list); left--;) one.shapes.textures.push_back(static_cast<uint16_t>(readNumber(list)));
            if (has & 4) one.shapes.frames = numbers();
            if (has & 8)
                for (uint32_t left = readNumber(list); left--;) {
                    // Runs of corners on one frame
                    auto& corners = one.shapes.corners.emplace_back();
                    for (uint32_t runs = readNumber(list); runs--;) {
                        const uint32_t count = readNumber(list);
                        corners.insert(corners.end(), count, list.u8());
                    }
                }
            one.shapes.keepPlaces = !(has & 16);
            if (has & 32)
                for (uint32_t left = readNumber(list); left--;) {
                    auto& fit = one.shapes.fits.emplace_back();
                    fit.frame = list.u8();
                    for (Vec3* corner : {&fit.low, &fit.high})
                        for (float& v : *corner) v = list.f32();
                }
            if (has & 64) one.shapes.joints = numbers(), one.shapes.poses = numbers();
            if (has & 128) {
                uint32_t at = 0;
                for (uint32_t left = readNumber(list); left--;) {
                    const uint32_t step = readNumber(list);
                    one.shapes.order.push_back(static_cast<uint16_t>(at = step & 1 ? at - step / 2 : at + step / 2));
                }
            }
        }
    }
};

const Table& table() {
    static const Table made;
    return made;
}

std::vector<uint8_t> changed(const Entry& entry, Bytes from) {
    ByteReader lengths(entry.lengths), added(entry.added), fresh(entry.fresh);
    return applyChanges(from, lengths, added, fresh);
}

Transform back(const Transform& of) {
    const auto& [x, y, z] = of.axis;
    Transform out{{}, {{{x[0], y[0], z[0]}, {x[1], y[1], z[1]}, {x[2], y[2], z[2]}}}};
    out.position = out.turn(of.position) * -1.0f;
    return out;
}

std::vector<uint32_t> texturesOf(const Pack& pack) {
    std::vector<uint32_t> out;
    for (uint32_t i = 0; i < pack.objects.size(); i++)
        if (pack.objects[i].info && pack.objects[i].info->id == kTexture) out.push_back(i);
    return out;
}

}  // namespace

bool isGameCubePack(Bytes file) { return !file.empty() && file[0] == kMark; }

PixArchive fromGameCube(const PixArchive& disc) {
    std::vector<std::pair<std::string, std::vector<uint8_t>>> out;
    std::string level;
    for (const PixFile& file : disc.files())
        if (sameText(extension(file.name), ".drl")) level = lowerText(baseName(file.name));
    for (const PixFile& file : disc.files()) {
        const Bytes data = disc.data(file);
        const std::string kind = lowerText(extension(file.name));
        if (kind != ".drp" && kind != ".drb" && kind != ".drl") {
            out.emplace_back(file.name, std::vector<uint8_t>(data.begin(), data.end()));
            continue;
        }
        const auto [first, last] = table().files.equal_range({static_cast<uint32_t>(crc32(0, data.data(), static_cast<uInt>(data.size()))), static_cast<uint32_t>(data.size())});
        if (first == last) {
            // A batch that the Xbox has the same. No pack is
            if (kind != ".drb") throw FormatError("not a file of the GameCube's disc: " + file.name);
            out.emplace_back(file.name, std::vector<uint8_t>(data.begin(), data.end()));
        }
        for (auto it = first; it != last; ++it) {
            const Entry& entry = table().entries[it->second];
            const auto here = [&](uint32_t one) { return table().entries[one].level == level && table().entries[one].name == entry.name; };
            if (entry.name.empty() || (entry.level.empty() ? std::any_of(first, last, [&](const auto& one) { return here(one.second); }) : !here(it->second))) continue;
            std::vector<uint8_t> made;
            if (kind == ".drp") {
                made = {kMark, 0, 0, 0, 0};
                for (size_t i = 0; i < 4; i++) made[1 + i] = static_cast<uint8_t>(it->second >> 8 * i);
                made.insert(made.end(), data.begin(), data.end());
            } else made = changed(entry, data);
            out.emplace_back("rtd\\" + entry.name + kind, std::move(made));
        }
    }
    return PixArchive::of(std::move(out));
}

Pack readGameCubePack(Bytes file) {
    ByteReader in(file);
    in.u8();
    const uint32_t place = in.u32();
    if (place >= table().entries.size()) throw FormatError("a GameCube pack that the table does not have");
    const Entry& entry = table().entries[place];
    const Bytes own = in.bytes(in.left());
    std::vector<CutPlace> places;
    const Pack raw = readRawPack(own, places, true);
    return readBarePack(changed(entry, withoutShapes(own, places)), [&](Pack& pack) { attachShapes(pack, raw, entry.shapes); });
}

FramePose readCubePose(ByteReader& in) {
    const auto part = [](uint32_t word, int from, int bits) { return static_cast<float>(static_cast<int32_t>(word << (32 - from - bits)) >> (32 - bits)); };
    const uint32_t p = in.u32(), r = in.u32();
    const float x = part(r, 0, 11) / 1024, y = part(r, 11, 10) / 512, z = part(r, 21, 11) / 1024;
    return {{part(p, 0, 11) / 64, part(p, 11, 10) / 64, part(p, 21, 11) / 64}, {std::sqrt(std::max(0.0f, 1 - x * x - y * y - z * z)), x, y, z}};
}

std::vector<uint8_t> withoutShapes(Bytes file, const std::vector<CutPlace>& places) {
    std::vector<uint8_t> out;
    size_t at = 0;
    for (const CutPlace& place : places) {
        out.insert(out.end(), file.begin() + static_cast<std::ptrdiff_t>(at), file.begin() + static_cast<std::ptrdiff_t>(place.begin));
        out.push_back(static_cast<uint8_t>(place.bits)), out.push_back(static_cast<uint8_t>(place.bits >> 8));
        at = place.end;
    }
    out.insert(out.end(), file.begin() + static_cast<std::ptrdiff_t>(at), file.end());
    return out;
}

namespace {

void attachPoses(Pack& pack, const Pack& gameCube, const Shapes& shapes) {
    std::vector<const KeyFrames*> from;
    for (const Object& object : gameCube.objects)
        if (object.keyFrames) from.push_back(object.keyFrames.get());
    ByteReader rest(shapes.poses);
    size_t next = 0;
    for (Object& object : pack.objects) {
        if (!object.keyFrames) continue;
        const KeyFrames& theirs = *from.at(next++);
        auto own = std::make_shared<KeyFrames>(theirs);
        if (!shapes.joints.empty()) {
            std::map<uint8_t, size_t> places;
            for (size_t i = 0; i < theirs.frames.size(); i++) places[shapes.frames.empty() ? static_cast<uint8_t>(theirs.frames[i]) : shapes.frames.at(theirs.frames[i])] = i;
            own->frames.assign(shapes.joints.begin(), shapes.joints.end());
            for (size_t k = 0; k < own->keys.size(); k++) {
                own->keys[k].poses.clear();
                for (const uint8_t joint : shapes.joints) {
                    const auto it = places.find(joint);
                    own->keys[k].poses.push_back(it == places.end() ? readCubePose(rest) : theirs.keys[k].poses.at(it->second));
                }
            }
        }
        object.keyFrames = std::move(own);
    }
}

// The corners on a frame, so that they fill the box they should
void fit(Mesh& mesh, const std::vector<Shapes::Fit>& boxes) {
    for (const Shapes::Fit& box : boxes) {
        Vec3 low{INFINITY, INFINITY, INFINITY}, high = low * -1.0f;
        for (const Vertex& v : mesh.vertices)
            for (size_t i = 0; i < 3 && v.frame == box.frame; i++) low[i] = std::min(low[i], v.position[i]), high[i] = std::max(high[i], v.position[i]);
        const auto move = [&](Vec3& p) {
            for (size_t i = 0; i < 3; i++) p[i] = high[i] > low[i] ? box.low[i] + (p[i] - low[i]) * ((box.high[i] - box.low[i]) / (high[i] - low[i])) : p[i];
        };
        for (Vertex& v : mesh.vertices)
            if (v.frame == box.frame) move(v.position);
        for (MeshOutline& outline : mesh.outlines) {
            size_t at = 0;
            for (size_t frame = 0; frame < outline.frameCounts.size(); frame++)
                for (uint32_t k = 0; k < outline.frameCounts[frame]; k++, at++)
                    if (frame == box.frame) move(outline.positions.at(at));
        }
    }
}

// The corners in another order, some of them more than once. Those that are left over come last
void arrange(Mesh& mesh, const std::vector<uint16_t>& order) {
    std::vector<Vertex> now;
    std::vector<uint16_t> places(mesh.vertices.size(), 0xffff);
    const auto put = [&](size_t old) {
        if (places.at(old) == 0xffff) places[old] = static_cast<uint16_t>(now.size());
        now.push_back(mesh.vertices[old]);
    };
    for (const uint16_t old : order) put(old);
    for (size_t old = 0; old < places.size(); old++)
        if (places[old] == 0xffff) put(old);
    if (now.size() > 0xffff) throw FormatError("too many corners");
    mesh.vertices = std::move(now);
    for (Triangle& triangle : mesh.triangles)
        for (uint16_t& corner : triangle.corner) corner = places.at(corner);
    for (uint16_t& corner : mesh.strip) corner = places.at(corner);
    for (size_t i = 0; i < mesh.parts.size(); i++) {
        MeshPart& part = mesh.parts[i];
        const auto own = [&](const Vertex& v) { return v.part == i; };
        const auto first = std::ranges::find_if(mesh.vertices, own);
        part.vertexBegin = static_cast<uint32_t>(first - mesh.vertices.begin());
        part.vertexEnd = static_cast<uint32_t>(std::find_if(mesh.vertices.rbegin(), std::make_reverse_iterator(first), own).base() - mesh.vertices.begin());
    }
}

}  // namespace

void attachShapes(Pack& pack, const Pack& gameCube, const Shapes& shapes) {
    attachPoses(pack, gameCube, shapes);
    std::vector<const Mesh*> from;
    for (const Object& object : gameCube.objects)
        if (object.mesh) from.push_back(object.mesh.get());
    const auto theirs = texturesOf(gameCube), ours = texturesOf(pack);
    const auto place = [](const std::vector<uint8_t>& list, size_t i) { return list.empty() ? i : size_t{list.at(i)}; };

    // A picture has the GameCube's name: the shape's places on it are for that one
    std::vector<uint32_t> texture(gameCube.objects.size(), kNothing);
    for (size_t i = 0; i < theirs.size(); i++) {
        const size_t own = shapes.textures.empty() ? i : shapes.textures.at(i);
        if (own == 0xffff) continue;
        texture[theirs[i]] = ours.at(own & ~size_t{Shapes::kOwnPicture});
        if (own & Shapes::kOwnPicture) continue;
        const Object& other = gameCube.objects[theirs[i]];
        Object& to = pack.objects[texture[theirs[i]]];
        const bool same = sameText(to.text(0x44), other.text(0x44));
        // Another picture brings its colours and how it covers what is behind it
        for (Value& value : to.values)
            if (value.name.empty() && (value.offset == 0x44 || (value.offset == 0x08 && !same))) value.data = other.find(value.offset)->data;
    }

    // From a frame of theirs to the one of ours that has its corners
    std::vector<Transform> restOfTheirs, backToOurs;
    const auto rests = [](const Pack& of) {
        std::vector<Transform> out;
        const auto root = std::ranges::find_if(of.objects, [](const Object& one) { return one.info && one.info->id == kSharedPack; });
        if (root == of.objects.end()) throw FormatError("pack without its l1_pack");
        for (const uint32_t i : root->references(0x78)) {
            const Object& frame = of.objects.at(i);
            const auto number = [&](int at) { return frame.number(static_cast<uint16_t>(at)); };
            const Transform own = Transform::from({number(0x34), number(0x38), number(0x3c)}, {number(0x40), number(0x44), number(0x48), number(0x4c)});
            const uint8_t up = frame.byte(0x29);
            out.push_back(up < out.size() ? out[up] * own : own);
        }
        return out;
    };
    if (!shapes.keepPlaces || !shapes.corners.empty()) {
        restOfTheirs = rests(gameCube);
        for (const Transform& rest : rests(pack)) backToOurs.push_back(back(rest));
    }

    size_t next = 0;
    for (Object& object : pack.objects) {
        if (!object.mesh) continue;
        const size_t which = place(shapes.meshes, next++);
        auto own = std::make_shared<Mesh>(*from.at(which));
        const Mesh& look = *object.mesh;
        own->flags = look.flags, own->outlineColour = look.outlineColour, own->outlineScale = look.outlineScale;
        own->filmTime = look.filmTime, own->opacity = look.opacity;
        for (MeshPart& part : own->parts)
            for (uint32_t& one : part.textures) one = one < texture.size() ? texture[one] : kNothing;

        const std::vector<uint8_t>* corners = shapes.corners.empty() || shapes.corners.at(which).empty() ? nullptr : &shapes.corners[which];
        if (!corners && shapes.frames.empty() && shapes.keepPlaces) {
            fit(*own, shapes.fits);
            if (!shapes.order.empty()) arrange(*own, shapes.order);
            object.mesh = std::move(own);
            continue;
        }
        const auto move = [&](size_t old, size_t now, Vec3& point, std::array<int16_t, 3>* normal) {
            if (shapes.keepPlaces && place(shapes.frames, old) == now) return;
            const Transform by = backToOurs.at(now) * restOfTheirs.at(old);
            point = by(point);
            if (!normal) return;
            const Vec3 turned = by.turn({static_cast<float>((*normal)[0]), static_cast<float>((*normal)[1]), static_cast<float>((*normal)[2])});
            for (size_t i = 0; i < 3; i++) (*normal)[i] = static_cast<int16_t>(std::lround(std::clamp(turned[i], -32767.0f, 32767.0f)));
        };
        // Joined places have no frame of their own in `corners`: they take the nearest corner's
        const std::vector<Vertex> before = own->vertices;
        for (size_t i = 0; i < own->vertices.size(); i++) {
            Vertex& v = own->vertices[i];
            const size_t old = v.frame, now = corners ? corners->at(i) : place(shapes.frames, old);
            v.frame = static_cast<uint8_t>(now);
            move(old, now, v.position, &v.normal);
        }
        for (MeshPart& part : own->parts) {
            uint32_t low = 0xff, high = 0;
            for (uint32_t i = part.vertexBegin; i < part.vertexEnd; i++) low = std::min<uint32_t>(low, own->vertices[i].frame), high = std::max<uint32_t>(high, own->vertices[i].frame + 1u);
            if (high) part.frameBegin = low, part.frameEnd = high;
        }
        for (MeshOutline& outline : own->outlines) {
            const size_t count = outline.positions.size();
            std::vector<uint8_t> frame(count);
            size_t at = 0;
            for (size_t old = 0; old < outline.frameCounts.size(); old++)
                for (uint32_t k = 0; k < outline.frameCounts[old]; k++, at++) {
                    size_t now = 0;
                    if (corners) {
                        float nearest = INFINITY;
                        for (size_t i = 0; i < before.size(); i++) {
                            if (before[i].frame != old) continue;
                            const Vec3 d = before[i].position - outline.positions[at];
                            if (const float away = d[0] * d[0] + d[1] * d[1] + d[2] * d[2]; away < nearest) nearest = away, now = corners->at(i);
                        }
                    } else now = place(shapes.frames, old);
                    frame[at] = static_cast<uint8_t>(now);
                    move(old, now, outline.positions[at], nullptr);
                }
            std::vector<uint16_t> order(count), moved(count);
            for (size_t i = 0; i < count; i++) order[i] = static_cast<uint16_t>(i);
            std::ranges::stable_sort(order, {}, [&](uint16_t i) { return frame[i]; });
            std::vector<Vec3> sorted;
            outline.frameCounts.clear();
            for (const uint16_t i : order) {
                moved[i] = static_cast<uint16_t>(sorted.size());
                sorted.push_back(outline.positions[i]);
                if (outline.frameCounts.size() <= frame[i]) outline.frameCounts.resize(frame[i] + size_t{1});
                outline.frameCounts[frame[i]]++;
            }
            outline.positions = std::move(sorted);
            for (OutlineEdge& edge : outline.edges)
                for (size_t i = 0; i < 2; i++) edge.index[i] = moved.at(edge.index[i]);
            for (OutlineEdge& face : outline.faces)
                for (size_t i = 0; i < 3; i++) face.index[i] = moved.at(face.index[i]);
        }
        fit(*own, shapes.fits);
        if (!shapes.order.empty()) arrange(*own, shapes.order);
        object.mesh = std::move(own);
    }
    pack.gameCube = true;
}

std::vector<uint8_t> applyChanges(Bytes from, ByteReader& lengths, ByteReader& added, ByteReader& fresh) {
    std::vector<uint8_t> out;
    size_t at = 0;
    while (lengths.left()) {
        const uint32_t same = readNumber(lengths), more = readNumber(lengths), jump = readNumber(lengths);
        if (at > from.size() || same > from.size() - at) throw FormatError("changes past the end of their file");
        const Bytes add = added.bytes(same), own = fresh.bytes(more);
        for (size_t i = 0; i < same; i++) out.push_back(static_cast<uint8_t>(from[at + i] + add[i]));
        out.insert(out.end(), own.begin(), own.end());
        // The lowest bit is the way: 0 onwards, 1 back
        at += same;
        if (jump & 1 && jump / 2 > at) throw FormatError("changes before the beginning of their file");
        at = jump & 1 ? at - jump / 2 : at + jump / 2;
    }
    return out;
}

void writeNumber(std::vector<uint8_t>& out, uint32_t number) {
    for (; number > 127; number >>= 7) out.push_back(static_cast<uint8_t>(number | 128));
    out.push_back(static_cast<uint8_t>(number));
}

uint32_t readNumber(ByteReader& in) {
    uint32_t out = 0;
    for (int shift = 0; shift < 35; shift += 7) {
        const uint8_t one = in.u8();
        out |= uint32_t{one & 127u} << shift;
        if (!(one & 128)) return out;
    }
    throw FormatError("a number that is too long");
}

}  // namespace rerun::pita

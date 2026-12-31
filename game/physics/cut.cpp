#include "physics/cut.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>

#include "io/byte_reader.h"

namespace rerun::physics {
namespace {

constexpr float kNear = 0.0078125f;     // 0x281e5c: so near to the plane is in it
constexpr float kShift = 1.52587890625e-05f;  // 0x2a3a04
constexpr float kNormal = 3.051851e-05f, kTexture = 0.001953125f;  // 0x27ae8c, 0x27b9a0: 1 / 32767, 1 / 512
constexpr uint8_t kCutMaterial = 0x16;  // of the shapes that were cut

double above(const Plane& plane, const V3& p) {
    return plane.normal.z * static_cast<double>(p.z) + plane.normal.y * static_cast<double>(p.y) + plane.normal.x * static_cast<double>(p.x) + plane.way;
}
enum Side : uint8_t { In = 0, Below = 1, Above = 2 };
Side sideOf(const Plane& plane, const V3& p) {
    const double far = above(plane, p);
    return far > kNear ? Above : far < -static_cast<double>(kNear) ? Below : In;
}

// ---- The mesh

// A corner of the piece of a triangle that is kept
struct Corner {
    V3 place, normal;
    std::array<f32, 2> uv;
    uint32_t vertex = pita::kNothing;  // of the whole mesh; nothing: on the edge of the cut
};

// 0x130070: the part of a triangle above the plane, from where it comes out of it
std::vector<Corner> keep(const Plane& plane, std::vector<Corner> all) {
    const size_t n = all.size();
    // As the original compares: whole numbers, so that -0 is below
    const auto whole = [](float value) {
        int32_t out;
        std::memcpy(&out, &value, 4);
        return out;
    };
    static const int32_t edge = whole(kShift + kShift);  // 0x2bcd58
    std::vector<f32> far;
    std::vector<int32_t> bits;
    uint8_t sides = 0;
    for (const Corner& c : all) {
        const V3& p = c.place;
        far.push_back(plane.normal.y * static_cast<double>(p.y) + plane.normal.z * static_cast<double>(p.z) + plane.normal.x * static_cast<double>(p.x) + plane.way + kShift);
        bits.push_back(whole(far.back().value()));
        sides |= static_cast<uint8_t>((bits.back() > edge ? 2 : 0) | (bits.back() < 0 ? 1 : 0));
    }
    if (sides < 2) return {};
    if (sides == 2) return all;
    std::vector<size_t> next(n);
    for (size_t i = 0; i < n; i++) next[i] = i + 1 == n ? 0 : i + 1;
    const auto crossing = [&](size_t from, size_t to, bool second) {
        const double part = (static_cast<double>(far[from]) - kShift) / (static_cast<double>(far[from]) - far[to]);
        const auto at = [part](const f32& a, const f32& b) { return (static_cast<double>(b) - a) * part + a; };
        const Corner &a = all[from], &b = all[to];
        Corner out;
        for (int i = 0; i < 3; i++) out.place[i] = at(a.place[i], b.place[i]);
        // At the second one the original takes x of the normal for y and z as well (0x1302ed)
        for (int i = 0; i < 3; i++) out.normal[i] = second ? at(a.normal.x, b.normal.x) : at(a.normal[i], b.normal[i]);
        for (size_t i = 0; i < 2; i++) out.uv[i] = at(a.uv[i], b.uv[i]);
        all.push_back(out);
        next.push_back(0);
        return all.size() - 1;
    };
    size_t last = 0, at = 1;
    const auto go = [&] { last = at, at = at + 1 == n ? 0 : at + 1; };
    while (bits[at] <= edge) go();  // to one above
    while (bits[at] >= edge) go();  // and the first behind it that is not
    size_t first = at;
    if (bits[at] < 0) first = next[last] = crossing(last, at, false);
    do go();
    while (bits[at] < 1);
    if (bits[at] > edge) {
        const size_t second = crossing(last, at, true);
        next[first] = second, next[second] = at;
    } else {
        next[first] = at;
    }
    std::vector<Corner> out;
    size_t i = first;
    do out.push_back(all[i]), i = next[i];
    while (i != first);
    return out;
}

int16_t packed(double value, double by) { return static_cast<int16_t>(std::lrint(static_cast<double>(f32(value).value()) * by)); }  // 0x160fb0, 0x161000

struct MeshCutter {
    const pita::Mesh& whole;
    const Plane& plane;
    std::vector<Pose> rest;  // of each frame, in the root
    pita::Mesh& out;
    std::vector<V3> places{};
    std::vector<uint8_t> sides{};
    std::vector<uint16_t> taken{};

    V3 normalOf(uint32_t v) const {
        const pita::Vertex& from = whole.vertices[v];
        const auto part = [&](size_t i) { return f32(static_cast<double>(from.normal[i]) * kNormal); };
        return rotate(rest[from.frame].turn, {part(0), part(1), part(2)});
    }
    uint16_t add(const V3& place, const V3& normal, std::array<int16_t, 2> uv, uint8_t part) {
        const Vec3 at{place.x.value(), place.y.value(), place.z.value()};
        out.vertices.push_back({at, {packed(normal.x, 32767), packed(normal.y, 32767), packed(normal.z, 32767)}, 0, part, uv});
        return static_cast<uint16_t>(out.vertices.size() - 1);
    }
    uint16_t take(uint32_t v, uint8_t part) {
        if (taken[v] == 0xffff) taken[v] = add(places[v], normalOf(v), whole.vertices[v].uv, part);
        return taken[v];
    }

    void run(uint8_t first) {
        for (const pita::Vertex& v : whole.vertices) {
            places.push_back(point(rest.at(v.frame), V3(v.position)));
            sides.push_back(sideOf(plane, places.back()));
        }
        taken.assign(whole.vertices.size(), 0xffff);
        uint8_t part = first;
        begin(part);
        for (const pita::Triangle& t : whole.triangles) {
            if (first + (t.part & 0xfff) != part) {
                end(part++);
                if (part < out.parts.size()) begin(part);
            }
            const uint8_t side = sides[t.corner[0]] | sides[t.corner[1]] | sides[t.corner[2]];
            if (side == Above) {
                const uint16_t a = take(t.corner[0], part), b = take(t.corner[1], part), c = take(t.corner[2], part);
                out.triangles.push_back({{a, b, c}, part});
            } else if (side == (Above | Below)) {
                cut(t, part);
            }
        }
        for (; part < out.parts.size(); part++) {
            end(part);
            if (part + 1u < out.parts.size()) begin(part + 1u);
        }
    }
    void begin(size_t part) {
        out.parts[part].vertexBegin = static_cast<uint32_t>(out.vertices.size());
        out.parts[part].triangleBegin = static_cast<uint32_t>(out.triangles.size());
    }
    void end(size_t part) {
        out.parts.at(part).vertexEnd = static_cast<uint32_t>(out.vertices.size());
        out.parts.at(part).triangleEnd = static_cast<uint32_t>(out.triangles.size());
    }
    void cut(const pita::Triangle& t, uint8_t part) {
        std::vector<Corner> corners;
        for (const uint16_t v : t.corner) {
            const auto& uv = whole.vertices[v].uv;
            corners.push_back({places[v], normalOf(v), {f32(static_cast<double>(uv[0]) * kTexture), f32(static_cast<double>(uv[1]) * kTexture)}, v});
        }
        std::vector<Corner> left = keep(plane, std::move(corners));
        std::vector<uint16_t> made;
        for (Corner& c : left) {
            if (c.vertex != pita::kNothing) {
                made.push_back(take(c.vertex, part));
                continue;
            }
            normalize(c.normal);
            made.push_back(add(c.place, c.normal, {packed(c.uv[0], 512), packed(c.uv[1], 512)}, part));
        }
        for (size_t i = 2; i < made.size(); i++) out.triangles.push_back({{made[0], made[i - 1], made[i]}, part});
    }
};

// ---- The shapes

std::vector<V3> pointsOf(const pita::Object& hull) {
    ByteReader in(std::get<std::vector<uint8_t>>(hull.find(uint16_t{0x14})->data));
    std::vector<V3> out;
    while (in.left() >= 12) {
        const float x = in.f32(), y = in.f32(), z = in.f32();
        out.push_back({x, y, z});
    }
    return out;
}
std::vector<std::array<uint32_t, 2>> edgesOf(const pita::Object& hull) {  // +20: two points each, in the low 15 bits
    const pita::Value* value = hull.find(uint16_t{0x20});
    const auto* bytes = value ? std::get_if<std::vector<uint8_t>>(&value->data) : nullptr;
    std::vector<std::array<uint32_t, 2>> out;
    if (!bytes) return out;
    ByteReader in(*bytes);
    while (in.left() >= 8) {
        const uint32_t a = in.u32() & 0x7fff, b = in.u32() & 0x7fff;
        out.push_back({a, b});
    }
    return out;
}
void put(std::vector<uint8_t>& bytes, size_t at, uint32_t word) {
    for (int i = 0; i < 4; i++) bytes.at(at++) = static_cast<uint8_t>(word >> 8 * i);
}
void put(std::vector<uint8_t>& bytes, const V3& p, size_t at = 0) {
    for (int i = 0; i < 3; i++, at += 4) put(bytes, at, std::bit_cast<uint32_t>(p[i].value()));
}
void append(std::vector<uint8_t>& out, const V3& p) {
    out.resize(out.size() + 12);
    put(out, p, out.size() - 12);
}

// What the plane leaves of a hull, moved by `middle`; false: nothing. The plane is taken as it is, whatever frame the hull is in
bool cutHull(const pita::Object& hull, const Plane& plane, const V3& middle, pita::Object& out, bool later, const Shape* car) {
    auto edges = edgesOf(hull);
    if (edges.empty() && !later) return false;
    const auto points = car ? car->points : pointsOf(hull);
    if (car) {
        // DS2 Xbox cld_hull +20. All matched cars have the same winding on the base.
        // A second ring adds the sides and top in the order the cutter visits them.
        edges = {{0, 3}, {3, 2}, {2, 1}, {1, 0}};
        if (points.size() == 8) edges.insert(edges.end(), {{1, 6}, {6, 5}, {5, 0}, {5, 4}, {4, 3}, {4, 7}, {7, 2}, {7, 6}});
    } else if (edges.empty()) {
        // Without an edge list the section of the convex hull is the convex hull of the chord intersections.
        for (uint32_t i = 0; i < points.size(); ++i)
            for (uint32_t j = 0; j < i; ++j) edges.push_back({j, i});
    }
    std::vector<uint8_t> sides;
    for (const V3& p : points) sides.push_back(sideOf(plane, p));
    if (std::find(sides.begin(), sides.end(), Above) == sides.end()) return false;
    std::vector<uint8_t> places;
    for (size_t i = 0; i < points.size(); i++)
        if (sides[i] != Below) append(places, middle + points[i]);
    for (const auto& [a, b] : edges) {
        if ((sides.at(a) | sides.at(b)) != (Above | Below)) continue;
        const double first = above(plane, points[a]), second = above(plane, points[b]);
        append(places, middle + between(points[a], f32(first / (first - second)), points[b]));
    }
    out.info = hull.info;
    std::vector<uint8_t> head(4);
    put(head, 0, car ? std::bit_cast<uint32_t>(car->radius.value()) : hull.word(0x08));
    head.insert(head.end(), {kCutMaterial, 0, hull.byte(0x0e), 0x84});  // the other two as a new shape has them (0x1c3a00)
    out.values.push_back({{}, 0x08, std::move(head)});
    out.values.push_back({{}, 0x10, pita::References{}});
    out.values.push_back({{}, 0x14, std::move(places)});
    return true;
}

// 0x1c3120: the middle of the box around a shape that is no hull
V3 middleOf(const pita::Object& shape) {
    const auto vector = [&](uint16_t at) { return V3{shape.number(at), shape.number(static_cast<uint16_t>(at + 4)), shape.number(static_cast<uint16_t>(at + 8))}; };
    if (shape.info->name == "cld_point") return vector(0x14);
    if (shape.info->name != "cld_line") return {};
    return vector(0x14);  // its two ends lie as far on both sides of it
}

// Objects of one pack that go into another one, with all that they refer to
struct Mover {
    const pita::Pack& from;
    pita::Pack& to;
    std::map<uint32_t, uint32_t> moved{};

    uint32_t move(uint32_t index) {
        if (index >= from.objects.size()) return pita::kNothing;
        if (const auto it = moved.find(index); it != moved.end()) return it->second;
        const auto at = static_cast<uint32_t>(to.objects.size());
        moved[index] = at;
        const pita::Object& object = from.objects[index];
        pita::Object& made = to.objects.emplace_back();
        made.info = object.info, made.behaviour = object.behaviour, made.name = object.name;
        std::vector<pita::Value> values = object.values;
        for (pita::Value& v : values) {
            if (auto* one = std::get_if<pita::Reference>(&v.data)) one->index = move(one->index);
            else if (auto* list = std::get_if<pita::References>(&v.data))
                for (uint32_t& i : *list) i = move(i);
        }
        to.objects[at].values = std::move(values);
        return at;
    }
};

// Where each frame is at rest, in the root (l1_frame +e0, 0x1c0ab0)
std::vector<Pose> restOf(const pita::Pack& pack) {
    std::vector<Pose> own, out;
    for (const pita::Frame& f : pack.frames) {
        const pita::Object& object = pack.objects.at(f.object);
        const Pose rest{f.rest.position, f.rest.rotation};
        own.push_back({point(rest, {object.number(0x50), object.number(0x54), object.number(0x58)}), rest.turn});
        Pose at = own.back();
        for (uint8_t up = f.parent; up != pita::Frame::kNoParent; up = pack.frames.at(up).parent) at = multiply(own.at(up), at);
        out.push_back(at);
    }
    return out;
}

// 0x11cd60 as the cutting calls it: with 0x2a2eec off, so that no corners at the same place are joined, and only what has an outline (flag 4), because no
// half casts a shadow (flag 2)
pita::MeshOutline outlineOf(const pita::Mesh& mesh) {
    constexpr uint16_t kOutlined = 4, kOpen = 8;
    const auto outlined = [&](const pita::Triangle& t) { return (mesh.parts.at(t.part & 0xfffu).flags & kOutlined) != 0; };
    pita::MeshOutline out;
    std::vector<bool> used(mesh.vertices.size());
    for (const pita::Triangle& t : mesh.triangles)
        if (outlined(t))
            for (const uint16_t corner : t.corner) used.at(corner) = true;
    std::vector<uint16_t> from, to(mesh.vertices.size());
    for (size_t i = 0; i < used.size(); i++)
        if (used[i]) from.push_back(static_cast<uint16_t>(i));
    std::ranges::stable_sort(from, {}, [&](uint16_t i) { return mesh.vertices[i].frame; });
    for (const uint16_t i : from) {
        const pita::Vertex& v = mesh.vertices[i];
        to[i] = static_cast<uint16_t>(out.positions.size());
        out.positions.push_back(v.position);
        out.frameCounts.resize(std::max<size_t>(out.frameCounts.size(), v.frame + 1u));
        out.frameCounts[v.frame]++;
    }
    for (const pita::Triangle& t : mesh.triangles) {
        const auto [a, b, c] = t.corner;
        if (outlined(t) && a != b && b != c && a != c) out.faces.push_back({{to[a], to[b], to[c], static_cast<uint16_t>(mesh.parts[t.part & 0xfffu].flags & kOpen ? 1 : 0)}});
    }
    return out;
}

}  // namespace

Half halfOf(const pita::Pack& whole, const pita::Pack& form, const Plane& plane, std::span<const CutPart> parts, std::span<const Shape> xboxCar) {
    Half out;
    out.pack = std::make_unique<pita::Pack>();
    pita::Pack& half = *out.pack;
    half.layout = form.layout, half.name = form.name, half.version = form.version, half.flags = form.flags, half.root = form.root;
    half.frames = form.frames, half.functions = form.functions;
    half.distances = form.distances, half.film = form.film, half.hidesNear = form.hidesNear, half.shadowLength = form.shadowLength;
    for (const pita::Object& object : form.objects) {
        pita::Object& made = half.objects.emplace_back();
        made.info = object.info, made.behaviour = object.behaviour, made.name = object.name;
        made.values = std::vector<pita::Value>(object.values);
        if (object.mesh.get() != form.mesh) continue;
        made.mesh = std::make_unique<pita::Mesh>();
        const pita::Mesh& shape = *form.mesh;
        made.mesh->flags = shape.flags, made.mesh->outlineColour = shape.outlineColour, made.mesh->outlineScale = shape.outlineScale;
        made.mesh->filmTime = shape.filmTime, made.mesh->opacity = shape.opacity;
        half.mesh = made.mesh.get();
    }
    half.engine = form.engine;
    half.keepEngine();
    if (!half.mesh || !whole.mesh) throw FormatError("nothing to cut " + whole.name + " with");
    half.meshes = {half.mesh};
    Mover mover{whole, half};
    pita::Mesh& mesh = const_cast<pita::Mesh&>(*half.mesh);
    const auto cut = [&](Mover& source, const Pose* place) {
        const auto& pack = source.from;
        if (pack.mesh->parts.empty()) return;
        const size_t first = mesh.parts.size();
        if (first + pack.mesh->parts.size() > 255) throw FormatError("too many parts to cut " + whole.name);
        for (const pita::MeshPart& part : pack.mesh->parts) {
            pita::MeshPart& made = mesh.parts.emplace_back(part);
            made.flags = static_cast<uint16_t>(made.flags & 0xd);  // of the four there are; casts no shadow
            made.frameBegin = 0, made.frameEnd = 1;
            for (uint32_t& texture : made.textures) texture = source.move(texture);
        }
        MeshCutter cutter{*pack.mesh, plane, restOf(pack), mesh};
        if (place)
            for (auto& pose : cutter.rest) pose = multiply(*place, pose);
        cutter.run(static_cast<uint8_t>(first));
    };
    cut(mover, nullptr);
    for (const CutPart& part : parts) {
        Mover panel{*part.pack, half};
        cut(panel, &part.place);
    }

    V3 low{3.4028235e+38f, 3.4028235e+38f, 3.4028235e+38f}, high{-3.4028235e+38f, -3.4028235e+38f, -3.4028235e+38f};
    for (const pita::Vertex& v : mesh.vertices) {
        const V3 p = v.position;
        for (int i = 0; i < 3; i++) low[i] = std::min<double>(low[i], p[i]), high[i] = std::max<double>(high[i], p[i]);
    }
    for (int i = 0; i < 3; i++) out.middle[i] = (static_cast<double>(high[i]) + low[i]) * -0.5;
    for (pita::Vertex& v : mesh.vertices) {
        const V3 p = out.middle + V3(v.position);
        v.position = {p.x.value(), p.y.value(), p.z.value()};
    }
    mesh.outlines[1] = outlineOf(mesh);

    pita::References shapes;
    size_t next = 0;
    for (const pita::Frame& frame : whole.frames)
        for (const uint32_t index : whole.objects.at(frame.object).references(0x0c)) {
            const pita::Object& shape = whole.objects.at(index);
            const Shape* car = nullptr;
            if (!xboxCar.empty()) {
                // The three-wheel car has a fourth contact in the PS2 pack only.
                if (next == xboxCar.size()) continue;
                car = &xboxCar[next++];
                if (car->source != &shape) throw FormatError("wrong collision shapes for " + whole.name);
            }
            if (shape.info->name == "cld_hull") {
                pita::Object made;
                if (!cutHull(shape, plane, out.middle, made, whole.layout != pita::Layout::Xbox, car)) continue;
                shapes.push_back(static_cast<uint32_t>(half.objects.size()));
                half.objects.push_back(std::move(made));
            } else if (above(plane, car ? car->points.front() : middleOf(shape)) > 0) {
                // Points and lines stay in the original frame, without the mesh offset.
                shapes.push_back(mover.move(index));
                if (!car) continue;
                for (auto& v : half.objects.at(shapes.back()).values) {
                    if (v.offset == 0x08) put(std::get<std::vector<uint8_t>>(v.data), 0, std::bit_cast<uint32_t>(car->radius.value()));
                    if (v.offset == 0x14) put(std::get<std::vector<uint8_t>>(v.data), car->points.front());
                }
            }
        }
    out.solid = !shapes.empty();
    for (pita::Value& v : half.objects.at(half.frames.front().object).values)
        if (v.name.empty() && v.offset == 0x0c) v.data = std::move(shapes);
    return out;
}

}  // namespace rerun::physics

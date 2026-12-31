#include "physics/body_data.h"

#include <algorithm>
#include <cstring>

#include "io/byte_reader.h"
#include "pita/pack.h"

namespace rerun::physics {
namespace {

// Arrays of a hull as they stand in the file
std::vector<V3> points(const pita::Value* value) {
    std::vector<V3> out;
    const auto* bytes = value ? std::get_if<std::vector<uint8_t>>(&value->data) : nullptr;
    if (!bytes || bytes->size() % 12) throw FormatError("hull without points");
    ByteReader in(*bytes);
    for (size_t i = 0; i < bytes->size(); i += 12) {
        const f32 x = in.f32(), y = in.f32(), z = in.f32();
        out.push_back({x, y, z});
    }
    return out;
}

V3 vector(const pita::Object& object, uint16_t offset) {
    const auto part = [&](int i) { return object.number(static_cast<uint16_t>(offset + 4 * i)); };
    return {part(0), part(1), part(2)};
}

Shape shape(const pita::Object& object) {
    Shape out;
    out.source = &object;
    out.radius = object.number(0x08);
    out.material = object.byte(0x0c);
    out.priority = object.byte(0x0d);
    out.type = object.byte(0x0e);
    out.flags = object.byte(0x0f);
    if (object.find(0x10)) out.messages = object.references(0x10);
    const std::string_view kind = object.info->name;
    if (kind == "cld_point") {
        out.kind = ShapeKind::Point;
        out.points = {vector(object, 0x14)};
    } else if (kind == "cld_line") {
        out.kind = ShapeKind::Line;
        out.points = {vector(object, 0x14), vector(object, 0x20)};
        out.lineRadius = object.number(0x2c);
    } else if (kind == "cld_hull" || kind == "cld_plane") {
        out.kind = kind == "cld_hull" ? ShapeKind::Hull : ShapeKind::Plane;
        out.points = points(object.find(uint16_t{0x14}));
        if (const pita::Value* normals = object.find(uint16_t{0x24})) out.normals = points(normals);
        if (!out.normals.empty() && out.normals.size() != out.points.size()) throw FormatError("hull with a wrong number of normals");
    } else {
        throw FormatError("unknown kind of shape " + std::string(kind));
    }
    return out;
}

// Numbers and names between blanks and comments
class TextReader {
public:
    explicit TextReader(std::string_view text) : left_(text) {}

    std::string quoted() {
        skip();
        const size_t end = left_.empty() || left_[0] != '"' ? std::string_view::npos : left_.find('"', 1);
        if (end == std::string_view::npos) throw FormatError("materials: a name is missing");
        const std::string out(left_.substr(1, end - 1));
        left_.remove_prefix(end + 1);
        return out;
    }
    int32_t whole() { return static_cast<int32_t>(number()); }
    double number() {
        skip();
        // Few digits, so one division gives the nearest double
        double digits = 0, scale = 1;
        const bool minus = left_.starts_with('-');
        size_t i = minus, read = 0;
        for (bool behindPoint = false; i < left_.size(); i++) {
            const char c = left_[i];
            if (c == '.' && !behindPoint) {
                behindPoint = true;
            } else if (c >= '0' && c <= '9') {
                digits = digits * 10 + (c - '0');
                if (behindPoint) scale *= 10;
                read++;
            } else {
                break;
            }
        }
        if (!read) throw FormatError("materials: a number is missing");
        left_.remove_prefix(i);
        return (minus ? -digits : digits) / scale;
    }

private:
    void skip() {
        for (;;) {
            const size_t at = left_.find_first_not_of(" \t\r\n");
            left_.remove_prefix(at == std::string_view::npos ? left_.size() : at);
            const bool line = left_.starts_with("//");
            if (!line && !left_.starts_with("/*")) return;
            const size_t end = line ? left_.find('\n') : left_.find("*/");
            left_.remove_prefix(end == std::string_view::npos ? left_.size() : end + (line ? 1 : 2));
        }
    }
    std::string_view left_;
};

// 0x1c0ab0, 0x181d50. The original counts what hangs on a frame twice: each frame goes to all above it, then the sums go up once more.
void bundle(std::vector<FrameData>& frames, bool later) {
    if (later) {  // PS2 0x17c360: once, and only what weighs 2 or less is light
        for (FrameData& f : frames) f.bundledInertia = std::max(f.inertia.x.value(), 1.0f), f.bundledMass = std::max(f.mass.value(), 1.0f);
        for (size_t i = frames.size(); i-- > 0;) {
            FrameData& f = frames[i];
            if (f.bundledMass <= 2) f.flags |= FrameData::kLight;
            if (f.flags & FrameData::kLight || !f.fixedPlace) continue;
            frames.at(f.parent).bundledInertia += f.bundledInertia;
            frames.at(f.parent).bundledMass += f.bundledMass;
        }
        return;
    }
    for (FrameData& f : frames) {
        f.bundledInertia = std::max({f.inertia.x.value(), f.inertia.y.value(), f.inertia.z.value(), 1.0f});
        f.bundledMass = std::max(f.mass.value(), 1.0f);
        if (f.bundledMass <= 16) f.flags |= FrameData::kLight;
        if (f.flags & FrameData::kLight) continue;
        for (uint8_t up = f.parent; up != FrameData::kNoParent; up = frames.at(up).parent) {
            frames.at(up).bundledMass += f.bundledMass;
            frames.at(up).bundledInertia += f.bundledInertia;
        }
    }
    for (size_t i = frames.size(); i-- > 0;) {
        const FrameData& f = frames[i];
        if (f.flags & FrameData::kLight || !f.fixedPlace) continue;
        frames.at(f.parent).bundledInertia += f.bundledInertia;
        frames.at(f.parent).bundledMass += f.bundledMass;
    }
}

}  // namespace

PackData packData(const pita::Pack& pack, BodyAdjustment adjust) {
    PackData out;
    out.source = &pack;
    out.name = pack.name;
    const pita::Object& self = pack.packObject();
    out.kind = static_cast<PackKind>(self.byte(0x3d));
    out.mobility = static_cast<Mobility>(self.byte(0x3e) >> 5 & 3);
    out.sleeps = self.byte(0x46) & 1;
    out.startsAsleep = self.byte(0x46) & 0x10;
    for (const pita::Frame& f : pack.frames) {
        const pita::Object& object = pack.objects.at(f.object);
        FrameData frame;
        frame.name = f.name;
        frame.parent = f.parent;
        frame.joint = static_cast<JointKind>(f.motion);
        frame.mass = object.number(0x14);
        frame.inverseMass = 1.0 / frame.mass;
        frame.inertia = vector(object, 0x18);
        frame.gravity = object.number(0x24);
        frame.flags = object.byte(0x30);
        frame.flags2 = object.byte(0x31);
        frame.rest = {f.rest.position, f.rest.rotation};
        frame.jointOffset = vector(object, 0x50);
        frame.fixedPlace = object.byte(0x28);
        frame.tag = object.byte(0x2a);
        frame.follows = object.byte(0x2b);
        frame.signal = object.byte(0x2c);
        frame.damping = object.number(0x64);
        frame.spring = object.number(0x68);
        frame.gain = object.number(0x6c);
        frame.stiffness = object.number(0x88);
        for (uint16_t i = 0; i < 6; i++) frame.ends[i / 2][i % 2] = object.number(static_cast<uint16_t>(0x70 + 4 * i));
        for (const uint32_t s : object.references(0x0c)) {
            frame.shapes.push_back(static_cast<uint32_t>(out.shapes.size()));
            out.shapes.push_back(shape(pack.objects.at(s)));
        }
        out.frames.push_back(std::move(frame));
    }
    if (adjust) adjust(out);
    bundle(out.frames, out.laterSums);
    return out;
}

Materials Materials::parse(std::string_view text) {
    TextReader in(text);
    Materials out;
    out.list.resize(static_cast<size_t>(in.whole()));
    const auto groups = [&in] {
        const auto n = static_cast<size_t>(in.whole());
        if (n > kGroups) throw FormatError("materials: too many groups");
        return n;
    };
    const size_t friction = groups(), bounce = groups(), stick = groups();
    for (Material& m : out.list) {
        m.name = in.quoted();
        m.ratio = in.number();
        m.friction = static_cast<uint32_t>(in.whole());
        m.bounce = static_cast<uint32_t>(in.whole());
        m.stick = static_cast<uint32_t>(in.whole());
        if (m.friction >= friction || m.bounce >= bounce || m.stick >= stick) throw FormatError("material " + m.name + " is in no group");
        m.damage = in.number();
        m.sound = in.whole();
        m.skidSound = in.whole();
        if (!m.skidSound) m.skidSound = m.sound;
    }
    const auto read = [&in](Table& table, size_t n) {
        for (size_t row = 0; row < n; row++)
            for (size_t k = 0; k <= row; k++) table[row][k] = table[k][row] = in.number();
    };
    read(out.friction, friction);
    read(out.stick, stick);
    read(out.bounce, bounce);
    return out;
}

}  // namespace rerun::physics

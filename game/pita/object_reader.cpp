#include "pita/object_reader.h"

namespace rerun::pita {

Reference readReference(ByteReader& in) { return in.bit() ? Reference{in.u32()} : Reference{}; }

References readReferences(ByteReader& in) {
    References out;
    while (in.bit()) out.push_back(in.u32());
    return out;
}

Vec3 readVec3(ByteReader& in) {
    const float x = in.f32(), y = in.f32(), z = in.f32();
    return {x, y, z};
}

FramePose readKeyPose(ByteReader& in) {
    FramePose out;
    out.position = readVec3(in);
    for (float& v : out.rotation) v = in.f32();
    return out;
}

Vertex readVertex(ByteReader& in) {
    Vertex v;
    v.position = readVec3(in);
    for (int16_t& n : v.normal) n = in.i16();
    v.frame = in.u8();
    v.part = in.u8();
    for (int16_t& t : v.uv) t = in.i16();
    return v;
}

// SLES_515.54 at 0x324710. Fixed words and byte groups are both raw
// four-byte units here. Keep contiguous runs together as on Xbox.
static std::span<const RawField> fields(const ClassInfo& info, Layout layout) {
    if (layout == Layout::Xbox) return info.fields;
    static constexpr RawField rod[] = {{0x0d, 0x4b}, {0x16, 0x20}};
    static constexpr RawField ai[] = {{0x18, 0x0b}};
    static constexpr RawField planner[] = {{0x0d, 0x5b}};
    static constexpr RawField controller[] = {{0x0d, 0x1b}};
    static constexpr RawField car[] = {{0x11, 0x53}, {0x1b, 0x20}, {0x1c, 0x20}, {0x1d, 0x20}, {0x1e, 0x20},
                                       {0x1f, 0x20}, {0x20, 0x20}, {0x21, 0x04}, {0x22, 0x0d}};
    static constexpr RawField biped[] = {{0x11, 0xab}, {0x26, 0x20}, {0x27, 0x20}, {0x28, 0x20}, {0x29, 0x02}};
    static constexpr RawField state[] = {{0x0d, 0x33}};
    static constexpr RawField winner[] = {{0x08, 0x0b}};
    static constexpr RawField pack[] = {{0x11, 0x04}, {0x12, 0x04}};
    static constexpr RawField scalar[] = {{0x04, 0x23}};
    if (layout == Layout::GameCube) {
        // GCLE69 at 0x80268628, 24 bytes a class. It stands between the Xbox's and the PS2's
        static constexpr RawField walker[] = {{0x10, 0xab}, {0x25, 0x20}, {0x26, 0x20}, {0x27, 0x20}};
        switch (info.id) {
            case 0x16: return rod;
            case 0x26: return ai;
            case 0x61: return planner;
            case 0x27:
            case 0x0d: return {};
            case 0x3d: return walker;
            case kPackInstance: return pack;
            case 0x5d: return scalar;
            default: return info.fields;
        }
    }
    switch (info.id) {
        case 0x16: return rod;
        case 0x26: return ai;
        case 0x61: return planner;
        case 0x27: return {};
        case 0x2f: return controller;
        case 0x37: return car;
        case 0x3d: return biped;
        case 0x3f: return state;
        case kPackInstance: return pack;
        case 0x5d: return scalar;
        case 0x65: return winner;
        default: return info.fields;
    }
}

void readFields(ByteReader& in, const ClassInfo& info, std::vector<Value>& out, Layout layout) {
    for (const ClassInfo* c = &info; c; c = findClass(c->parent))
        for (const RawField& field : fields(*c, layout)) {
            Value value;
            value.offset = static_cast<uint16_t>(field.offset());
            switch (static_cast<RawKind>(field.kind & 7)) {
                case RawKind::Reference: value.data = readReference(in); break;
                case RawKind::References:
                case RawKind::WeakReferences: value.data = readReferences(in); break;
                case RawKind::Bytes: {
                    std::vector<uint8_t> bytes;
                    if (in.bit()) {
                        const Bytes data = in.bytes(in.count(1));
                        bytes.assign(data.begin(), data.end());
                    }
                    value.data = std::move(bytes);
                    break;
                }
                case RawKind::Words: {
                    const Bytes data = in.bytes((field.kind >> 3) * size_t{4});
                    value.data = std::vector<uint8_t>(data.begin(), data.end());
                    break;
                }
                case RawKind::Text: value.data = in.zstring(); break;
                default: throw FormatError("field of an unknown kind in " + std::string(c->name));
            }
            out.push_back(std::move(value));
        }
}

void readBehaviourFields(ByteReader& in, const BehaviourClass& behaviour, bool shared, std::vector<Value>& out) {
    for (const BehaviourField& field : behaviour.fields) {
        if (field.shared != shared) continue;
        Value value;
        value.name = field.name;
        value.offset = field.offset;
        switch (field.kind) {
            case BehaviourKind::Int: value.data = static_cast<int32_t>(in.u32()); break;
            case BehaviourKind::Float: value.data = in.f32(); break;
            case BehaviourKind::Vec3: value.data = readVec3(in); break;
            case BehaviourKind::Messages: value.data = readReferences(in); break;
            case BehaviourKind::Bool: value.data = in.u8() != 0; break;
            case BehaviourKind::Byte: value.data = static_cast<int32_t>(in.u8()); break;
            case BehaviourKind::Text:
            case BehaviourKind::PackName: value.data = in.zstring(); break;
            case BehaviourKind::Texture:
            case BehaviourKind::Sound:
            case BehaviourKind::Reference: value.data = readReference(in); break;
            case BehaviourKind::FloatPair: {
                const float a = in.f32(), b = in.f32();
                value.data = std::array<float, 2>{a, b};
                break;
            }
        }
        out.push_back(std::move(value));
    }
}

}  // namespace rerun::pita

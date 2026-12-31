#include <cmath>
#include <cstdio>
#include <zlib.h>

#include "io/text.h"
#include "pita/arena_poses.h"
#include "pita/object_reader.h"
#include "pita/pack.h"

namespace rerun::pita {
namespace {

struct PoseTable {
    uint32_t crc;
    size_t size;
    Bytes changes;
    // One DS2 rotation differs by more than a unit.
    uint32_t exception = kNothing;
    int dx = 0, dy = 0, dz = 0;
};

#include "pita/arena_poses.inc"
#include "pita/xbox_poses.inc"

const PoseTable* poseTable(Bytes file, std::span<const PoseTable> tables);
const PoseTable* laterPoses(Bytes file) {
    const PoseTable* const found = poseTable(file, kLaterArenas);
    return found ? found : poseTable(file, kXboxArenas);
}

const PoseTable* poseTable(Bytes file, std::span<const PoseTable> tables) {
    for (const auto& table : tables)
        if (table.size == file.size() && crc32(0, file.data(), static_cast<uInt>(file.size())) == table.crc) return &table;
    return nullptr;
}

// Apply offsets to the packed components separately. A carry from a
// negative x into y would also change the low bits of the decoded z.
uint32_t correctPose(FramePose& pose, uint32_t rotation, const PoseTable& table, uint32_t instance) {
    const uint8_t code = table.changes[instance];
    for (unsigned i = 0; i < 3; ++i)
        if (code & (1u << i)) pose.position[i] -= 0.03125f;
    constexpr int delta[] = {0, 1, -1};
    const unsigned turns = code >> 3;
    const bool special = instance == table.exception;
    const int dx = special ? table.dx : delta[turns % 3];
    const int dy = special ? table.dy : delta[turns / 3 % 3];
    const int dz = special ? table.dz : delta[turns / 9];
    return ((rotation + dx) & 1023u) | ((((rotation >> 10) + dy) & 2047u) << 10) | (((rotation >> 21) + dz) << 21);
}

// 0x1770d0 and 0x176f40: identity, or x in 10 bits and y and z in 11, w from the length. The Xbox leaves the bits of x below y and those of both below z.
// The later versions take them away, and the last one of z with them (PS2 0x21c160, HD 0x20798c)
Quat packedRotation(uint32_t v, bool later) {
    if (!v) return {1, 0, 0, 0};
    constexpr float kUnit = 1.0f / 2147483648.0f;
    const float x = static_cast<float>(static_cast<int32_t>(v << 22)) * kUnit;
    const float y = static_cast<float>(static_cast<int32_t>((v << 11) & (later ? 0xffe00000u : ~0u))) * kUnit;
    const float z = static_cast<float>(static_cast<int32_t>(v & (later ? 0xffc00000u : ~0u))) * kUnit;
    const float rest = 1.0f - (z * z + y * y + x * x);
    if (rest > 0) return {std::sqrt(rest), x, y, z};
    const float scale = 1.0f / std::sqrt(x * x + y * y + z * z);  // 0x1e2810 makes it one long again
    return {0, x * scale, y * scale, z * scale};
}

// 0x176d60: steps of 1/32 within 1024 of the middle
Vec3 readPackedPosition(ByteReader& in) {
    Vec3 out;
    for (float& v : out) v = static_cast<float>(in.u16()) * 0.03125f - 1024.0f;
    return out;
}

const ClassInfo* need(uint32_t id) {
    const ClassInfo* info = findClass(id);
    if (!info) throw FormatError("unknown class " + std::to_string(id));
    return info;
}

class InstanceReader {
public:
    InstanceReader(Bytes file, const PackFinder& packs, bool later = false) : in_(file), packs_(packs), later_(later) {}

    Level read(bool level, const PoseTable* poses = nullptr) {
        uint32_t trees = 1;
        if (level) {
            add(need(kRtLevel), kNothing);
            trees = in_.u16();
        }
        for (uint32_t i = 0; i < trees; i++) readTree(kNothing, 0);
        if (poses && layout_ != Layout::HD && poses->changes.size() == out_.instances.size()) poses_ = poses;
        const uint16_t extra = layout_ == Layout::Xbox ? in_.u8() : in_.u16();
        for (uint16_t i = 0; i < extra; i++) {
            const ClassInfo* info = need(in_.u16());
            if (info->id == kPackInstance) throw FormatError("a pack that hangs nowhere in the level");
            add(info, kNothing);
        }

        for (uint32_t i = 0; i < out_.objects.size(); i++) readData(i);
        for (uint32_t i = 0; i < out_.objects.size(); i++) finish(i);
        if (in_.left()) throw FormatError("level has " + std::to_string(in_.left()) + " bytes left");
        return std::move(out_);
    }

private:
    InstanceObject& add(const ClassInfo* info, uint32_t instance) {
        InstanceObject object;
        object.info = info;
        object.instance = instance;
        out_.objects.push_back(std::move(object));
        sources_.push_back({});
        return out_.objects.back();
    }

    // 0x18d010
    void readTree(uint32_t parent, uint8_t parentFrame, int depth = 0) {
        if (depth > kDeepest) throw FormatError("packs hung on each other without an end");
        const std::string name = in_.zstring();
        const auto found = packs_.find(lowerText(name));
        if (found == packs_.end()) throw FormatError("needs the pack " + name);
        const Pack& pack = *found->second;
        if (out_.instances.empty()) layout_ = pack.layout;
        if (layout_ != pack.layout) throw FormatError("mixed pack layouts in a level");
        const uint32_t self = static_cast<uint32_t>(out_.instances.size());
        Instance instance;
        instance.pack = &pack;
        instance.parent = parent;
        instance.parentFrame = parentFrame;
        instance.firstObject = static_cast<uint32_t>(out_.objects.size());
        instance.motions.resize(pack.frames.size());
        out_.instances.push_back(std::move(instance));

        add(need(kPackInstance), self);
        for (uint32_t i = 0; i < pack.frames.size(); i++) {
            add(need(kFrameInstance), self);
            add(need(kMotionClasses[pack.frames[i].motion]), self);
            sources_.back().frame = i;
        }
        for (const uint32_t index : pack.functions) {
            const Object& shared = pack.objects.at(index);
            if (!shared.info) throw FormatError("pack " + name + " lacks a behaviour");
            const ClassInfo* info = shared.behaviour ? need(shared.behaviour->instanceClass) : findClass(shared.info->name.substr(3));
            if (!info) throw FormatError("no instance class for " + std::string(shared.info->name));
            add(info, self).behaviour = shared.behaviour;
            sources_.back().shared = &shared;
        }
        while (in_.bit()) {
            const uint8_t frame = in_.u8();
            readTree(self, frame, depth + 1);
        }
    }

    void readData(uint32_t index) {
        InstanceObject& object = out_.objects[index];
        const ClassInfo& info = *object.info;
        readFields(in_, info, object.values, layout_);
        if (isA(info, kFunc)) {
            object.switchedOff = in_.bit();
            object.debug = in_.bit();
            if (object.behaviour) readBehaviourFields(in_, *object.behaviour, false, object.values);
            if (info.id == kRod) object.values.push_back({"", 0x20, readReference(in_)});
            if (object.behaviour && object.behaviour->name == "dwSpeedLiner") readSpeedLines(index);
        } else if (info.id == kRtLevel) {
            object.levelRecords.resize(in_.u16());
            for (LevelRecord& r : object.levelRecords) {
                r.reference = readReference(in_).index;
                for (uint8_t& b : r.bytes) b = in_.u8();
                for (uint32_t& w : r.words) w = in_.u32();
            }
            object.levelLists.resize(layout_ == Layout::Xbox ? 6 : 14);
            for (References& list : object.levelLists) list = readReferences(in_);
        } else if (info.id == kPackInstance) {
            FramePose& pose = out_.instances[object.instance].pose;
            pose.position = readPackedPosition(in_);
            uint32_t rotation = in_.bit() ? in_.u32() : 0;
            if (poses_) rotation = correctPose(pose, rotation, *poses_, object.instance);
            out_.instances[object.instance].packedTurn = rotation;
            pose.rotation = packedRotation(rotation, later_);
        } else if (sources_[index].frame != kNothing) {
            MotionState& motion = out_.instances[object.instance].motions[sources_[index].frame];
            if (isA(info, kDof1)) {
                for (float& v : motion.value)
                    if (in_.bit()) v = in_.f32();
            } else if (isA(info, kDof33)) {
                for (Vec3& v : motion.turnAndMove)
                    if (in_.bit()) v = readVec3(in_);
            } else if (isA(info, kDof30)) {
                if (in_.bit()) motion.turnAndMove[0] = readVec3(in_);
            }
        }
    }

    // 0x59900: as many lines as the shared half says
    void readSpeedLines(uint32_t index) {
        if (!in_.bit()) return;
        const Value* count = sources_[index].shared->find("emiterCount");
        const int32_t lines = count ? std::get<int32_t>(count->data) : 0;
        for (int32_t i = 0; i < lines; i++) {
            SpeedLine line;
            line.from = readVec3(in_);
            line.to = readVec3(in_);
            line.frame = in_.u8();
            out_.objects[index].speedLines.push_back(line);
        }
    }

    // What two kinds of motion read only after everything else is there (message 3)
    void finish(uint32_t index) {
        const InstanceObject& object = out_.objects[index];
        const uint32_t frame = sources_[index].frame;
        if (frame == kNothing) return;
        Instance& instance = out_.instances[object.instance];
        if (object.info->id == kDof03 && in_.bit()) instance.motions[frame].turnAndMove[0] = readVec3(in_);
        const bool top = instance.pack->frames[frame].parent == Frame::kNoParent && instance.parent == kNothing;
        if (object.info->id == kDofFpsPlayer && top) instance.motions[frame].extra = in_.f32();
    }

    static constexpr int kDeepest = 64;  // more than any level of the discs needs

    struct Source {
        uint32_t frame = kNothing;
        const Object* shared = nullptr;
    };

    Layout layout_ = Layout::Xbox;
    const PoseTable* poses_ = nullptr;
    ByteReader in_;
    const PackFinder& packs_;
    bool later_ = false;  // the turns as the later versions read them
    Level out_;
    std::vector<Source> sources_;  // beside out_.objects
};

}  // namespace

Level readBatch(Bytes file, const PackFinder& packs) { return InstanceReader(file, packs).read(false); }
Level readLevel(Bytes file, const PackFinder& packs) { return InstanceReader(file, packs).read(true, poseTable(file, kBossBash)); }
Level readOverdriveArena(Bytes file, const PackFinder& packs) { return InstanceReader(file, packs, true).read(true, laterPoses(file)); }
Level readOverdriveBatch(Bytes file, const PackFinder& packs) { return InstanceReader(file, packs, true).read(false, poseTable(file, kLaterBatches)); }
Quat arenaTurn(uint32_t packed, bool later) { return packedRotation(packed, later); }

LevelSettings levelSettings(const Level& level) {
    if (level.objects.empty() || !level.objects[0].info || level.objects[0].info->id != kRtLevel) throw FormatError("the level has no settings");
    const InstanceObject& own = level.objects[0];
    LevelSettings out;
    for (const Value& value : own.values) {
        if (const auto* messages = std::get_if<References>(&value.data); messages && value.offset == 0x10) {
            for (const uint32_t index : *messages) {
                const InstanceObject& message = level.objects.at(index);
                if (!message.info || message.info->name != "rtm_text") continue;
                for (const Value& text : message.values)
                    if (const auto* line = std::get_if<std::string>(&text.data)) out.commands.push_back(*line);
            }
        }
        const auto* bytes = std::get_if<std::vector<uint8_t>>(&value.data);
        if (!bytes || value.offset != 0x2c) continue;
        ByteReader in(*bytes);
        std::array<float, 13> words;
        for (float& w : words) w = in.f32();
        out.middle = {words[0], words[1], words[2]};
        out.half = {words[3], words[4], words[5]};
        out.surroundings = {words[8], words[7], words[6]};
        out.gravity = {words[9], words[10], words[11]};
        out.farthest = words[12];
    }
    for (size_t mode = 0; mode < kGameModes; mode++) {
        out.without[mode] = own.levelLists.at(mode * 2);
        out.silent[mode] = own.levelLists.at(mode * 2 + 1);
    }
    for (const std::string& line : out.commands) {
        const size_t space = line.find(' ');
        if (space == std::string::npos) continue;
        const std::string name = lowerText(line.substr(0, space));
        const char* rest = line.c_str() + space;
        Vec3 v;
        if (unsigned colour = 0; name == "background_color" && std::sscanf(rest, " %x", &colour) == 1) out.background = colour;
        if (unsigned room = 0; name == "setreverb" && std::sscanf(rest, " %x", &room) == 1) out.echo = room;
        if (name == "light_dir" && std::sscanf(rest, " \"%f %f %f", &v[0], &v[1], &v[2]) == 3) out.light = v;
        if (name == "introcamerac" && std::sscanf(rest, " \"%f %f %f", &v[0], &v[1], &v[2]) == 3) out.openingFrom = v;
    }
    return out;
}

}  // namespace rerun::pita

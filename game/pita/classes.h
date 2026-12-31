#pragma once
// The original keeps a record for every class it can load from a file: its number, its parent and a list of its
// fields. Behaviours ("custom classes") add fields with names. The readers for packs and levels work from these lists.
#include <cstdint>
#include <span>
#include <string_view>

namespace rerun::pita {

// Class numbers as the files hold them; only those the code names
enum ClassId : uint8_t {
    kNoClass = 0x00,
    kSpawnPoint = 0x19,
    kRtLevel = 0x0a,
    kSharedKeyFrame = 0x0e,
    kRod = 0x17,
    kSharedFactory = 0x1a,
    kSharedFunc = 0x33,
    kFunc = 0x34,
    kPackInstance = 0x44,
    kSharedFrame = 0x45,
    kDof33 = 0x48,
    kDof1 = 0x4a,
    kDof30 = 0x4d,
    kDof03 = 0x4e,
    kDofFpsPlayer = 0x50,
    kSharedPack = 0x58,
    kFrameInstance = 0x59,
    kTexture = 0x5a,
    kMesh = 0x5f,
    kSound = 0x60,
};

// Bits 0 to 2: what is stored; the bits above: number of words (kind Words) or whether a reference owns its object
struct RawField {
    uint8_t word;
    uint8_t kind;
    uint32_t offset() const { return word * 4u; }
};
enum class RawKind : uint8_t { Reference = 0, References = 1, Bytes = 2, Words = 3, WeakReferences = 4, Text = 5 };

struct ClassInfo {
    uint8_t id;
    uint8_t parent;  // 0: none
    std::string_view name;
    std::span<const RawField> fields;
};

enum class BehaviourKind : uint8_t { Int, Float, Vec3, Messages, Bool, Byte, Text, PackName, Texture, Sound, FloatPair, Reference };

struct BehaviourField {
    std::string_view name;
    BehaviourKind kind;
    uint8_t id;
    bool shared;  // one value for all users of the behaviour ("l1"), else one per instance ("l0")
    uint16_t offset;
};

struct BehaviourClass {
    std::string_view name;
    uint8_t sharedClass;    // class of the half that is stored in the pack
    uint8_t instanceClass;  // class of the half that is stored with an instance
    std::span<const BehaviourField> fields;
};

std::span<const ClassInfo> classes();
std::span<const BehaviourClass> behaviours();

const ClassInfo* findClass(uint32_t id);
const ClassInfo* findClass(std::string_view name);
const BehaviourClass* findBehaviour(std::string_view name);
const BehaviourClass* overdriveBehaviour(std::string_view name);
const BehaviourClass* gameCubeBehaviour(std::string_view name);  // as in its files
bool isA(const ClassInfo& info, uint8_t id);

}  // namespace rerun::pita

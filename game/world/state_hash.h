#pragma once
// One number for everything that a step can change: two runs that agree in it every second are the same run.
#include <array>
#include <bit>
#include <cstdint>
#include <string_view>
#include <vector>

#include "physics/space.h"
#include "world/object.h"

namespace rerun::world {

struct Scalar;

class StateHash {
public:
    void byte(uint8_t v) { hash_ = (hash_ ^ v) * 0x100000001b3u; }
    void word(uint64_t v, int bytes) {
        for (int i = 0; i < bytes; i++) byte(static_cast<uint8_t>(v >> (8 * i)));
    }
    void add(bool v) { byte(v); }
    void add(uint8_t v) { byte(v); }
    void add(uint16_t v) { word(v, 2); }
    void add(uint32_t v) { word(v, 4); }
    void add(int32_t v) { word(static_cast<uint32_t>(v), 4); }
    void add(float v) { word(std::bit_cast<uint32_t>(v), 4); }
    void add(physics::f32 v) { add(v.value()); }
    void add(const physics::V3& v) { add(v.x), add(v.y), add(v.z); }
    void add(const physics::Q4& q) { add(q.w), add(q.x), add(q.y), add(q.z); }
    void add(const physics::Pose& p) { add(p.position), add(p.turn); }
    void add(const physics::Motion& m) { add(m.linear), add(m.angular); }
    void add(std::string_view text) {
        for (const char c : text) byte(static_cast<uint8_t>(c));
        byte(0);
    }
    // Things by their number, never by address
    void add(const Object* object) { add(object ? object->id : 0xffffffffu); }
    template <typename T>
    void add(const Ref<T>& r) { add(static_cast<const Object*>(r.get())); }
    template <typename T>
    void add(const Weak<T>& r) { add(static_cast<const Object*>(r.get())); }
    template <typename T>
    void add(const std::vector<T>& list) {
        add(static_cast<uint32_t>(list.size()));
        for (const T& item : list) add(item);
    }

    uint64_t value() const { return hash_; }

private:
    uint64_t hash_ = 0xcbf29ce484222325u;
};

}  // namespace rerun::world

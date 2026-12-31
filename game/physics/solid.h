#pragma once
// Shapes in the world: where their points are now and a step later, and the room they take.
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "physics/body_data.h"
#include "physics/space.h"

namespace rerun::physics {

struct Frame;

// Least and most of a thing along twelve directions: the axes, the diagonals of the planes between them, the diagonals of the cube
// (0x1e5480 to 0x1e5cf0). The order is the original's: x, y, z, xy; -x+y, x+z, -x+z, y+z; x+y+z, -x-y+z, -x+y+z, x-y+z.
struct Extent {
    static constexpr size_t kWays = 12;
    std::array<f32, kWays> low, high;

    Extent() { clear(); }
    void clear() { low.fill(65536.0), high.fill(-65536.0); }  // 0x1e5480
    void start(const V3& p);                                    // 0x1e5c20
    void grow(const V3& p);                                     // 0x1e5940
    void grow(const Extent& e);                                 // 0x1e58d0
    void widen(double by);                                      // 0x1c9360
    // 0x1e54b0: touching is not enough
    bool meets(const Extent& e) const {
        // Most are apart along one of the first four. As single floats, four at a time
        const auto apart = [&](size_t from) {
            int32_t any = 0;
            for (size_t i = from; i < from + 4; i++) any |= -int32_t{high[i].value() <= e.low[i].value()} | -int32_t{e.high[i].value() <= low[i].value()};
            return any != 0;
        };
        return !apart(0) && !apart(4) && !apart(8);
    }
    bool inside(const Extent& e) const;                         // 0x1e5520
    bool holds(const V3& p) const;                              // 0x1e5cf0

private:
    void take(const std::array<f32, kWays>& l, const std::array<f32, kWays>& h);
};

// What separates two extents best, or holds them together least
struct Parting {
    V3 way;   // to `from`, out of `other`
    f32 gap;  // below 0: they lie in each other
};
Parting parting(const Extent& from, const Extent& other);                   // 0x1e6330
Parting parting(const Extent& from, const Extent& other, V3& point);        // 0x1e65f0: `way` out of `from`; the point on it half way into the other

// The points that span a shape, in its frame (cld_prim's v6): what they span reaches Shape::radius further.
// The shape's own, or made in `room`
std::span<const V3> spanOf(const Shape& shape, std::array<V3, 6>& room);

// A shape of a frame in the world (0x70 bytes in the original)
struct Solid {
    Extent extent;                // +00
    Frame* frame = nullptr;       // +60
    const Shape* shape = nullptr;
    std::shared_ptr<const std::vector<Shape>> own;  // `shape` is one of these: they stay as long as this
    uint32_t serial = 0;          // no other solid has it
    f32 margin;                   // +64: it reaches so much further than its points
    uint8_t contactClass = 0;     // +68 bits 0, 1
    bool moves = false;           // +68 bit 28: two places for each point, now and a step later
    int32_t leaf = -1;            // +68 bits 14 to 27: where it stands in the tree of the still ones
    std::vector<V3> points;       // +6c

    void refresh(uint8_t contactClass, double ahead, bool defer = false);  // a part of 0x1ca4a0: from the frame's pose and speed
    // In moving packs the three axis bounds are exact. Only finish the diagonals of a
    // large solid when a candidate reaches its enclosing ball, using the same points.
    bool meets(Solid& other) {
        if (!extent.meets(other.extent)) return false;
        if (!deferred_ && !other.deferred_) return true;
        if (deferred_) measure();
        if (other.deferred_) other.measure();
        return extent.meets(other.extent);
    }
    void measure();                                    // 0x1c9d00
    // A moving one between now and a part of the look-ahead, or, time 0, as it stands now (0x1caa30). Has no frame.
    void from(const Solid& other, double time);

private:
    // What the points were made of the last time: if it is the same they are, too. Not for a shape that bends
    struct Made {
        Pose pose;
        Motion speed;
        double ahead = 0;
        bool still = false;
        bool same(const Frame& of, double ahead) const;
    } made_;
    bool known_ = false, deferred_ = false;
    void ball();
};

}  // namespace rerun::physics

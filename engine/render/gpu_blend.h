#pragma once
// Pictures between two steps of a game. The simulation runs at a fixed rate and records one frame (render/gpu.h) each
// time; what moved in it is marked with a key that stays the same from step to step (Device::Follow). Here the marked
// data of the last two frames is brought together, and for a moment between them the newer frame's bytes are blended
// towards the older one's. The game does nothing for such a picture and can't notice it: a frame is only drawn again
// with other matrices.
//
// Nothing is blended that neither says itself where it was nor has a partner in the older frame (it has just appeared),
// that moved farther than its limit or leapt from where it stood (it was put somewhere else), or in a frame that began
// with a cut (Device::Cut).
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "render/gpu.h"

namespace rerun::gpu {

class Blend {
public:
    // Finds the partners. `older` may be null. Both have to stay as they are until the next call. `again`: the newer one shows the same step as at
    // the last call
    void Prepare(const Frame* older, const Frame& newer, const std::vector<VertexLayout>& layouts, bool again = false);
    // Writes what is different at `fraction` (0: older, 1: newer) over copies of the newer frame's streams
    void Apply(float fraction, uint8_t* uniforms, uint8_t* vertices) const;
    size_t Count() const { return jobs_.size() + growths_.size(); }
    // After that: the main view turned by a later camera, `moved` as in Device::SetLate, and what marks places with it
    static void Late(const Frame& frame, const float* moved, uint8_t* uniforms, uint8_t* vertices);

    // The parts, for tests. A matrix is three rows of four: the columns are the axes and the place.
    // `axle`: 0, or for a wheel 1 to 3: the axis that it turns about, wherever that goes meanwhile.
    static void Rigid(const float* a, const float* b, int axle, float t, float* out);
    // `axes`: two matrices, how the shape's frame stood and stands. What a wheel's rim is made of turns with it: the straight way
    // from one side to the other leads through the hub
    static void Bent(const float* a, const float* b, const float* axes, int axle, float t, float* out);
    static constexpr int kBent = 27;  // vectors
    // Rows of view * projection, then the eye
    static void View(const float* a, const float* b, float t, float* out);

private:
    struct Job {
        Moving::Kind kind;
        uint8_t inputs, group;
        uint16_t layout, stride;
        uint32_t from, to, bytes;  // offsets into the older and the newer stream
        float limit;
        bool within = false;       // `from` is in the newer stream too
        bool earlier = false;      // `from` is in the newer frame's `earlier`
    };
    void Match(const Moving& a, const Moving& b, uint64_t name, const Frame& older, const Frame& newer);
    void MatchElements(const Frame& older, const Frame& newer);
    void Vertices(const Job& j, float t, uint8_t* out) const;
    // The first `count` elements are new: each gets drawn at its own moment of the step, in the place and the colour that
    // the next one, which was there before, has on its way
    struct Growth {
        uint16_t layout, stride;
        uint8_t group;
        uint32_t count, at, from;  // `from`: of the next one, in the older stream
        float limit;
    };
    void Grow(const Growth& g, float t, uint8_t* out) const;

    const Frame *older_ = nullptr, *newer_ = nullptr;
    const std::vector<VertexLayout>* layouts_ = nullptr;
    std::vector<Job> jobs_;
    std::vector<Growth> growths_;
    std::unordered_map<uint64_t, float> ways_, waysBefore_;  // how far the moving things went in the last two steps
};

}  // namespace rerun::gpu

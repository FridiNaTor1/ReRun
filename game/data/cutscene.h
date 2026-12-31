#pragma once
// .cut: a cutscene recorded frame by frame, 30 a second: the camera, and the shape of everything that moves.
// The packs it moves are in the .pix of the same name. Player in the original: 0x158c0, 0x14e90 (start), 0x14100 (frame).
#include <array>
#include <cstdint>
#include <vector>

#include "io/byte_reader.h"
#include "pita/pack.h"

namespace rerun {

struct CutsceneCamera {
    Vec3 position{};
    std::array<float, 9> axes{};  // left, up, forward
    float fieldOfView = 0;        // radians
    float nearest = 0, farthest = 0;  // in the file, but not used (0x10e140)
    Vec3 light{};
};

struct CutsceneTrack {
    enum Kind : uint32_t { Still = 0, Morphed = 1, Posed = 2 };
    // Where a vertex of the mesh goes: the sum over its bones, up to the first weight of 0 (0x1683f0)
    struct PosedVertex {
        std::array<float, 4> weight;
        std::array<uint32_t, 4> bone;  // 0xffffffff: none
    };
    Kind kind = Still;
    std::vector<uint32_t> outlineVertices, shadowVertices;  // which mesh vertex each joined position is
    std::vector<PosedVertex> vertices;
    uint32_t bones = 0;
};

struct BonePose {
    Vec3 position{};
    std::array<float, 9> axes{};
};

struct CutsceneShape {
    bool visible = false;
    uint32_t sameAs = 0;                    // Morphed without vertices: takes the shape of this track
    std::vector<pita::Vertex> vertices;     // Morphed
    std::vector<std::array<int16_t, 3>> outlineNormals;
    std::vector<BonePose> bones;            // Posed
};

struct CutsceneFrame {
    std::vector<CutsceneShape> shapes;  // one per track
};

class Cutscene {
public:
    // `packs`: the level's packs. The file needs their meshes to know its own sizes.
    static Cutscene parse(std::vector<uint8_t> file, const std::vector<const pita::Pack*>& packs);

    size_t frameCount() const { return cameras_.size(); }
    const CutsceneCamera& camera(size_t frame) const { return cameras_[frame]; }
    const std::vector<CutsceneTrack>& tracks() const { return tracks_; }
    const std::vector<const pita::Pack*>& packs() const { return packs_; }  // of the tracks
    CutsceneFrame frame(size_t index) const;

private:
    struct Place {
        size_t at = 0;
        uint32_t packed = 0, size = 0;
    };
    std::vector<uint8_t> file_;
    std::vector<CutsceneCamera> cameras_;
    std::vector<Place> places_;
    std::vector<CutsceneTrack> tracks_;
    std::vector<const pita::Pack*> packs_;
};

}  // namespace rerun

#pragma once
// What the arenas' and cars' functions draw into the air themselves, in triangles that they make for each picture: cables, the
// lines behind fast things, rain, mist, sparks and splashes
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/disc.h"
#include "render/gpu.h"
#include "view/air.h"
#include "view/drawing.h"
#include "view/scene.h"
#include "world/picture.h"

namespace rerun::view {

class Effects {
public:
    Effects();
    ~Effects();
    Effects(const Effects&) = delete;
    Effects& operator=(const Effects&) = delete;

    void use(const LevelData& data);

    // For Scene::draw. All of it has to stay until that is done
    struct View {
        const world::Picture& picture;
        size_t player = 0;
        const Camera& camera;
        float aspect = 1;
        const Scene::Look& look;
        std::span<const Posed> things = {};  // of the same step
        gpu::Draw* skids = nullptr;  // same geometry in every view of this picture
    };
    Scene::Others of(const View& view);

private:
    struct Corner {
        AirCorner at;
        uint32_t colour;  // red lowest
    };
    struct Texture {
        gpu::Handle picture = 0;  // 0: the arena does not have it
        uint32_t sampler = 0;
        pita::TextureLook look;
    };
    gpu::Draw airDraw(const Texture& texture, bool light) const;
    // corners_; with `group` ids_ has a number for each so many of them, that stays the same from step to step
    // `before`: the same corners one step ago, when the drawing knows them itself; then `key` is not used
    void triangles(const Texture& texture, uint32_t viewAt, uint64_t key, uint8_t group = 0, const std::vector<Corner>* before = nullptr, bool light = false);
    // 0x124e90: what the colour of the corners becomes; `bright` and `cover` are the texture's
    static uint32_t colourOf(const Texture& texture, uint32_t colour, float bright, float cover, const Vec3& surroundings);
    static uint32_t colourOf(const Texture& texture, uint32_t colour, const Scene::Look& look);
    void strip(std::span<const Edge> edges, uint32_t colour);  // into corners_
    Texture texture(const pita::Object& object);
    void rods(const View& view, uint32_t viewAt);
    void lines(const View& view, uint32_t viewAt);
    void skids(const View& view, uint32_t viewAt);
    void stunts(const View& view, uint32_t viewAt);
    void flashes(const View& view, uint32_t viewAt);
    void rings(const View& view, uint32_t viewAt);
    void beams(const View& view, uint32_t viewAt);
    void bolts(const View& view, uint32_t viewAt);
    void glows(const View& view, uint32_t viewAt);
    void suctions(const View& view, uint32_t viewAt);
    void saws(const View& view, uint32_t viewAt);
    void whirls(const View& view, uint32_t viewAt);
    void ghosts(const View& view, uint32_t viewAt);
    void fumes(const View& view, uint32_t viewAt);
    void sprites(const View& view, pita::TextureLook::Blend blend, uint32_t viewAt);
    void fog(const View& view, const world::SeenFog& seen, uint32_t viewAt);
    void rain(const View& view, const world::SeenRain& seen, uint32_t viewAt);

    const LevelData* data_ = nullptr;
    std::unordered_map<std::string, gpu::Handle> pictures_;
    Texture tread_;  // HD fogLin (0x1d1ea0)
    Texture line_, rod_, glow_;  // that the program makes itself (0x127750; the later versions' third one PS2 0x24b780)
    gpu::Handle program_ = 0, pencil_ = 0;
    Drawing drawing_ = Drawing::Cartoon;
    uint16_t layout_ = 0;
    std::vector<Corner> corners_;
    std::vector<uint64_t> ids_;
    std::vector<RainDrop> drops_;
};

}  // namespace rerun::view

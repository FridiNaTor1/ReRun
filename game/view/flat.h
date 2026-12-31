#pragma once
// Flat things on the screen: pictures of the disc and areas of one colour, for menus and the head-up display. Lines of text: view/text.h.
// Everything goes in pixels of the target from its top left corner; the original's screen is 640 x 480. Draw between Begin and End of a
// frame, after the scene: what comes later covers what came before.
#include <array>
#include <string>
#include <string_view>
#include <unordered_map>

#include "data/disc.h"
#include "render/gpu.h"

namespace rerun::view {

struct Picture {
    gpu::Handle texture = 0;
    float width = 0, height = 0;
};

struct Box {
    float x = 0, y = 0, width = 0, height = 0;
};

using Colour = std::array<float, 4>;

class Flat {
public:
    explicit Flat(const Disc& disc);
    void pictureHeight(int pixels);
    // The player's choice for all lines of text (view/text.h): the letters of the installed version, where it has them
    void originalLetters(bool use) { originalLetters_ = use; }
    bool originalLetters() const { return originalLetters_; }
    ~Flat();
    Flat(const Flat&) = delete;
    Flat& operator=(const Flat&) = delete;

    // A file of the disc by its path, piLaunch\loading.dds: .dds, .tga or .bmp. Kept until the end
    const Picture& picture(const std::string& path);
    // One of a level's or the shared textures by its name, hudarrow; null if `data` has none
    const Picture* texture(const LevelData& data, const std::string& name);

    // Only ours, for HUD meshes that have their own handling of disc textures; null if there is none
    const Picture* drawing(std::string_view name);

    // One of our own, under a name that nothing on the disc has
    bool has(const std::string& name) const { return pictures_.contains(name); }
    const Picture& add(const std::string& name, const Image& image) { return keep(name, image); }

    struct Style {
        Colour colour{1, 1, 1, 1};     // times the picture
        Box part{0, 0, 1, 1};          // of the picture, 1 = whole; a negative width mirrors
        float turn = 0;                // radians, clockwise, about the middle
        bool add = false;              // adds its light instead of covering
        bool solid = false;            // covers whole, whatever the picture says about seeing through it
        bool repeat = false;           // `part` goes past the picture: it starts again there
        uint64_t key = 0;              // the same in each step for what moves: pictures between two steps have it between
    };
    void draw(const Picture& picture, const Box& box, const Style& style, int width, int height);
    void draw(const Picture& picture, const Box& box, int width, int height) { draw(picture, box, Style(), width, height); }
    void fill(const Box& box, const Colour& colour, int width, int height, float turn = 0, uint64_t key = 0);

    // Rounded controls in drawable pixels. Badge symbols are shared with badge.frag.
    enum class Symbol { None, Pause, Up, Down, Left, Right, Boost, Horn, Shout, Target, Throw, Stick, Camera };
    void badge(const Box& box, float border, const Colour& tint, Symbol symbol, int width, int height);

    using Corner = std::array<float, 4>;  // x, y, u, v
    // Only position moves. A growing letter can occupy a different rectangle on the font sheet at every step.
    static gpu::VertexLayout cornerLayout() {
        gpu::VertexLayout layout;
        layout.stride = {sizeof(Corner), 0};
        layout.Add(0, 0, gpu::Attribute::Float2, 0);
        layout.Add(1, 0, gpu::Attribute::Float2, 2 * sizeof(float));
        return layout;
    }
    // Triangles of one texture; Text uses it too
    void triangles(const Corner* corners, size_t count, gpu::Handle texture, const Colour& colour, bool add, int width, int height,
                   bool repeat = false, uint64_t key = 0, bool solid = false);

private:
    const Picture& keep(const std::string& key, const Image& image);

    const Disc& disc_;
    int height_ = 480;
    bool originalLetters_ = false;
    std::unordered_map<std::string, Picture> drawings_;
    std::unordered_map<std::string, Picture> pictures_;
    Picture white_;
    gpu::Handle program_ = 0, badge_ = 0;
    uint16_t layout_ = 0;
};

}  // namespace rerun::view

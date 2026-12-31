#pragma once
// Draws a page in the places of the original's screen, 640 x 480, on a picture of any size: 4:3 stays in the middle, and what
// has more to show goes on to the edges (left() to right(), top() to bottom()).
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include "data/disc.h"
#include "view/flat.h"
#include "shell/bindings.h"
#include "view/text.h"

namespace rerun::shell {

using Argb = uint32_t;
// The pages' colours (0x2b8ae8 to 0x2b8b40)
namespace colour {
constexpr Argb kWarning = 0xffc66835, kTrademark = 0xffeae035, kPage = 0xff676571, kPanel = 0xff4e4b54, kPicture = 0xfeffffff, kBlack = 0xff000000,
               kWhite = 0xffffffff, kDarkGreen = 0xff19320e, kGreen = 0xff44c700, kDisabled = 0xff808080;
}  // namespace colour

struct PictureLook {
    Argb colour = colour::kPicture;
    std::array<float, 4> part{0, 0, 1, 1};  // left, top, right, bottom of the picture that is shown
    float turn = 0;                         // radians, clockwise
    bool solid = false;                     // without what the picture says about seeing through it
    bool add = false;                       // adds its light
    bool repeat = false;                    // `part` goes past the picture
    uint64_t key = 0;                       // over a match: as view::Flat::Style::key
};

struct Lettering {
    float scale = 0.75f;
    bool centred = false;  // each line about x
    bool shadow = false;
    float wide = 1;      // pressed together or drawn out
    bool small = false;  // the narrower lines of CelDamageS_16; the original says at each text which font it takes
    float apart = 1;     // of the way from one line to the next (0x2a3030)
    uint64_t key = 0;    // as PictureLook::key
    float maxWidth = 0;  // horizontal room in this canvas, zero for unconstrained text
    float buttonScale = 1;  // the sign-in pulse changes only the picture, keeping the text still
};

// The keys of the menus that pages have a picture for
enum class Menu : uint8_t { Accept, Back, Again, Start, Friends };
// Whose, and how far turned to be seen: 1 from the front, 0 from the edge
struct MenuButtons {
    input::Family family = input::Family::Xbox;
    float turned = 1;
};

class Canvas {
public:
    Canvas(view::Flat& flat, view::Text& font, view::Text& small, const LevelData& data) : flat_(flat), font_(font), small_(small), data_(data) {}
    void size(int width, int height);

    float left() const { return -away_[0] / scale_; }
    float right() const { return (static_cast<float>(width_) - away_[0]) / scale_; }
    float top() const { return -away_[1] / scale_; }
    float bottom() const { return (static_cast<float>(height_) - away_[1]) / scale_; }
    float pixels() const { return scale_; }  // of the screen to one here
    // The same with 0, 0 at this place and everything `scale` times as large: for a part that can stand anywhere at any size
    Canvas within(float left, float top, float scale = 1) const;

    using Look = PictureLook;
    void area(float left, float top, float right, float bottom, Argb colour);
    void background(Argb colour) { area(left(), top(), right(), bottom(), colour); }
    // The grey ground of the pages. Ours: beside the 4:3 part it is a wall of steel plates
    void wall();
    // `name`: a texture of the menus' level, or a file of the disc by its path
    void picture(const std::string& name, float left, float top, float right, float bottom, const Look& look = {});
    // By its middle and half of its size; a negative one mirrors
    void turned(const std::string& name, float x, float y, float halfWidth, float halfHeight, const Look& look = {});
    // Ours: the picture of a key or button, `half` from its middle to its edge; it stands where the original has its pad's A or B. False when there is none
    void button(Menu which, float x, float y, float half, Argb colour = colour::kWhite);
    bool button(Source source, input::Family family, float x, float y, float half, Argb colour = colour::kWhite, float turned = 1);
    void pad(input::Family family, float left, float top, float width, float height, Argb colour);  // from the front
    bool touching = false;  // hide navigation prompts while fingers are in use
    MenuButtons buttons;    // of the menus
    void line(float x0, float y0, float x1, float y1, float wide, Argb colour);
    // A picture of the disc over the whole 4:3 screen
    void whole(const std::string& path);

    using Write = Lettering;
    // {accept}, {back}, {again}, {start} and {friends} in it are the pictures of those buttons
    void text(std::string_view line, Argb colour, float x, float y, const Write& write);
    std::array<float, 2> textSize(std::string_view line, float scale, bool small = false) const;
    // Between words so that no line is wider; a word that is too long, or a language without spaces, breaks between two letters
    std::string wrapped(std::string_view text, float most, float scale, bool small = false) const;
    float lineHigh(float scale, bool small = false) const { return (small ? small_ : font_).line() * scale; }  // from one to the next
    // Width multiplier shared by measurement and drawing, including button pictures.
    float fit(std::string_view lines, const Write& write) const;

    // Pictures of our own, under a name that nothing on the disc has
    bool owns(const std::string& name) const { return flat_.has(name); }
    void own(const std::string& name, const Image& image) { flat_.add(name, image); }
    bool originalLetters() const { return flat_.originalLetters(); }  // for what keeps measured lines

    bool has(const std::string& name) { return flat_.texture(data_, name) != nullptr; }

private:
    float wide(const view::Text& font, std::string_view line) const;  // with the buttons in it
    const std::string& sheet(const std::string& name);
    view::Box box(float left, float top, float right, float bottom) const;

    view::Flat& flat_;
    view::Text &font_, &small_;
    const LevelData& data_;
    int width_ = 640, height_ = 480;
    float scale_ = 1;
    std::array<float, 2> away_{};  // of the 4:3 part from the left and from the top, in pixels
};

}  // namespace rerun::shell

#pragma once
// The things on a page that can be chosen, in the launcher's look. A page draws all of them anew for every picture; what moves is remembered here by name.
// `id` is a name of the page's own, words come translated.
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "art.h"
#include "controls.h"
#include "motion.h"

namespace rerun::ui {

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool holds(Vec p) const { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
    Vec middle() const { return {x + w / 2, y + h / 2}; }
};

class Stage {
public:
    explicit Stage(Controls& controls) : controls_(controls) {}
    void begin(Paint& paint, const Intent& intent, float width, float time, float dt, bool calm);
    void end();  // moves to the next thing if the player wants to

    Paint& paint() { return *paint_; }
    const Intent& intent() const { return intent_; }
    Controls& controls() { return controls_; }
    float width() const { return width_; }
    float time() const { return time_; }
    bool calm() const { return calm_; }

    // What comes from now on lies over the rest: only it can be chosen
    void cover();
    void deaf() { deaf_ = true; }  // nothing can be chosen in this picture (a page on its way out)
    void focus(const std::string& id);  // from the next picture on
    void aside(const std::string& id) { aside_ = id; }  // where left goes in this picture when nothing is beside the chosen one
    const std::string& focused() const { return focused_; }
    void kickAll() { kick_ = true; }  // everything shakes, as when it has just come down

    // Boards of the signpost: an arrow to the right or to the left
    bool sign(const std::string& id, std::string_view words, Rect place, bool left, uint32_t seed, bool large = false, bool enabled = true);
    enum class Look : uint8_t { Wood, Metal, Danger };
    bool button(const std::string& id, std::string_view words, Rect place, uint32_t seed, Look look = Look::Wood, bool enabled = true);
    // A line of a list: words on the left, on the right what it is now. True: chosen
    bool row(const std::string& id, std::string_view words, std::string_view value, Rect place, bool enabled = true, bool arrow = false);
    bool toggle(const std::string& id, std::string_view words, bool& on, std::string_view onWord, std::string_view offWord, Rect place);
    // With the cross to the side, or chosen for the next one; true: it is another one now
    bool choice(const std::string& id, std::string_view words, const std::vector<std::string>& all, int& now, Rect place);

    // Many rows of one height, of which some can be seen; `draw`: one of them. The one that was chosen
    struct Listed {
        int chosen = -1, at = -1;
    };
    Listed list(const std::string& id, int count, float height, Rect place, const std::function<void(int, Rect, bool)>& draw);
    void jump(const std::string& id, int to);  // in a list
    // Words longer than their place, moved with the cross, the wheel or the right stick
    void reading(const std::string& id, std::string_view words, Rect place, const Lettering& style);

    // Without anything to choose
    void bar(std::string_view left);  // at the bottom, with the hints
    struct Hint {
        Controls::Button button;
        std::string words;
    };
    void hints(std::vector<Hint> all) { hints_ = std::move(all); }
    bool backPressed() const { return intent_.back || backClicked_; }
    Rect billboard(std::string_view title, float width, float top, float bottom, uint32_t seed);  // the paper inside
    void progress(Rect place, float part);                                                        // 0 to 1
    void tag(std::string_view words, Vec leftMiddle, float height, const art::Ink& ink, float* width = nullptr);
    void pointer();  // the glove at what is chosen, on top of a page's rows

    static Lettering plain(float size, Colour ink = art::kBlack, Align align = Align::Left);
    static Lettering loud(float size, Colour ink, float edge, Align align = Align::Left);

private:
    struct Item {
        std::string id;
        Rect place;
        bool enabled;
    };
    struct Motion {
        Spring on, turn, press;
        bool seen = false;
        float place = 0, goal = 0;  // of a list the top row, of what is read the top line
        int index = 0;
        std::vector<std::string> lines;  // of what is read
        std::string of;
    };
    // Registers it; pressed: chosen in this picture
    struct State {
        bool on = false, pressed = false;
        Motion* motion = nullptr;
    };
    State item(const std::string& id, Rect place, bool enabled);
    [[nodiscard]] Paint::Keep shaken(const State& state, Vec middle, float still, float grows, float swing = 1);
    void scrollBar(Rect place, float from, float shown, float all);

    Controls& controls_;
    Paint* paint_ = nullptr;
    Intent intent_;
    float width_ = 1280, time_ = 0, dt_ = 0;
    std::string aside_;
    bool calm_ = false, deaf_ = false, kick_ = false, usedX_ = false, usedY_ = false, backClicked_ = false, backNext_ = false, byPointer_ = false;
    std::vector<Item> items_;
    std::vector<Hint> hints_;
    std::string focused_, wanted_;
    std::unordered_map<std::string, Motion> motions_;
    std::optional<Rect> pointed_;
    Spring pointerY_, pointerX_;
    bool pointerSet_ = false;
};

}  // namespace rerun::ui

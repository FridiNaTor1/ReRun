#pragma once
// Achievements to look at: their pictures, and the message in a match
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "shell/achievements.h"
#include "shell/canvas.h"
#include "shell/sounds.h"
#include "data/texts.h"

namespace rerun::view {
struct HudBounds;
}

namespace rerun::shell {

// The panel also holds a warning or a progress bar below the description.
struct AwardText {
    static constexpr float width = 216;
    std::string lines;
    float scale = 0;
};
AwardText awardText(const Canvas& canvas, std::string_view words, float height);

// Its picture in game/shell/achievements; `grey`: not achieved yet
void drawAward(Canvas& canvas, const Achievement& a, bool grey, float x, float y, float half);

struct AwardPlace {
    float left, top, scale;
};
AwardPlace awardPlace(float width, float height, const view::HudBounds& hud);

// The messages for one of the players at this screen, one after another
class AwardMessages {
public:
    void add(const Achievement& a) { waiting_.push_back(&a); }
    void step(Sounds& sounds, double now);
    void draw(Canvas& canvas, const Texts& texts, double now, bool besideScore) const;

private:
    std::deque<const Achievement*> waiting_;  // the first is shown
    std::optional<double> since_;
};

}  // namespace rerun::shell

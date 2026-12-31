#pragma once
// Plays a film from its first picture until it is over or a key ends it (0x158c0).
#include <memory>
#include <optional>
#include <string>

#include "shell/sounds.h"
#include "view/film.h"
#include "view/flat.h"
#include "view/match_view.h"
#include "view/sprites.h"
#include "world/picture.h"

namespace rerun::world {
class World;
}

namespace rerun::shell {

// What stays from one film to the next
struct FilmTools {
    FilmTools(const Disc& d, view::Flat& f, const LevelData& menus) : disc(d), flat(f), around(view::surroundingsOf(menus)), scene(d) {}
    const Disc& disc;
    view::Flat& flat;
    const view::Surroundings around;  // of the menus' level: it stays the running one while a film plays (0x158c0)
    view::Scene scene;
    view::Sprites sprites;
};

class FilmPlay {
public:
    FilmPlay(FilmTools& tools, const std::string& name, Sounds& sounds);  // throws FormatError
    ~FilmPlay();
    FilmPlay(const FilmPlay&) = delete;
    FilmPlay& operator=(const FilmPlay&) = delete;

    void step(bool skip);  // 1/30 s; the first one starts it
    bool over() const { return over_; }
    // Between Begin and End of a frame, into this part of the target; `ahead` of the next step, 0 to 1
    void draw(const gpu::Rect& screen, float ahead, int samples, view::Drawing drawing, bool hdLighting);

private:
    void listen();

    FilmTools& tools_;
    Sounds& sounds_;
    view::Film film_;
    std::unique_ptr<world::World> world_;  // its level: it sends the sound and the writing over the picture, nothing else
    world::Picture before_, now_;
    view::Surroundings around_;
    long steps_ = 0;               // so many are done; the picture shows the time from steps_ - 1 on
    double soundEnds_ = 0;         // seconds since the start
    std::optional<long> ended_;    // the step after the last picture in which nothing lives any more
    bool over_ = false;
};

}  // namespace rerun::shell

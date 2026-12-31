// Which film (0x35590, picture 0x26ed0, words beside it 0x21dc0, keys 0x21d30): the opening and one of each character that is open
// from the start.
#include "shell/pages.h"

namespace rerun::shell {
namespace {

class Films : public ListPage {
public:
    explicit Films(Context& context) : ListPage(context, context.texts[0x44]) {
        films_ = &add<Choice>("", 282.0f, 100.0f);
        films_->tall = true, films_->mostWidth = 480, films_->mostHeight = 310, films_->nothing = c.texts["no_films"];
        films_->place();
        // This page comes before sign-in. Show the introductions earned by any local profile.
        uint32_t opened = c.state.locks().films;
        for (const auto& entry : c.storage.list()) {
            Profile profile;
            if (c.storage.load(entry.name, profile)) opened |= profile.record.films;
        }
        std::vector<Choice::Option> options;
        for (size_t i = 0; i < c.lists.films.size(); i++)
            if (const ListedFilm& film = c.lists.films[i]; !film.finale && (!i || (opened >> (i - 1) & 1)))
                options.push_back({capitals(film.of), static_cast<int>(i), film.picture});
        films_->fill(std::move(options), 0);
        select(0);
    }
    void tap(float x, float y) override {
        if (x >= films_->x + 35 && x < films_->x + films_->width - 35 && y >= films_->y + 12 && y < films_->y + 112)
            return press(0, true);
        ListPage::tap(x, y);
    }
    void draw(Canvas& canvas, double now) const override {
        ListPage::draw(canvas, now);
        if (films_->now()) drawHint(canvas, now, 500, 415, 1, c.texts["play_arena"], Pad::A);
    }

protected:
    std::string help() const override {
        const Choice::Option* film = films_->now();
        return film ? Texts::fill(c.texts["help_film"], {c.lists.films[static_cast<size_t>(film->value)].title}) : c.texts["help_no_film"];
    }
    void onPress(size_t player, bool accept) override {
        if (!accept) return Page::onPress(player, false);
        const Choice::Option* film = films_->now();
        if (!film) return c.sounds.play("interfaceerr");
        c.sounds.play("interfaceselect");
        c.state.film = c.lists.films[static_cast<size_t>(film->value)].file;
    }

private:
    Choice* films_;
};

}  // namespace

std::unique_ptr<Page> makeFilms(Context& context) {
    auto page = std::make_unique<Films>(context);
    page->next = page->back = PageId::MainMenu;
    return page;
}

}  // namespace rerun::shell

// Ours: who plays for which of the two teams, between the event and the arena. The program knows a page for it by its number alone, 0x10; how one
// chooses is made up here. The computers fill up where there are fewer
#include <algorithm>
#include <array>
#include <string>

#include "shell/pages.h"
#include "view/event_texts.h"

namespace rerun::shell {
namespace {

constexpr float kLeft = 40, kTop = 96, kRight = 600, kBottom = 406;  // of the plate, and in it the two fields
constexpr float kFieldTop = kTop + 84, kFieldHigh = 160, kFieldWide = 224;
constexpr std::array<float, 2> kFields{75, 333};
constexpr double kPops = 0.25;  // so long a head is larger after it has changed

class TeamsPage : public Page {
public:
    TeamsPage(Context& context, bool hangs) : Page(context) {
        if (hangs) startedBefore(2);
        girder.framed = true, girder.icon = std::string(kEventIcons[static_cast<size_t>(c.state.event)]) + "a";
        uint8_t join = 1;
        for (size_t p = 0; p < kSeats; p++) {
            uint8_t& team = c.state.teams[p];
            if (!c.state.characters[p]) team = 0, c.state.racers[p] = false;
            else if (!team) team = join;
            if (team) join = static_cast<uint8_t>(3 - team);
        }
        oneRacer();
    }
    void draw(Canvas& canvas, double now) const override;
    void tap(float x, float y) override {
        if (y > kBottom || y < kTop) return press(0, true);
        const uint8_t team = x < 320 ? 1 : 2;
        const size_t p = seat(0);
        if (c.state.teams[p] != team) onMove(p, team == 1 ? 1 : -1, false);
        else onMove(p, 1, true);
    }

protected:
    void onMove(size_t player, int way, bool vertical) override {
        const size_t p = seat(player);
        if (!c.state.characters[p]) return;
        if (vertical) {
            if (c.state.mode() != pita::GameMode::Race) return;
            const bool now = !c.state.racers[p];
            for (size_t i = 0; i < kSeats; i++) c.state.racers[i] = c.state.racers[i] && c.state.teams[i] != c.state.teams[p];
            c.state.racers[p] = now;
            if (!now)  // somebody of the team has to: the next one, or he himself again
                for (size_t i = 1; i <= kSeats; i++)
                    if (const size_t other = (p + i) % kSeats; c.state.teams[other] == c.state.teams[p]) {
                        c.state.racers[other] = true;
                        break;
                    }
            c.sounds.play("interfacescroll");
        } else {
            const uint8_t team = way > 0 ? 1 : 2;
            if (c.state.teams[p] == team) return;
            c.state.teams[p] = team, c.state.racers[p] = false;
            oneRacer();
            c.sounds.play("interfacesidescroll");
        }
        changed_[p] = c.now();
    }
    void onStep() override { girder.step(c.sounds, age()); }

private:
    // Whoever moves without a seat is the first who plays
    size_t seat(size_t player) const {
        if (player < kSeats && c.state.characters[player]) return player;
        for (size_t p = 0; p < kSeats; p++)
            if (c.state.characters[p]) return p;
        return 0;
    }
    // Every team with players has one of them in the race
    void oneRacer() {
        for (const uint8_t team : {uint8_t{1}, uint8_t{2}}) {
            size_t first = kSeats, racers = 0;
            for (size_t p = kSeats; p-- > 0;) {
                if (c.state.teams[p] != team) continue;
                first = p;
                if (c.state.racers[p] && racers++) c.state.racers[p] = false;
            }
            if (!racers && first < kSeats) c.state.racers[first] = true;
        }
    }

    Girder girder;
    std::array<double, kSeats> changed_{-1, -1, -1, -1};
};

void TeamsPage::draw(Canvas& canvas, double now) const {
    canvas.wall();
    const float drop = static_cast<float>(1 - fall(since(now) * 2).place()) * 420, top = kTop - drop;
    canvas.picture("ours-teamplate", kLeft, top, kRight, top + kBottom - kTop);
    const bool race = c.state.mode() == pita::GameMode::Race;
    std::array<size_t, 2> size{};
    for (size_t p = 0; p < kSeats; p++)
        if (c.state.teams[p]) size[c.state.teams[p] - 1u]++;
    std::array<size_t, 2> computers{};
    if (c.state.rules.computerCars)
        for (size_t cars = size[0] + size[1]; cars < match::carsAtLeast(match::Variant::Teams); cars++) computers[size[1] + computers[1] < size[0] + computers[0]]++;
    for (size_t team = 0; team < 2; team++) {
        const float left = kFields[team], middle = left + kFieldWide / 2;
        const int number = static_cast<int>(team) + 1;
        const std::string& name = view::teamName(c.texts, number);
        const float wide = std::min(150.f, canvas.textSize(name, 1.25f)[0]);
        canvas.turned("ours-teamstar", middle - wide / 2 - 14, top + 43, 21, 21, {.colour = team ? 0xff3a3af0 : 0xffff9a1f});
        canvas.text(name, view::teamColour(number), middle + 12, top + 21, {.scale = 1.25f, .centred = true, .shadow = true, .maxWidth = 150});
        size_t place = 0;
        for (size_t p = 0; p < kSeats; p++) {
            if (c.state.teams[p] != number || !c.state.characters[p]) continue;
            const bool two = size[team] > 2;
            const float x = left + kFieldWide * (static_cast<float>(place % 2) + 0.5f) / (size[team] > 1 ? 2.f : 1.f), y = kFieldTop - drop + kFieldHigh * (two ? 0.25f + 0.5f * static_cast<float>(place / 2) : 0.5f);
            const double age = now - changed_[p];
            const float half = (two ? 34.f : 46.f) * (changed_[p] >= 0 && age < kPops ? 1.25f - static_cast<float>(age) : 1);
            canvas.turned(c.lists.characters[*c.state.characters[p]].head, x, y, half, half);
            canvas.turned("charsel-" + std::to_string(p + 1) + "pon", x - half * 0.8f, y + half * 0.75f, half * 0.4f, half * 0.4f);
            if (race && c.state.racers[p]) {
                canvas.turned("evesel-icongatea", x + half * 0.85f, y - half * 0.5f, half * 0.5f, half * 0.5f);
                canvas.text(c.texts["racer"], colour::kWhite, x + half * 0.5f, y + half * 0.62f, {.scale = 0.6f, .centred = true, .shadow = true, .maxWidth = 80});
            }
            place++;
        }
        if (computers[team])
            canvas.text(c.texts[0x84] + ": " + std::to_string(computers[team]), colour::kWhite, middle, kFieldTop - drop + kFieldHigh + 14, {.scale = 0.75f, .centred = true, .shadow = true, .maxWidth = kFieldWide});
    }
    const float light = pulse(now) * 20;
    canvas.turned("miscarrow-off", 20, 250 - drop, light, light), canvas.turned("miscarrow-off", 620, 250 - drop, -light, light);
    if (race) {  // up and down
        const float half = canvas.textSize(c.texts["racer"], 1)[0] / 2 + 20;
        canvas.turned("miscarrow-off", 320 - half, 434, light * 0.8f, light * 0.8f, {.turn = 1.5707963f});
        canvas.turned("miscarrow-off", 320 + half, 434, light * 0.8f, light * 0.8f, {.turn = -1.5707963f});
        canvas.text(c.texts["racer"], colour::kWhite, 320, 424, {.scale = 1, .centred = true, .shadow = true, .maxWidth = 130});
    }
    girder.draw(canvas, since(now), view::eventName(c.texts, c.state.which()));
    drawHint(canvas, now, 500, 420, 1, c.texts["continue"], Pad::A);
    drawHint(canvas, now, 56, 420, 1, c.texts["back"], Pad::B);
}

}  // namespace

std::unique_ptr<Page> makeTeams(Context& context, bool hangs) {
    auto page = std::make_unique<TeamsPage>(context, hangs);
    page->who = 1;
    page->next = PageId::Arena, page->back = PageId::Event;
    return page;
}

}  // namespace rerun::shell

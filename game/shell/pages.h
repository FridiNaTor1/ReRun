#pragma once
// Makes the pages; each stands in a file with its like.
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "shell/touch.h"
#include "shell/items.h"
#include "shell/page.h"

namespace rerun::shell {

std::string nameOf(const Texts& texts, Action action);  // what a control does, in the player's language
// On the page that shows them: under each, beside the ones in the upper corners, and one word for the four stunts
void drawTouchNames(Canvas& canvas, const Texts& texts, const Touch& touch);
std::unique_ptr<Page> makePublisherLogo(Context& context);
std::unique_ptr<Page> makeStudioLogo(Context& context);
std::unique_ptr<Page> makeTitle(Context& context);
std::unique_ptr<Page> makeMainMenu(Context& context);
const std::string& largeLogo(Canvas& canvas);  // ours: the picture of the HD version's logo, 761 by 704
void drawTitle(Canvas& canvas, const Texts& texts);  // what the title and the main menu stand on (0x19380)
std::unique_ptr<Page> makeCredits(Context& context);  // null: the player's copy does not say the names
std::unique_ptr<Page> makeFilms(Context& context);
void drawCharacterFrame(Canvas& canvas);
// What one player's panel, 264 x 196 from 0, 0, shows while a character is chosen and when it is: on the sign-in page and in an online room
struct CharacterPanel {
    const ListedCharacter* character = nullptr;
    bool ready = false;
    std::string player, saves, waits;  // once ready: who it is, where the profile is kept (offline), and whom all wait for; without that it goes on with the button
};
void drawCharacterPanel(Canvas& canvas, const Texts& texts, double now, const CharacterPanel& panel);
void drawPadNumber(Canvas& canvas, size_t pad);  // in the panel's corner
enum class PanelPart : uint8_t { Back, Before, Next, Take };
PanelPart panelPart(float x, float y, bool ready);  // what a finger on it does
std::unique_ptr<Page> makeSignIn(Context& context);
std::unique_ptr<Page> makeEvent(Context& context, bool hangs);  // `hangs`: back from the arenas, its sign is there already
std::unique_ptr<Page> makeTeams(Context& context, bool hangs);  // who is in which team, where there are any
std::unique_ptr<Page> makeArena(Context& context, std::unique_ptr<Page> under);  // falls over the page before
void drawArena(Canvas& canvas, const Context& context, const ListedArena& arena, float x, float y, float half);  // cut out of its plate there
// The same in the middle of the board; without a `place` the three of a tournament side by side
void drawArenas(Canvas& canvas, const Context& context, size_t world, std::optional<size_t> place, float top, float size);
std::unique_ptr<Page> makeEventSettings(Context& context);
std::unique_ptr<Page> makeWeapons(Context& context);
std::unique_ptr<Page> makeOptions(Context& context, bool event);  // `event`: from the event's settings, not from the main menu
std::unique_ptr<Page> makeDisplay(Context& context, PageId from);  // `from`: the options that led there
std::unique_ptr<Page> makeControls(Context& context, PageId from);
std::unique_ptr<Page> makePlaces(Context& context, bool pad);  // what every key or every part of the pad does
std::unique_ptr<Page> makeLayout(Context& context, PageId from);  // the same to look at, on what is used right now
std::unique_ptr<Page> makeAwards(Context& context, PageId from);  // the achievements
std::unique_ptr<Page> makeReplays(Context& context, PageId from);  // the last matches, to be watched again
std::unique_ptr<Page> makeLooks(Context& context, bool event);
std::unique_ptr<Page> makeProgress(Context& context, PageId back, bool afterWin);  // `afterWin`: of the first player, at once at its arenas
std::unique_ptr<Page> makeAdjustScreen(Context& context, bool event);

// What the page of the saving has to do, and where it goes on
struct SavingWanted {
    bool settings = false;         // pages that change them were open
    std::optional<size_t> player;  // the place of who has won
    PageId next = PageId::None;
    std::function<std::string()> save;  // everybody's file; the name of the first that could not be written, else nothing
};
std::unique_ptr<Page> makeSaving(Context& context, const SavingWanted& wanted);

std::unique_ptr<Page> makePause(Context& context, PageId page, int player);  // Pause, RestartAsk, QuitAsk, PadGone, EndAsk; -1: for everybody
std::unique_ptr<Page> makePauseOptions(Context& context);

}  // namespace rerun::shell

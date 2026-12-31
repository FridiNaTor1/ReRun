#pragma once
// What stands on the pages to be chosen: buttons, lists of choices, numbers on tumblers, sliders.
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "shell/page.h"

namespace rerun::shell {

class Item {
public:
    Item(Context& context, std::string_view words, float x, float y);
    virtual ~Item() = default;

    virtual void draw(Canvas& canvas, double now) const = 0;
    virtual void move(size_t player, int way) { (void)player, (void)way; }  // +1: left
    virtual void point(float) {}  // x within this item, for controls with several places
    virtual bool press(size_t player) { (void)player; return false; }         // true: it did something
    virtual void place() {}                                                   // width and height from the limits

    void say(std::string_view words) { text = capitals(words); }
    bool mine(size_t player) const { return owner < 0 || static_cast<size_t>(owner) == player; }

    float x, y;
    float width = 0, height = 44;
    float mostWidth = 640, mostHeight = 480;
    std::string text;
    std::function<std::string()> help;  // what the green field says while it is chosen
    int owner = -1;  // the only player who may use it; -1: all
    bool enabled = true, shown = true, centred = false, selected = false;
    bool fixed = false;  // to be read, not to be changed
    bool dim = false;    // can be chosen, but does nothing now

protected:
    float left() const { return centred ? x - width / 2 : x; }
    // Where the words stand: chosen, they go down with the button (item +0x60)
    std::array<float, 2> away() const { return selected ? std::array<float, 2>{4, 16} : std::array<float, 2>{0, 11}; }
    Argb wordColour() const { return dim ? (selected ? 0xff282828 : colour::kDisabled) : selected ? colour::kWhite : enabled ? colour::kGreen : colour::kDisabled; }
    // On a plate of this width from `from`: in the middle as the original, long ones a little further left or narrower, so that they stay on the green
    void words(Canvas& canvas, const std::string& line, Argb colour, float from, float plate, float top, bool small = true) const;
    void arrow(Canvas& canvas, float x, float y, bool right, bool more, double now) const;

    Context& c;
};

class Button : public Item {
public:
    Button(Context& context, std::string_view words, float x, float y, std::function<void()> does = {});
    void draw(Canvas& canvas, double now) const override;
    bool press(size_t player) override;
    void place() override;

    std::string value;  // after the words

private:
    std::function<void()> does_;
};

// As the events' page has it (drawPlate)
class LargeButton : public Button {
public:
    using Button::Button;
    void draw(Canvas& canvas, double now) const override;
    void place() override { width = 320, height = 56; }
};

class Choice : public Item {
public:
    struct Option {
        std::string text;
        int value = 0;
        std::string picture = {};
        bool enabled = true;
    };
    Choice(Context& context, std::string_view words, float x, float y, std::function<void(int)> chosen = {});
    void draw(Canvas& canvas, double now) const override;
    void move(size_t player, int way) override;
    void place() override;
    void fill(std::vector<Option> options, int value);
    void set(int value);  // to the option with it
    void next(size_t player);  // the one to the right, and after the last the first
    const Option* now() const { return at_ < options_.size() ? &options_[at_] : nullptr; }

    bool tall = false;   // with a picture
    std::string nothing;  // the words when there is nothing to choose

protected:
    bool more(int way) const { return way > 0 ? at_ > 0 : at_ + 1 < options_.size(); }

private:
    std::vector<Option> options_;
    size_t at_ = 0;
    std::function<void(int)> chosen_;
};

// Four wheels with a number, on the plate beside a line. Those whose figure changes turn for a while
class Tumblers {
public:
    void show(int value, double now) { before_ = changed_ ? value_ : value, value_ = value, changed_ = now; }
    void draw(Canvas& canvas, float x, float y, double now) const;  // 77 wide

private:
    int value_ = 0, before_ = 0;
    std::optional<double> changed_;
};

class Number : public Item {
public:
    Number(Context& context, std::string_view words, float x, float y, int& value, int least, int most, int by);
    void draw(Canvas& canvas, double now) const override;
    void move(size_t player, int way) override;
    void place() override;

private:
    int& value_;
    int least_, most_, by_;
    Tumblers wheels_;
};

class Slider : public Item {
public:
    Slider(Context& context, std::string_view words, float x, float y, float& value, float least, float most, float by);
    void draw(Canvas& canvas, double now) const override;
    void move(size_t player, int way) override;
    void place() override;

private:
    float& value_;
    float least_, most_, by_;
};

// On the green field of a page: words with their own lines where there is room, else broken anew and as large as they fit. Where they end.
// `apart`: lines that never run together
float boardWords(Canvas& canvas, std::string words, float top, float bottom, float scale, Argb colour = colour::kGreen, bool apart = false);
// One below the other, `each` high and never broken
void boardLines(Canvas& canvas, const std::vector<std::string>& lines, float top, float each, Argb colour = colour::kGreen);
constexpr float kBoardLeft = 56, kBoardRight = 272, kBoardTop = 142, kBoardBottom = 376;

// A page that is a column of items (0x26d40 and its like)
class ListPage : public Page {
public:
    ListPage(Context& context, std::string_view title);
    void tap(float x, float y) override;
    void draw(Canvas& canvas, double now) const override;
    void takeOver(const Page& old) override;

protected:
    void onMove(size_t player, int way, bool vertical) override;
    void onPress(size_t player, bool accept) override;
    void onStep() override;
    virtual std::string help() const;  // in the green field: what the chosen item says
    virtual std::string title() const { return title_; }
    virtual void drawBoard(Canvas& canvas, double now) const;  // the green field

    template <class T, class... A>
    T& add(A&&... a) {
        items.push_back(std::make_unique<T>(c, std::forward<A>(a)...));
        items.back()->place();
        return static_cast<T&>(*items.back());
    }
    void select(int item, size_t player = 0);
    int selected(size_t player = 0) const { return selected_[player]; }
    void forget() { selected_.fill(-1); }  // the items are others now
    void drawItems(Canvas& canvas, double now) const;
    // The items one below the other from here on, as many as there is room for; the others come when somebody goes on to them. Hidden ones leave no gap.
    // Those before `from` stay where they are
    void stack(float top, size_t from = 0);

    std::vector<std::unique_ptr<Item>> items;
    Girder girder;

private:
    std::string title_;
    std::array<int, kSeats> selected_{-1, -1, -1, -1};
    void show(int item);
    int rows() const;       // that are shown at all
    float scrolled(double now) const;  // rows that have gone at the top
    bool stacked_ = false;
    float top_ = 0;
    size_t from_ = 0;
    int seen_ = 8;  // rows, the last one just above the lower edge
    int first_ = 0, firstBefore_ = 0;
    double movedAt_ = -1;
};

}  // namespace rerun::shell

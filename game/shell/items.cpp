#include "shell/items.h"

#include <algorithm>
#include <cmath>

namespace rerun::shell {
namespace {

constexpr float kWords = 0.75f;  // scale of all items' words
constexpr float kArrows = 70;    // both together, beside a choice
constexpr double kRolling = 0.4;  // seconds that the tumblers turn
// Ours, for a list that is longer than the original's
constexpr float kRow = 44, kLowest = 454, kBeside = 625, kQuarter = 1.5707964f;
constexpr double kScrolling = 0.1;  // seconds

}  // namespace

void boardLines(Canvas& canvas, const std::vector<std::string>& lines, float top, float each, Argb colour) {
    for (const auto& line : lines) canvas.text(line, colour, kBoardLeft, top - 5, {.scale = each / 24, .small = true, .maxWidth = kBoardRight - kBoardLeft}), top += each;
}

Item::Item(Context& context, std::string_view words, float atX, float atY) : x(atX), y(atY), text(capitals(words)), c(context) {}

void Item::words(Canvas& canvas, const std::string& line, Argb colour, float from, float plate, float top, bool small) const {
    constexpr float kFieldLeft = 24, kFieldRight = 21;  // from the plate's edges to where words may begin and end on its green
    const float most = plate - kFieldLeft - kFieldRight, half = std::min(canvas.textSize(line, kWords, small)[0], most) / 2;
    const float middle = std::clamp(from + away()[0] + plate / 2, from + kFieldLeft + half, from + plate - kFieldRight - half);
    canvas.text(line, colour, middle, top, {.scale = kWords, .centred = true, .small = small, .maxWidth = most});
}

void Item::arrow(Canvas& canvas, float atX, float atY, bool right, bool more, double now) const {
    const float light = more ? pulse(now) : 1;
    canvas.turned(more ? "eveset-arrow-on" : "eveset-arrow-off", atX, atY, light * (right ? -17.5f : 17.5f), light * 21.5f, {.part = {0.21875f, 0.203125f, 0.765625f, 0.875f}});
}

// ---- Button

Button::Button(Context& context, std::string_view words, float atX, float atY, std::function<void()> does) : Item(context, words, atX, atY), does_(std::move(does)) {}

void Button::place() { width = std::min(320.0f, mostWidth), height = std::min(44.0f, mostHeight); }

void Button::draw(Canvas& canvas, double now) const {
    if (!shown) return;
    const float from = left(), plate = width - 64;
    canvas.picture(selected ? "eveset-longbutton-on" : "eveset-longbutton-off", from, y, from + plate, y + 64);
    if (selected && !fixed) {
        const float light = pulse(now) * 32;
        canvas.button(Menu::Accept, from + plate + 32, y + 32, light * 0.6f);
    }
    words(canvas, value.empty() ? text : text + ": " + value, wordColour(), from, plate, y + away()[1]);
}

void LargeButton::draw(Canvas& canvas, double now) const {
    if (!shown) return;
    const float from = left();
    drawPlate(canvas, text, dim ? colour::kDisabled : wordColour(), from, y);
    if (selected && !dim) canvas.button(Menu::Accept, from + 256 + 32, y + 32, pulse(now) * 19.2f);
}

bool Button::press(size_t player) {
    if (!enabled || !shown || !mine(player)) return false;
    if (fixed || dim) return c.sounds.play("interfaceerr"), false;
    if (does_) does_();
    c.sounds.play("interfaceselect");
    return true;
}

// ---- Choice

Choice::Choice(Context& context, std::string_view words, float atX, float atY, std::function<void(int)> chosen) : Item(context, words, atX, atY), chosen_(std::move(chosen)) {}

void Choice::fill(std::vector<Option> options, int value) {
    options_ = std::move(options);
    set(value);
}

void Choice::set(int value) {
    at_ = 0;
    for (size_t i = 0; i < options_.size(); i++)
        if (options_[i].value == value) at_ = i;
}

void Choice::place() { width = std::min(std::min(mostWidth - kArrows, 256.0f) + kArrows, mostWidth), height = std::min(tall ? 88.0f : 44.0f, mostHeight); }

void Choice::draw(Canvas& canvas, double now) const {
    if (!shown) return;
    const float from = left(), plate = width - kArrows, high = tall ? 128 : 64;
    canvas.picture(tall ? (selected ? "eveset-longtallbutton-on" : "eveset-longtallbutton-off") : (selected ? "eveset-longbutton-on" : "eveset-longbutton-off"), from + kArrows / 2, y,
                   from + kArrows / 2 + plate, y + high);
    if (selected && !fixed) {
        arrow(canvas, from + kArrows / 4, y + high / 2, false, more(1), now);
        arrow(canvas, from + width - kArrows / 4, y + high / 2, true, more(-1), now);
    }
    const auto [dx, dy] = away();
    const Option* option = this->now();
    const bool on = option && option->enabled;
    const Argb colour = dim ? wordColour() : selected && on ? colour::kWhite : !enabled ? colour::kDisabled : on ? colour::kGreen : selected ? 0xff282828 : colour::kDisabled;
    Canvas::Write write{.scale = kWords, .centred = true, .small = true};
    if (!option) {
        if (nothing.empty()) return;
        const float down = tall ? height * 0.25f + dy * 2 : dy;
        words(canvas, nothing, colour, from + kArrows / 2, plate, y + down, false);
        return;
    }
    if (!tall) {
        const std::string line = text.empty() ? option->text : text + ": " + option->text;
        const float room = option->picture.empty() ? 0 : 34;  // small, before the words
        if (room > 0) canvas.picture(option->picture, from + kArrows / 2 + 16 + dx, y + dy + 3, from + kArrows / 2 + 44 + dx, y + dy + 31);
        words(canvas, line, colour, from + kArrows / 2 + room, plate - room, y + dy);
        return;
    }
    float right = 8, down = 6;
    if (plate >= 200) right = height * 0.25f, down = height * 0.09f;
    write.maxWidth = plate - 52 - 2 * right - 8;
    const float iconLeft = from + kArrows / 2 + dx + right, iconTop = y + dy * 2 + down;
    canvas.picture(option->picture, iconLeft, iconTop, iconLeft + 52, iconTop + 52);
    canvas.text(option->text, colour, from + dx + (width + 52) / 2, y + dy * 2 + height * 0.25f, write);
}

void Choice::move(size_t player, int way) {
    if (!enabled || !mine(player)) return;
    const size_t to = at_ - static_cast<size_t>(way);
    if (fixed || to >= options_.size()) {
        c.sounds.play("interfaceerr");
        return;
    }
    at_ = to;
    c.sounds.play("interfacesidescroll");
    if (chosen_) chosen_(options_[at_].value);
}

void Choice::next(size_t player) {
    if (enabled && mine(player) && !fixed && options_.size() > 1 && at_ + 1 == options_.size()) at_ = 0, c.sounds.play("interfacesidescroll"), chosen_ ? chosen_(options_[0].value) : void();
    else move(player, -1);
}

// ---- Number

void Tumblers::draw(Canvas& canvas, float right, float y, double now) const {
    const double gone = now - changed_.value_or(now);
    canvas.picture("eveset-tumbler-plate", right, y, right + 77, y + 64, {.part = {0.203125f, 0, 0.8046875f, 1}});
    const std::string digits = std::to_string(value_), old = std::to_string(before_);
    const int first = 4 - static_cast<int>(digits.size());
    const bool rolling = gone < kRolling;
    const int turning = rolling ? 4 - static_cast<int>(std::max(digits.size(), old.size())) : 4;
    const int shake = static_cast<int>(std::floor(gone * 60));  // the original changes the picture of the wheel with each of its own
    for (int i = 0; i < 4; i++) {
        const float x0 = right + 16 * static_cast<float>(i), top = y + 11;
        const char* wheel = i < turning ? "eveset-tumbler-base" : (shake + i) & 1 ? "eveset-tumbler-0001" : "eveset-tumbler-0000";
        canvas.picture(wheel, x0, top, x0 + 23, top + 38, {.part = {0.171875f, 0.140625f, 0.734375f, 0.90625f}});
        if (!rolling && i >= first) canvas.text(digits.substr(static_cast<size_t>(i - first), 1), colour::kBlack, x0 + 8, top + 2, {.scale = kWords, .centred = true});
    }
}

Number::Number(Context& context, std::string_view words, float atX, float atY, int& value, int least, int most, int by)
    : Item(context, words, atX, atY), value_(value), least_(least), most_(most), by_(by) {
    wheels_.show(value, context.now());
}

void Number::place() { width = std::min(std::min(mostWidth - 147, 197.0f) + 147, mostWidth), height = std::min(44.0f, mostHeight); }

void Number::draw(Canvas& canvas, double now) const {
    if (!shown) return;
    const float from = left(), plate = width - 147;
    canvas.picture(selected ? "eveset-medbutton-on" : "eveset-medbutton-off", from + 35, y, from + 35 + plate, y + 64, {.part = {0, 0, 0.76953125f, 1}});
    if (selected && !fixed) {
        arrow(canvas, from + 17.5f, y + 32, false, value_ > least_, now);
        arrow(canvas, from + width - 17.5f, y + 32, true, value_ < most_, now);
    }
    words(canvas, text, wordColour(), from + 35, plate, y + away()[1]);
    wheels_.draw(canvas, from + plate + 35, y, now);
}

void Number::move(size_t player, int way) {
    if (!enabled || !mine(player)) return;
    const int to = std::clamp(value_ - way * by_, least_, most_);
    if (fixed || to == value_) {
        c.sounds.play("interfaceerr");
        return;
    }
    value_ = to, wheels_.show(to, c.now());
    c.sounds.play("interfacesidescroll");
}

// ---- Slider

Slider::Slider(Context& context, std::string_view words, float atX, float atY, float& value, float least, float most, float by)
    : Item(context, words, atX, atY), value_(value), least_(least), most_(most), by_(by) {}

void Slider::place() { width = 320, height = 44; }

void Slider::move(size_t player, int way) {
    if (!enabled || !mine(player)) return;
    const float to = std::clamp(value_ - static_cast<float>(way) * by_, least_, most_);
    if (to == value_) {
        c.sounds.play("interfaceerr");
        return;
    }
    value_ = to;
    c.sounds.play("interfacesidescroll");
}

void Slider::draw(Canvas& canvas, double) const {
    if (!shown) return;
    constexpr float kGrille = 256, kHigh = 64, kLeft = 25, kTop = 19, kWide = 203, kBar = 23;
    const float from = left() + std::min(std::max(canvas.textSize(text, kWords)[0], width - kGrille), 640 - left() - kGrille);
    canvas.text(text, selected ? colour::kWhite : enabled ? colour::kDarkGreen : colour::kDisabled, left(), height * 0.25f + y, {.scale = kWords, .small = selected, .maxWidth = from - left() + kLeft - 5});
    const float part = (value_ - least_) / (most_ - least_);
    canvas.picture("miscvolcolours", from + kLeft, y + kTop, from + kLeft + kWide * part, y + kTop + kBar,
                   {.part = {kLeft / kGrille, kTop / kHigh, (kLeft + kWide * part) / kGrille, (kTop + kBar) / kHigh}, .solid = true});
    canvas.picture("miscvolgrille", from, y, from + kGrille, y + kHigh);
}

// ---- ListPage

namespace {

// Its lines as one: a space between words, nothing between letters that are written without (kana and the Chinese ones)
std::string joined(std::string_view lines) {
    std::string out;
    for (const char letter : lines) {
        if (letter != '\n') out += letter;
        else if (const auto lead = out.size() < 3 ? uint8_t{} : static_cast<uint8_t>(out[out.size() - 3]); (lead < 0xe3 || lead > 0xe9) && lead != 0xef) out += ' ';
    }
    return out;
}

}  // namespace

float boardWords(Canvas& canvas, std::string words, float top, float bottom, float scale, Argb colour, bool apart) {
    constexpr float kWide = kBoardRight - kBoardLeft;
    const auto fits = [&] { return canvas.textSize(words, scale)[1] <= bottom - top; };
    const std::string given = words;
    if (words = canvas.wrapped(given, kWide, scale); !fits()) {
        const std::string whole = apart ? given : joined(words);
        while (words = canvas.wrapped(whole, kWide, scale), !fits() && scale > 0.5f) scale -= 0.0625f;
    }
    canvas.text(words, colour, kBoardLeft, top, {.scale = scale, .maxWidth = kWide});
    return top + canvas.textSize(words, scale)[1];
}

ListPage::ListPage(Context& context, std::string_view title) : Page(context), title_(title) { girder.arrows = true; }

void ListPage::select(int item, size_t player) {
    const auto mark = [&](int index, bool on) {
        if (index < 0) return;
        Item& i = *items[static_cast<size_t>(index)];
        if (i.mine(player)) i.selected = on;
    };
    mark(selected_[player], false);
    selected_[player] = item;
    mark(item, true);
    if (stacked_ && item >= 0) show(item);
}

void ListPage::takeOver(const Page& old) {
    Page::takeOver(old);
    if (const auto* list = dynamic_cast<const ListPage*>(&old)) select(list->selected()), first_ = firstBefore_ = list->first_;
}

void ListPage::stack(float top, size_t from) {
    stacked_ = true, top_ = top, from_ = from;
    seen_ = static_cast<int>((kLowest - top) / kRow);
    float y = top;
    for (size_t i = from; i < items.size(); i++) {
        if (!items[i]->shown) continue;
        items[i]->y = y;
        y += kRow;
    }
    first_ = std::clamp(first_, 0, std::max(rows() - seen_, 0));
}

int ListPage::rows() const {
    return static_cast<int>(std::count_if(items.begin() + static_cast<ptrdiff_t>(std::min(from_, items.size())), items.end(), [](const auto& item) { return item->shown; }));
}

void ListPage::show(int item) {
    if (static_cast<size_t>(item) < from_) return;
    const int row = static_cast<int>(std::lround((items[static_cast<size_t>(item)]->y - top_) / kRow));
    // One more is seen on the side that somebody goes to, as long as there is one
    const int to = std::clamp(first_, std::min(row + 2, rows()) - seen_, std::max(row - 1, 0));
    const int first = std::clamp(to, 0, std::max(rows() - seen_, 0));
    if (first == first_) return;
    firstBefore_ = first_, first_ = first, movedAt_ = c.now();
}

float ListPage::scrolled(double now) const {
    const auto part = static_cast<float>(std::clamp((now - movedAt_) / kScrolling, 0.0, 1.0));
    return static_cast<float>(first_) + static_cast<float>(firstBefore_ - first_) * (1 - part);
}

void ListPage::tap(float x, float y) {
    const float gone = stacked_ ? scrolled(c.now()) : 0;
    if (stacked_ && rows() > seen_ && x >= kBeside - 20) {
        if (y < top_ + kRow && first_ > 0) return move(0, 1, true);
        if (y > top_ + static_cast<float>(seen_ - 1) * kRow && first_ + seen_ < rows()) return move(0, -1, true);
    }
    for (size_t i = 0; i < items.size(); i++) {
        Item& item = *items[i];
        if (!item.shown || !item.enabled || !item.mine(0)) continue;
        const float left = item.centred ? item.x - item.width / 2 : item.x;
        const bool moves = stacked_ && i >= from_;
        const float top = item.y - (moves ? gone * kRow : 0);
        if (moves && (top < top_ - kRow / 2 || top >= top_ + (static_cast<float>(seen_) - 0.5f) * kRow)) continue;
        if (x < left || x >= left + item.width || y < top + 10 || y >= top + 10 + item.height) continue;
        item.point(x - left);
        select(static_cast<int>(i));
        if (dynamic_cast<Choice*>(&item) || dynamic_cast<Number*>(&item) || dynamic_cast<Slider*>(&item))
            return move(0, x < left + item.width / 2 ? 1 : -1, false);
        return press(0, true);
    }
}

void ListPage::onMove(size_t from, int way, bool vertical) {
    if (who == 0) from = 0;
    if (items.empty()) return;
    const int now = selected_[from];
    if (!vertical) {
        if (now >= 0) items[static_cast<size_t>(now)]->move(from, way);
        return;
    }
    const int last = static_cast<int>(items.size()) - 1;
    int to = now;
    bool there = false;  // somebody may have nothing on this page
    for (size_t tried = 0; tried < items.size() && !there; tried++) {
        to -= way;
        if (to > last) to = 0;
        else if (to < 0) to = last;
        const Item& i = *items[static_cast<size_t>(to)];
        there = i.enabled && i.shown && i.mine(from);
    }
    if (!there || to == now) return;
    if (now >= 0) select(to, from);
    c.sounds.play("interfacescroll");
}

void ListPage::onPress(size_t from, bool accept) {
    const size_t mine = who == 0 ? 0 : from;
    if (accept && selected_[mine] >= 0) {
        items[static_cast<size_t>(selected_[mine])]->press(mine);
        return;
    }
    Page::onPress(from, accept);
}

std::string ListPage::help() const {
    const int item = selected();
    return item >= 0 && items[static_cast<size_t>(item)]->help ? items[static_cast<size_t>(item)]->help() : std::string();
}

void ListPage::onStep() {
    if (!title().empty()) girder.step(c.sounds, age());
}

void ListPage::drawItems(Canvas& canvas, double now) const {
    if (!stacked_ || rows() <= seen_) {
        for (const auto& item : items) item->draw(canvas, now);
        return;
    }
    const float gone = scrolled(now);
    Canvas moved = canvas.within(0, -gone * kRow);
    for (size_t i = 0; i < items.size(); i++) {
        const auto& item = items[i];
        const float row = (item->y - top_) / kRow - gone;
        if (i < from_) item->draw(canvas, now);
        else if (row > -0.5f && row < static_cast<float>(seen_) - 0.5f) item->draw(moved, now);
    }
    const float light = pulse(now) * 14;
    const PictureLook look{.part = {0.21875f, 0.203125f, 0.765625f, 0.875f}, .turn = kQuarter};
    if (first_ > 0) canvas.turned("eveset-arrow-on", kBeside, top_ + 32, light, light, look);
    if (first_ + seen_ < rows()) canvas.turned("eveset-arrow-on", kBeside, top_ + static_cast<float>(seen_ - 1) * kRow + 32, -light, light, look);
}

void ListPage::drawBoard(Canvas& canvas, double) const {
    const auto words = help();
    const float scale = std::min(1.f, (380 - 142.f) / canvas.textSize(words, 1)[1]);
    canvas.text(words, colour::kGreen, 56, 142, {.scale = scale, .maxWidth = 280 - 56 - 8});
}

void ListPage::draw(Canvas& canvas, double now) const {
    canvas.wall();
    drawItems(canvas, now);
    canvas.area(32, 120, 280, 380, colour::kPanel);
    canvas.area(48, 136, 280, 380, colour::kDarkGreen);
    drawBoard(canvas, now);
    if (const std::string line = title(); !line.empty()) girder.draw(canvas, since(now), line);
    drawHint(canvas, now, 60, 410, 1, c.texts["back"], Pad::B);
}

}  // namespace rerun::shell

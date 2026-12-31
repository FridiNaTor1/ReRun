#include "stage.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace rerun::ui {

using namespace art;

Lettering Stage::plain(float size, Colour ink, Align align) {
    Lettering l;
    l.size = size, l.fill = ink, l.align = align;
    return l;
}
Lettering Stage::loud(float size, Colour ink, float edge, Align align) {
    Lettering l;
    l.face = Face::Loud, l.size = size, l.fill = ink, l.edgeWidth = edge, l.crooked = 0.8f, l.align = align;
    return l;
}

// ---------------------------------------------------------------- one picture

void Stage::begin(Paint& paint, const Intent& intent, float width, float time, float dt, bool calm) {
    paint_ = &paint, intent_ = intent, width_ = width, time_ = time, dt_ = dt, calm_ = calm;
    items_.clear(), hints_.clear(), pointed_.reset(), aside_.clear();
    deaf_ = usedX_ = usedY_ = false;
    backClicked_ = std::exchange(backNext_, false);
    if (!wanted_.empty()) focused_ = std::exchange(wanted_, {});
    if (intent.pointerMoved || intent.click) byPointer_ = true;
    else if (intent.any) byPointer_ = false;
    for (auto& [id, motion] : motions_) motion.seen = false;
}

void Stage::cover() { items_.clear(), pointed_.reset(), deaf_ = false; }
void Stage::focus(const std::string& id) { wanted_ = id; }

void Stage::end() {
    std::erase_if(motions_, [](const auto& one) { return !one.second.seen; });
    kick_ = false;
    if (deaf_ || items_.empty()) return;
    const auto now = std::find_if(items_.begin(), items_.end(), [&](const Item& i) { return i.id == focused_ && i.enabled; });
    if (now == items_.end()) {
        const auto first = std::find_if(items_.begin(), items_.end(), [](const Item& i) { return i.enabled; });
        if (wanted_.empty() && first != items_.end()) focused_ = first->id;
        return;
    }
    const int x = usedX_ ? 0 : intent_.x, y = usedY_ ? 0 : intent_.y;
    if (!x && !y) return;
    // The nearest one there; past the last one up or down the farthest on the other side
    const Item* best = nullptr;
    float bestFar = 0;
    const auto look = [&](int dx, int dy, bool around) {
        for (const Item& other : items_) {
            if (&other == &*now || !other.enabled) continue;
            const Rect a = now->place, b = other.place;
            const auto gap = [](float a0, float a1, float b0, float b1) { return std::max(0.0f, std::max(b0 - a1, a0 - b1)); };
            const float along = dx ? static_cast<float>(dx) * (b.middle().x - a.middle().x) : static_cast<float>(dy) * (b.middle().y - a.middle().y);
            const float across = dx ? gap(a.y, a.y + a.h, b.y, b.y + b.h) : gap(a.x, a.x + a.w, b.x, b.x + b.w);
            if (along < 4 || (dx && across > 40)) continue;
            const float far = (around ? -along : along) + across * 3;
            if (!best || far < bestFar) best = &other, bestFar = far;
        }
    };
    if (y) look(0, y, false);
    if (y && !best) look(0, -y, true);
    if (!y && x) look(x, 0, false);
    if (best) focused_ = best->id;
    else if (x < 0 && !aside_.empty()) focused_ = aside_;
}

Stage::State Stage::item(const std::string& id, Rect place, bool enabled) {
    Motion& m = motions_[id];
    m.seen = true;
    if (kick_ && !calm_) m.turn.speed += (chance(static_cast<uint32_t>(std::hash<std::string>{}(id)), 1) - 0.5f) * 190;
    State out;
    out.motion = &m;
    if (!deaf_ && enabled) {
        const bool under = place.holds(intent_.pointer);
        if (under && (intent_.pointerMoved || intent_.click)) {
            if (focused_ != id) focused_ = id;
            out.pressed = intent_.click;
        }
        if (focused_ == id && intent_.accept) out.pressed = true;
    }
    if (!deaf_) items_.push_back({id, place, enabled});
    out.on = enabled && focused_ == id;
    if (calm_) m.on.at = out.on, m.on.speed = m.turn.at = m.turn.speed = m.press.at = m.press.speed = 0;
    else {
        if (out.on && m.on.at < 0.02f && m.on.speed <= 0.1f) m.turn.speed += 42;
        if (out.pressed) m.press.speed -= 7, m.turn.speed += 60;
        m.on.step(out.on, dt_, 19, 0.42f), m.turn.step(0, dt_, 15, 0.16f), m.press.step(0, dt_, 24, 0.3f);
    }
    return out;
}

// Turned by `still` degrees and what shakes it, larger while it is chosen, flat when it is pressed
Paint::Keep Stage::shaken(const State& state, Vec middle, float still, float grows, float swing) {
    const Motion& m = *state.motion;
    const float size = 1 + grows * m.on.at, press = std::clamp(m.press.at, -0.3f, 0.3f);
    return paint_->with(Transform::move(middle.x, middle.y) * Transform::turn(still + swing * std::clamp(m.turn.at, -9.0f, 9.0f)) * Transform::scale(size * (1 - press * 0.45f), size * (1 + press)));
}

// ---------------------------------------------------------------- boards

bool Stage::sign(const std::string& id, std::string_view words, Rect place, bool left, uint32_t seed, bool large, bool enabled) {
    const State state = item(id, place, enabled);
    Paint& p = *paint_;
    const float w = place.w, h = place.h, side = left ? -1.0f : 1.0f;
    const auto keep = shaken(state, place.middle(), (chance(31, seed) - 0.5f) * 7 * side - 4 * side * state.motion->on.at, 0.07f);
    {
        const auto turned = p.with(Transform::scale(side, 1));
        plank(p, -w * 0.49f, -h / 2, w, h, 70 + seed, state.on ? kGold : kWood, true);
        bolt(p, {-12, -h * 0.27f}, 6.5f, 30), bolt(p, {12, h * 0.27f}, 6.5f, 80);
    }
    Lettering l = loud(large ? 90.0f : 52.0f, state.on ? kWhite : enabled ? kPaper : rgb(0xb9a483), large ? 7.0f : 5.0f, Align::Middle);
    l.crooked = 0.9f;
    if (state.on) l.drop = {4, 6};
    l = p.fitted(words, w * 0.74f, l);
    p.text(words, {left ? 2.0f : -4.0f, p.capHeight(l) / 2}, l);
    return state.pressed;
}

bool Stage::button(const std::string& id, std::string_view words, Rect place, uint32_t seed, Look look, bool enabled) {
    const State state = item(id, place, enabled);
    Paint& p = *paint_;
    const float w = place.w, h = place.h;
    const auto keep = shaken(state, place.middle(), (chance(37, seed) - 0.5f) * 3, 0.06f);
    hardShadow(p, look == Look::Wood ? plankShape(-w / 2, -h / 2, w, h, 170 + seed) : box(-w / 2, -h / 2, w, h), {5, 7}, 0.3f);
    const Ink dull{rgb(0xb3a68f), rgb(0x8f836f)};
    if (look == Look::Wood) plank(p, -w / 2, -h / 2, w, h, 170 + seed, !enabled ? dull : state.on ? kGold : kWood, false);
    else plate(p, -w / 2, -h / 2, w, h, 170 + seed, !enabled ? dull : state.on ? kGold : look == Look::Danger ? kRed : kMetal, h * 0.085f);
    Lettering l = loud(h * 0.56f, state.on ? kWhite : enabled ? kPaper : rgb(0xd8cdb6), 4.5f, Align::Middle);
    if (state.on) l.drop = {3, 4};
    l = p.fitted(words, w - (look == Look::Wood ? 44.0f : 62.0f), l);
    p.text(words, {look == Look::Wood ? 6.0f : 0.0f, p.capHeight(l) / 2}, l);
    return state.pressed;
}

namespace {
void rowBack(Paint& p, Rect at, bool on, bool last = false) {
    if (on) {
        const Shape brush = rough(box(at.x, at.y + 2, at.w, at.h - 5), 5, 11);
        hardShadow(p, brush, {5, 6}, 0.28f);
        shaded(p, brush, {kYellow, rgb(0xf2ab00)}, {-3, -7}, 4);
    } else if (!last) {
        const Vec under[] = {{at.x + 14, at.y + at.h - 1}, {at.x + at.w * 0.4f, at.y + at.h + 1}, {at.x + at.w - 14, at.y + at.h - 1}};
        p.line(under, 2.6f, rgb(0xcbb98a), false, true);
    }
}
void arrowHead(Paint& p, Vec at, float size, bool left, Colour ink) {
    const float s = left ? -size : size;
    const Vec head[] = {{at.x - s * 0.5f, at.y - size * 0.75f}, {at.x + s * 0.6f, at.y}, {at.x - s * 0.5f, at.y + size * 0.75f}};
    solid(p, head, ink, 3);
}
}  // namespace

bool Stage::row(const std::string& id, std::string_view words, std::string_view value, Rect place, bool enabled, bool arrow) {
    const State state = item(id, place, enabled);
    Paint& p = *paint_;
    const auto keep = shaken(state, place.middle(), 0, 0.008f, 0.22f);
    const Rect at{-place.w / 2, -place.h / 2, place.w, place.h};
    rowBack(p, at, state.on);
    if (state.on) pointed_ = place;
    const Colour ink = enabled ? kBlack : rgb(0x9a8d70);
    const float right = at.x + at.w - 22 - (arrow ? 26.0f : 0.0f);
    float used = 0;
    if (!value.empty()) {
        Lettering v = p.fitted(value, place.w * 0.52f, plain(24, state.on ? kBlack : rgb(0x6b5a3a), Align::Right));
        used = p.width(value, v) + 20;
        p.text(value, {right, p.capHeight(v) / 2}, v);
    }
    if (arrow) arrowHead(p, {at.x + at.w - 26, 0}, 15, false, state.on ? kRed.light : rgb(0xb0a078));
    const Lettering l = p.fitted(words, right - used - at.x - 26, plain(28, ink));
    p.text(words, {at.x + 26, p.capHeight(l) / 2}, l);
    return state.pressed;
}

bool Stage::toggle(const std::string& id, std::string_view words, bool& on, std::string_view onWord, std::string_view offWord, Rect place) {
    const State state = item(id, place, true);
    bool changed = state.pressed;
    if (state.on && intent_.x && !deaf_) usedX_ = true, changed |= (intent_.x > 0) != on;
    if (changed) on = !on, state.motion->press.speed -= calm_ ? 0 : 3;
    Paint& p = *paint_;
    const auto keep = shaken(state, place.middle(), 0, 0.008f, 0.22f);
    const Rect at{-place.w / 2, -place.h / 2, place.w, place.h};
    rowBack(p, at, state.on);
    if (state.on) pointed_ = place;
    const float w = 128, h = place.h - 18;
    const Lettering l = p.fitted(words, place.w - w - 70, plain(28));
    p.text(words, {at.x + 26, p.capHeight(l) / 2}, l);
    // A switch of metal: its handle is where the word is not
    const float x = at.x + at.w - w - 16;
    const Shape body = rough(roundBox(x, -h / 2, w, h, 9), 1.5f, 5);
    shaded(p, body, on ? kGreen : kDarkMetal, {-2, -5}, 4);
    const float knob = 34, to = on ? x + w - knob - 4 : x + 4;
    Lettering s = p.fitted(on ? onWord : offWord, w - knob - 18, loud(h * 0.56f, kWhite, 3, Align::Middle));
    s.crooked = 0;
    p.text(on ? onWord : offWord, {on ? x + (w - knob) / 2 : x + knob + (w - knob) / 2, p.capHeight(s) / 2}, s);
    const Shape handle = rough(box(to, -h / 2 + 4, knob, h - 8), 1.5f, 8);
    shaded(p, handle, kSmoke, {-3, -4}, 3.5f);
    return changed;
}

bool Stage::choice(const std::string& id, std::string_view words, const std::vector<std::string>& all, int& now, Rect place) {
    const State state = item(id, place, true);
    const int count = static_cast<int>(all.size());
    int by = 0;
    if (state.on && intent_.x && !deaf_) usedX_ = true, by = intent_.x;
    if (state.pressed) by = intent_.click && intent_.pointer.x > place.x + place.w * 0.45f && intent_.pointer.x < place.x + place.w * 0.55f + 60 ? -1 : 1;
    if (by && count > 1) now = (now + by + count) % count;
    Paint& p = *paint_;
    const auto keep = shaken(state, place.middle(), 0, 0.008f, 0.22f);
    const Rect at{-place.w / 2, -place.h / 2, place.w, place.h};
    rowBack(p, at, state.on);
    if (state.on) pointed_ = place;
    const float left = at.w * 0.04f, right = at.x + at.w - 16;
    const Lettering l = p.fitted(words, left - at.x - 40, plain(28));
    p.text(words, {at.x + 26, p.capHeight(l) / 2}, l);
    const Colour arrow = state.on ? kRed.light : rgb(0xb0a078);
    arrowHead(p, {left + 12, 0}, 15, true, arrow), arrowHead(p, {right - 14, 0}, 15, false, arrow);
    if (now >= 0 && now < count) {
        const std::string& value = all[static_cast<size_t>(now)];
        const Lettering v = p.fitted(value, right - left - 74, plain(26, kBlack, Align::Middle));
        p.text(value, {(left + right) / 2, p.capHeight(v) / 2}, v);
    }
    return by != 0;
}

// ---------------------------------------------------------------- lists and long texts

void Stage::scrollBar(Rect place, float from, float shown, float all) {
    if (all <= shown) return;
    Paint& p = *paint_;
    const float x = place.x + place.w - 13, part = shown / all, y = place.y + 4 + (place.h - 8) * (1 - part) * std::clamp(from / (all - shown), 0.0f, 1.0f);
    p.fill(roundBox(x + 3, place.y + 4, 5, place.h - 8, 2.5f), rgb(0xcbb98a));
    solid(p, roundBox(x, y, 11, std::max(26.0f, (place.h - 8) * part), 5), kRed.light, 3);
}

void Stage::jump(const std::string& id, int to) {
    Motion& m = motions_[id];
    m.seen = true, m.index = to, m.place = m.goal = static_cast<float>(std::max(0, to - 3));
}

Stage::Listed Stage::list(const std::string& id, int count, float height, Rect place, const std::function<void(int, Rect, bool)>& draw) {
    const State state = item(id, place, count > 0);
    Motion& m = *state.motion;
    const float shown = place.h / height, most = std::max(0.0f, static_cast<float>(count) - shown);
    m.index = std::clamp(m.index, 0, std::max(0, count - 1));
    Listed out;
    bool follow = false;
    if (state.on && !deaf_) {
        if (const int to = m.index + intent_.y; intent_.y && to >= 0 && to < count) m.index = to, usedY_ = follow = true;
        if (intent_.page) m.index = std::clamp(m.index + intent_.page * std::max(1, static_cast<int>(shown) - 1), 0, std::max(0, count - 1)), follow = true;
        if (intent_.scroll != 0) m.goal += intent_.scroll * 28 / height, m.index = std::clamp(m.index, static_cast<int>(std::ceil(std::clamp(m.goal, 0.0f, most))), static_cast<int>(std::clamp(m.goal, 0.0f, most) + shown) - 1), m.index = std::clamp(m.index, 0, std::max(0, count - 1));
        if ((intent_.pointerMoved || intent_.click) && place.holds(intent_.pointer)) {
            const int under = static_cast<int>(std::floor((intent_.pointer.y - place.y) / height + m.place));
            if (under >= 0 && under < count) m.index = under;
            else if (intent_.click) return out;
        }
        if (state.pressed) out.chosen = m.index;
    }
    if (follow) m.goal = std::clamp(m.goal, static_cast<float>(m.index) + 1.4f - shown, std::max(0.0f, static_cast<float>(m.index) - 0.4f));
    m.goal = std::clamp(m.goal, 0.0f, most);
    m.place = calm_ ? m.goal : m.place + (m.goal - m.place) * (1 - std::exp(-dt_ * 18));
    Paint& p = *paint_;
    p.clip({place.x - 8, place.y - 7}, place.w + 16, place.h + 14);
    for (int i = std::max(0, static_cast<int>(m.place)); i < count && static_cast<float>(i) < m.place + shown; i++) {
        const Rect one{place.x + 6, place.y + (static_cast<float>(i) - m.place) * height, place.w - 26, height};
        const bool on = state.on && i == m.index;
        rowBack(p, one, on);
        if (on) pointed_ = Rect{one.x - 12, std::clamp(one.y, place.y, place.y + place.h - height), one.w, height};
        draw(i, one, on);
    }
    p.unclip();
    scrollBar(place, m.place, shown, static_cast<float>(count));
    out.at = m.index;
    return out;
}

void Stage::reading(const std::string& id, std::string_view words, Rect place, const Lettering& style) {
    const float height = style.size * style.leading, shown = place.h / height;
    Motion& known = motions_[id];
    if (known.of != words) {
        known.of = words, known.lines.clear();
        std::istringstream in(paint_->wrapped(words, place.w - 30, style));
        for (std::string line; std::getline(in, line);) known.lines.push_back(line);
    }
    const float most = std::max(0.0f, static_cast<float>(known.lines.size()) - shown);
    const State state = item(id, place, most > 0);
    Motion& m = *state.motion;
    if (!deaf_) {
        if (state.on && intent_.y && (intent_.y > 0 ? m.goal < most - 0.01f : m.goal > 0.01f)) m.goal += static_cast<float>(intent_.y) * 3, usedY_ = true;
        if (state.on && intent_.page) m.goal += static_cast<float>(intent_.page) * (shown - 1);
        m.goal += intent_.scroll;
    }
    m.goal = std::clamp(m.goal, 0.0f, most);
    m.place = calm_ ? m.goal : m.place + (m.goal - m.place) * (1 - std::exp(-dt_ * 18));
    Paint& p = *paint_;
    p.clip({place.x, place.y}, place.w, place.h);
    for (size_t i = static_cast<size_t>(m.place); i < m.lines.size() && static_cast<float>(i) < m.place + shown + 1; i++) p.text(m.lines[i], {place.x + 4, place.y + (static_cast<float>(i) - m.place + 0.82f) * height}, style);
    p.unclip();
    scrollBar(place, m.place, shown, static_cast<float>(m.lines.size()));
}

// ---------------------------------------------------------------- without anything to choose

void Stage::bar(std::string_view left) {
    Paint& p = *paint_;
    const float W = width_;
    const Shape under = {{-10, 746}, {W * 0.4f, 741}, {W * 0.7f, 747}, {W + 10, 742}, {W + 10, 810}, {-10, 810}};
    solid(p, under, rgb(0x2b2325));
    const Lettering l = plain(24, kPaper);
    float right = W - 30;
    for (auto hint = hints_.rbegin(); hint != hints_.rend(); ++hint) {
        if (controls_.touching && hint->button != Controls::Button::Back) continue;
        const float wide = p.width(hint->words, l), start = right - wide - 47;
        const bool clickable = hint->button == Controls::Button::Back, under2 = clickable && Rect{start, 748, wide + 47, 52}.holds(intent_.pointer);
        if (under2 && intent_.click) backNext_ = true;
        if (controls_.touching) {
            const Shape arrow = {{start+4,774}, {start+20,760}, {start+20,769}, {start+35,769},
                                 {start+35,779}, {start+20,779}, {start+20,788}};
            solid(p, arrow, kYellow);
        } else controls_.picture(p, hint->button, {start + 20, 774}, 44);
        p.text(hint->words, {start + 45, 782}, plain(24, under2 && byPointer_ ? kYellow : kPaper));
        right = start - 22;
    }
    p.text(left, {30, 782}, p.fitted(left, right - 40, l));
}

Rect Stage::billboard(std::string_view title, float width, float top, float bottom, uint32_t seed) {
    Paint& p = *paint_;
    const float x = (width_ - width) / 2, h = bottom - top;
    for (const float post : {x + width * 0.13f, x + width * 0.87f}) shaded(p, rough(box(post - 19, top + 30, 38, 760 - top), 3, seed + static_cast<uint32_t>(post)), kDarkWood, {-11, 0});
    const Shape frame = rough(box(x, top, width, h), 9, seed);
    hardShadow(p, frame, {14, 16}, 0.35f);
    shaded(p, frame, kWood, {-5, -9}, 6);
    p.inside(frame, [&] {
        for (uint32_t i = 0; i < 9; i++) {
            const float at = top + h * (0.04f + 0.115f * static_cast<float>(i)), from = i % 2 ? x + width - 24 : x - 6;
            const Vec grain[] = {{from, at}, {from + 14, at + 3}, {from + 32, at - 1}};
            p.line(curve(grain), 3.4f, kWood.dark, false, true);
        }
    });
    const Rect paper{x + 24, top + 24, width - 48, h - 48};
    const Shape sheet = rough(box(paper.x, paper.y, paper.w, paper.h), 5, seed + 3);
    solid(p, sheet, kPaper, 4.5f);
    p.inside(sheet, [&] { halftone(p, paper.x + paper.w * 0.55f, paper.y + paper.h * 0.55f, paper.w * 0.5f, paper.h * 0.5f, 21, {paper.x + paper.w * 0.72f, paper.y + paper.h * 0.6f}, {paper.x + paper.w * 1.5f, paper.y + paper.h * 1.8f}, rgb(0xe3d1a0)); });
    uint32_t n = 0;
    for (const Vec corner : {Vec{x + 13, top + 14}, Vec{x + width - 13, top + 14}, Vec{x + width - 13, bottom - 14}, Vec{x + 13, bottom - 14}}) bolt(p, corner, 6.5f, 40 * static_cast<float>(++n), kMetal, 2.6f);
    // The board with the title, across the upper edge
    Lettering l = loud(58, kYellow, 6, Align::Middle);
    l.drop = {3, 5};
    l = p.fitted(title, width * 0.62f, l);
    const float wide = p.width(title, l) + 110;
    const auto keep = p.with(Transform::move(x + 40 + wide / 2, top + 6) * Transform::turn(-2.2f));
    hardShadow(p, plankShape(-wide / 2, -42, wide, 84, seed + 7, true), {6, 9}, 0.35f);
    plank(p, -wide / 2, -42, wide, 84, seed + 7, kDarkWood, true);
    p.text(title, {-6, p.capHeight(l) / 2}, l);
    return {paper.x + 26, paper.y + 50, paper.w - 52, paper.h - 66};
}

void Stage::progress(Rect at, float part) {
    Paint& p = *paint_;
    part = std::clamp(part, 0.0f, 1.0f);
    const Shape trough = rough(box(at.x, at.y, at.w, at.h), 3, 4);
    hardShadow(p, trough, {6, 8}, 0.3f);
    solid(p, trough, rgb(0x3a3036), 6);
    const float end = at.x + at.w * part;
    p.inside(trough, [&] {
        p.fill(box(at.x - 5, at.y - 5, end - at.x + 5, at.h + 10), kYellow);
        const float along = calm_ ? 0 : std::fmod(time_ * 40, 48);
        for (float x = at.x - 96 + along; x < end; x += 48) {
            const Vec stripe[] = {{x, at.y + at.h + 5}, {x + at.h, at.y - 5}, {x + at.h + 22, at.y - 5}, {x + 22, at.y + at.h + 5}};
            p.fill(stripe, rgb(0xff9d00));
        }
        p.fill(box(end, at.y - 5, at.w + 10, at.h + 10), rgb(0x3a3036));
        p.fill(box(end - 2, at.y - 5, 5, at.h + 10), kBlack);
    });
    // The rocket pulls it along
    if (part > 0 && part < 1) {
        const float shake = calm_ ? 0 : 2.2f * std::sin(time_ * 37);
        Puff smoke[4];
        for (int i = 0; i < 4; i++) {
            const float back = static_cast<float>(i) + (calm_ ? 0.5f : std::fmod(time_ * 5, 1.0f));
            smoke[i] = {end - 26 - back * 15, at.y + at.h / 2 + 5 * std::sin(back * 3 + 1), 9 + back * 2.2f - (back > 3 ? (back - 3) * 14 : 0)};
        }
        cloud(p, smoke, 3.5f);
        const auto keep = p.with(Transform::move(end + 18, at.y + at.h / 2 + shake) * Transform::scale(0.62f, 0.62f));
        rocket(p);
    }
}

void Stage::tag(std::string_view words, Vec at, float height, const Ink& ink, float* width) {
    Paint& p = *paint_;
    const Lettering l = plain(height * 0.62f, kWhite);
    const float w = p.width(words, l) + height * 0.8f;
    const Shape shape = rough(box(at.x, at.y - height / 2, w, height), 2, static_cast<uint32_t>(words.size()));
    shaded(p, shape, ink, {-2, -4}, 3);
    p.text(words, {at.x + height * 0.4f, at.y + p.capHeight(l) / 2}, l);
    if (width) *width = w;
}

void Stage::pointer() {
    if (!pointed_) {
        pointerSet_ = false;
        return;
    }
    const float goalX = pointed_->x, goalY = pointed_->y + pointed_->h / 2;
    if (!pointerSet_ || calm_) pointerX_ = {goalX, 0}, pointerY_ = {goalY, 0}, pointerSet_ = true;
    pointerX_.step(goalX, dt_, 26, 0.5f), pointerY_.step(goalY, dt_, 26, 0.5f);
    const float jab = calm_ ? 0 : 5 * std::max(0.0f, std::sin(time_ * 4.4f)), x = pointerX_.at - 12 + jab, y = pointerY_.at;
    Paint& p = *paint_;
    spring(p, {x - 66 - jab, y + 2}, {x - 18, y}, 17, 3, 3);
    const auto keep = p.with(Transform::move(x, y) * Transform::turn(-4) * Transform::scale(0.46f, 0.46f));
    glove(p);
}

}  // namespace rerun::ui

#include "shell/seating.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include "data/avatars.h"
#include "shell/page.h"
#include "view/display.h"

namespace rerun::shell {
namespace {

constexpr float kWide = 264, kHigh = 196, kTop = 36;  // the original's panel; below the strip at the top of the page
constexpr std::array<std::array<float, 2>, kSeats> kPanels{{{48, 36}, {328, 36}, {48, 248}, {328, 248}}};
constexpr float kMostWide = 1.42f, kStretched = 1.75f;  // of a cell's height: two rows of large panels, and more rows, which fill the page; the driver stands in the middle

// How high the picture and the names in a cell can be. The smaller it is, the more of its width the name needs: 1.35 of the height for the
// original's panel, 2.1 for a small head with a name beside it
float useful(float wide, float high) {
    const float h = wide >= 130 * 1.35f ? wide / 1.35f : wide <= 40 * 2.1f ? wide / 2.1f : (2.43333f - std::sqrt(2.43333f * 2.43333f - 4 * 0.0083333f * wide)) / (2 * 0.0083333f);
    return std::min(h, high);
}

constexpr Argb kField = 0xff1f4d13;  // what the drivers stand on in their pictures

void label(Canvas& canvas, std::string_view text, float x, float y, float width, float size, Argb colour = colour::kWhite) {
    canvas.text(text, colour, x, y - size * 6, {.scale = size, .centred = true, .shadow = true, .small = true, .maxWidth = std::max(width, 1.0f)});
}

// Presses a line together only as far as it can still be read, and cuts what is too long even then
void brief(Canvas& canvas, std::string text, float x, float y, float width, float size, Argb colour = colour::kWhite, float least = 0.68f) {
    const auto fits = [&](const std::string& line) { return canvas.textSize(line, size, true)[0] * least <= width; };
    if (!fits(text)) {
        std::string cut;
        do {
            while (!text.empty() && (text.back() & 0xc0) == 0x80) text.pop_back();  // a whole letter of UTF-8
            if (!text.empty()) text.pop_back();
            while (!text.empty() && text.back() == ' ') text.pop_back();
            cut = text + "\u2026";
        } while (!text.empty() && !fits(cut));
        text = std::move(cut);
    }
    label(canvas, text, x, y, width, size, colour);
}

}  // namespace

Seating seating(size_t own, size_t others, float left, float right, float bottom) {
    Seating out;
    own = std::min(own, kSeats);
    if (own + others <= kSeats) {
        for (size_t i = 0; i < own + others; i++) out.seats.push_back({kPanels[i][0], kPanels[i][1], kWide, kHigh});
        return out;
    }
    const float width = right - left, height = bottom - kTop;
    const int mine = static_cast<int>(own), away = static_cast<int>(others);
    struct Plan {
        float worth = -1e9f, wide = 0, high = 0;
        int columns = 0, rows = 0, a = 0, b = 0, across = 1;
    } best;
    for (const float least : {56.0f, 30.0f, 12.0f}) {
        for (int rows = 2; rows <= 16; rows++) {
            const float high = height / static_cast<float>(rows);
            for (int columns = 1; columns <= 64; columns++) {
                const float wide = std::min(width / static_cast<float>(columns), high > 60 ? (rows == 2 ? kMostWide : kStretched) * high : 2.6f * high);
                if (wide < least) break;
                if (rows * columns < away) continue;
                const float use = useful(wide, high);
                for (int lines = 1; lines <= std::min(mine ? mine : 1, 2); lines++) {
                    const int across = mine ? (mine + lines - 1) / lines : 0;
                    for (int a = 1; a <= (mine ? columns / across : 1); a++)
                        for (int b = 1; b <= (mine ? rows / lines : 1); b++) {
                            const int spare = columns * rows - mine * a * b - away;
                            if (spare < 0) break;
                            float worth = use / 200 - 0.25f * static_cast<float>(spare) / static_cast<float>(columns * rows);
                            worth -= 0.35f * (1 - use / high);  // empty over the driver
                            if (rows > 2) worth -= 0.4f * (1 - wide * static_cast<float>(columns) / width);
                            if (rows > 2) worth -= 0.12f * static_cast<float>(spare / columns + spare / rows);  // whole lines without anybody
                            if (mine) {
                                const float w = wide * static_cast<float>(a), h = high * static_cast<float>(b), large = std::min(w / kWide, h / kHigh);
                                worth -= 0.5f * (1 - large * large * kWide * kHigh / (w * h));  // the page of one player keeps its shape
                                if (large * kHigh < use - 3 || w > 1.8f * h || w < h) continue;
                                worth += 0.45f * std::min(large, 1.0f) - 0.4f * std::max(0.0f, large - 1.25f) - 3 * std::max(0.0f, (mine < 3 ? 0.8f : 0.5f) - large);
                            }
                            if (worth > best.worth + 1e-5f) best = {worth, wide, high, columns, rows, a, b, across};
                        }
                }
            }
        }
        if (best.rows) break;
    }
    out.rows = best.rows, out.top = kTop, out.wide = best.wide, out.high = best.high;
    // The own panels stay where they are, with as many columns on either side as fit; what is left over goes to both sides
    const float all = best.wide * static_cast<float>(best.columns);
    const float home = left > -best.wide / 2 ? left : kPanels[0][0];  // in the corner when no column fits beside it
    const int last = best.columns - best.a * best.across;
    int first = 0;
    float off = 1e9f;
    for (int column = 0; column <= last; column++) {
        const float from = std::clamp(home - best.wide * static_cast<float>(column), left, std::max(left, right - all));
        const float moved = std::abs(from + best.wide * static_cast<float>(column) - home), uneven = std::abs(from + all / 2 - (left + right) / 2);
        if (const float much = moved * 4 + uneven; much < off - 0.01f) off = much, first = column, out.left = from;
    }
    const auto place = [&](int column, int row, int columns, int rows) {
        out.seats.push_back({out.left + best.wide * static_cast<float>(column), out.top + best.high * static_cast<float>(row), best.wide * static_cast<float>(columns), best.high * static_cast<float>(rows)});
    };
    for (int i = 0; i < mine; i++) {
        out.own.push_back({first + i % best.across * best.a, i / best.across * best.b, best.a, best.b});
        place(out.own.back().column, out.own.back().row, best.a, best.b);
    }
    struct Cell {
        int column, row;
        float far;
    };
    std::vector<Cell> cells;
    for (int row = 0; row < best.rows; row++)
        for (int column = 0; column < best.columns; column++) {
            float far = mine ? 1e9f : 0;
            for (const Seating::Block& block : out.own) {
                const float x = static_cast<float>(std::max({block.column - column, column - block.column - block.columns + 1, 0})) * best.wide;
                const float y = static_cast<float>(std::max({block.row - row, row - block.row - block.rows + 1, 0})) * best.high;
                far = std::min(far, std::hypot(x, y));
            }
            if (far > 0 || !mine) cells.push_back({column, row, far});
        }
    std::stable_sort(cells.begin(), cells.end(), [](const Cell& a, const Cell& b) { return a.far < b.far - 0.5f; });
    for (const Cell& cell : cells) place(cell.column, cell.row, 1, 1);
    const auto end = out.seats.begin() + mine + away;
    out.spare.assign(end, out.seats.end());
    out.seats.erase(end, out.seats.end());
    return out;
}

std::vector<Box> grouped(const Seating& seating, size_t own, std::span<const uint8_t> teams) {
    std::vector<Box> seats = seating.seats;
    seats.insert(seats.end(), seating.spare.begin(), seating.spare.end());
    const size_t count = seats.size();
    std::vector<float> apart(count * count);  // from middle to middle, below 0 when they do not touch
    for (size_t a = 0; a < count; a++)
        for (size_t b = 0; b < count; b++) {
            const Box &p = seats[a], &q = seats[b];
            const float x = std::min(p.x + p.w, q.x + q.w) - std::max(p.x, q.x), y = std::min(p.y + p.h, q.y + q.h) - std::max(p.y, q.y);
            const float far = std::hypot(p.x + p.w / 2 - q.x - q.w / 2, p.y + p.h / 2 - q.y - q.h / 2);
            apart[a * count + b] = (x > -20 && y > 10) || (y > -20 && x > 10) ? far : -far;  // the original's four stand 16 apart
        }
    std::vector<uint8_t> order;  // the teams, the large ones first
    for (const uint8_t team : teams)
        if (team && std::ranges::find(order, team) == order.end()) order.push_back(team);
    std::ranges::sort(order, {}, [&](uint8_t team) { return std::pair(-std::ranges::count(teams, team), team); });
    // What is wrong with a team that has these panels: its pieces first, then how far they lie apart
    std::vector<size_t> its, piece;  // the panels of the team asked for, and the piece each belongs to
    const auto price = [&](const std::vector<uint8_t>& at, uint8_t team) {
        if (!team) return 0.0f;
        its.clear();
        for (size_t i = 0; i < count; i++)
            if (at[i] == team) its.push_back(i);
        float sum = 0;
        piece.resize(its.size());
        for (size_t i = 0; i < its.size(); i++) piece[i] = i;
        size_t pieces = its.size();
        for (size_t i = 0; i < its.size(); i++)
            for (size_t k = 0; k < i; k++) {
                const float far = apart[its[i] * count + its[k]];
                sum += std::abs(far);
                if (const size_t from = piece[i], to = piece[k]; far > 0 && from != to) std::ranges::replace(piece, from, to), pieces--;
            }
        return sum + 1e5f * static_cast<float>(pieces);
    };
    std::vector<uint8_t> best;
    float least = 1e18f;
    std::vector<size_t> way(count - own);
    for (size_t turn = 0; turn < std::max<size_t>(order.size(), 1) * 3; turn++) {
        // One after the other, from the panels of who plays here outwards, by columns or by rows. Then two change places wherever that helps
        for (size_t i = 0; i < way.size(); i++) way[i] = own + i;
        if (turn % 3) std::ranges::stable_sort(way, {}, [&](size_t i) { return turn % 3 == 1 ? std::pair(seats[i].x, seats[i].y) : std::pair(seats[i].y, seats[i].x); });
        std::vector<uint8_t> at(teams.begin(), teams.begin() + static_cast<std::ptrdiff_t>(own));
        at.resize(count);
        size_t next = 0;
        for (size_t k = 0; k < order.size(); k++) {
            const uint8_t team = order[(k + turn / 3) % order.size()];
            for (auto left = std::count(teams.begin() + static_cast<std::ptrdiff_t>(own), teams.end(), team); left > 0; left--) at[way[next++]] = team;
        }
        std::array<float, 256> now{};  // the price of each team as they stand
        for (const uint8_t team : order) now[team] = price(at, team);
        for (bool better = true; better;) {
            better = false;
            for (size_t a = own; a < count; a++)
                for (size_t b = own; b < a; b++) {
                    if (at[a] == at[b]) continue;
                    std::swap(at[a], at[b]);
                    const float one = price(at, at[a]), other = price(at, at[b]);
                    if (one + other < now[at[a]] + now[at[b]] - 0.5f) better = true, now[at[a]] = one, now[at[b]] = other;
                    else std::swap(at[a], at[b]);
                }
        }
        float all = 0;
        for (const uint8_t team : order) all += price(at, team);
        if (all < least - 0.5f) least = all, best = std::move(at);
        if (least < 1e5f * static_cast<float>(order.size()) + 9e4f) break;  // no team is in pieces
    }
    std::vector<Box> out(seats.begin(), seats.begin() + static_cast<std::ptrdiff_t>(own));
    std::vector<bool> taken(count);
    for (size_t i = own; i < teams.size(); i++) {
        size_t seat = own;
        while (taken[seat] || best[seat] != teams[i]) seat++;
        taken[seat] = true, out.push_back(seats[seat]);
    }
    return out;
}

size_t beside(std::span<const Box> seats, size_t from, int x, int y) {
    if (from >= seats.size()) return from;
    const auto middle = [](const Box& b) { return std::array<float, 2>{b.x + b.w / 2, b.y + b.h / 2}; };
    const auto here = middle(seats[from]);
    size_t best = from;
    float least = 1e9f;
    for (size_t i = 0; i < seats.size(); i++) {
        const auto there = middle(seats[i]);
        const float dx = there[0] - here[0], dy = there[1] - here[1];
        const float ahead = dx * static_cast<float>(x) + dy * static_cast<float>(y), aside = std::abs(x ? dy : dx);
        // Only what begins behind the edge of this one; beside a large panel stand several, the nearest to its middle comes first
        const float edge = x ? (seats[from].w + seats[i].w) / 2 : (seats[from].h + seats[i].h) / 2;
        if (i == from || ahead < edge - 1) continue;
        if (const float far = ahead - edge + 2 * aside; far < least) least = far, best = i;
    }
    return best;
}

float Seating::beam() const { return std::clamp(high * 0.087f, 3.0f, 17.0f); }

void drawGrid(Canvas& canvas, const Seating& s, float light) {
    if (!s.rows || light <= 0) return;
    const float beam = s.beam();
    const auto faded = [light](Argb colour) { return (colour & 0xffffff) | static_cast<Argb>(std::lround(255 * std::min(light, 1.0f))) << 24; };
    const auto inside = [&s](int column, int row, bool upright) {  // the line before this cell runs through one of the own panels
        for (const Seating::Block& b : s.own) {
            const bool in = column >= b.column && column < b.column + b.columns && row >= b.row && row < b.row + b.rows;
            if (in && (upright ? column > b.column : row > b.row)) return true;
        }
        return false;
    };
    // As the beam of the original's page, repeated along the whole page so that the pieces of all the cells meet
    const auto piece = [&](float from, float to, float across, bool upright) {
        if (beam < 9) {  // too narrow for its rivets
            for (const auto& [half, colour] : {std::pair{beam / 2, 0xff393840}, std::pair{beam / 2 - std::min(1.0f, beam * 0.22f), 0xff7d7986}})
                upright ? canvas.area(across - half, from, across + half, to, faded(colour)) : canvas.area(from, across - half, to, across + half, faded(colour));
            return;
        }
        constexpr std::array<float, 4> kBeam{0.375f, 0.1015625f, 0.640625f, 0.9375f};
        const float length = 107 * beam / 17;
        for (float at = std::floor(from / length) * length; at < to - 0.01f; at += length) {
            const float a = std::max(at, from), b = std::min(at + length, to);
            if (b - a < 0.05f) continue;
            const auto part = [&](float v) { return kBeam[1] + (kBeam[3] - kBeam[1]) * (v - at) / length; };
            const Canvas::Look look{.colour = faded(colour::kPicture), .part = {kBeam[0], part(a), kBeam[2], part(b)}, .turn = upright ? 0 : -std::numbers::pi_v<float> / 2};
            upright ? canvas.turned("charsel-beam", across, (a + b) / 2, beam / 2, (b - a) / 2, look) : canvas.turned("charsel-beam", (a + b) / 2, across, beam / 2, (b - a) / 2, look);
        }
    };
    const int before = -static_cast<int>(std::ceil((s.left - canvas.left()) / s.wide)), after = static_cast<int>(std::ceil((canvas.right() - s.left) / s.wide));
    const auto x = [&s](int column) { return s.left + s.wide * static_cast<float>(column); };
    const auto y = [&s](int row) { return s.top + s.high * static_cast<float>(row); };
    for (int row = 0; row < s.rows; row++)
        for (int column = before; column <= after; column++)
            if (!inside(column, row, true)) piece(y(row), y(row + 1), x(column), true);
    for (int row = 0; row <= s.rows; row++)
        for (int column = before; column < after; column++)
            if (row == s.rows || !inside(column, row, false)) piece(x(column), x(column + 1), y(row), false);
    if (beam < 9) return;
    float turn = 0.25f;
    for (int row = 0; row <= s.rows; row++)
        for (int column = before; column <= after; column++, turn += 0.5f) {
            const bool through = row < s.rows && inside(column, row, true) && (row == 0 || inside(column, row - 1, true)) && inside(column, row, false);
            const bool edge = (row == s.rows || row == 0) ? row < s.rows ? inside(column, row, true) : inside(column, row - 1, true) : false;
            if (!through && !edge) canvas.turned("charsel-screw", x(column), y(row), beam * 0.94f, beam * 0.94f, {.colour = faded(colour::kPicture), .turn = -turn});
        }
}

SeatKind kindOf(const Box& box, float pixels, bool touch) {
    // A panel of the same share of the screen shows less on a small one: 1.5 pixels to a unit are 720 lines
    const float fine = std::min(pixels / 1.5f, 1.25f) * (touch ? 0.85f : 1);
    if (box.h * fine >= 74 && box.w * fine >= 100) return SeatKind::Full;
    return box.h * fine >= 40 && box.w * fine >= 88 ? SeatKind::Portrait : SeatKind::Icon;
}

Canvas drawGround(Canvas& canvas, bool driver, const Box& box, bool faded) {
    const auto [x, y, w, h] = box;
    const float size = std::min(w / kWide, h / kHigh), left = x + (w - kWide * size) / 2, top = y + h - kHigh * size, right = left + kWide * size;
    canvas.area(x, y, x + w, y + h, colour::kPage);
    const Argb field = (faded ? 0x80000000 : 0xff000000) | (kField & 0xffffff);
    for (const auto& [l, t, r, b] : {std::array{x, y, left, y + h}, std::array{right, y, x + w, y + h}, std::array{left, y, right, top}})
        if (driver && r - l > 0.01f && b - t > 0.01f) canvas.area(l, t, r, b, field);
    return canvas.within(left, top, size);
}

void drawSeat(Canvas& canvas, const Lists& lists, const SeatCard& card, const Box& box, SeatKind kind) {
    const auto [x, y, w, h] = box;
    const float size = std::min(w / kWide, h / kHigh);
    const Argb ink = card.ready ? colour::kGreen : colour::kWhite;
    // From the right in the upper corner: who plays here with what, the host, ready
    const auto marks = [&](float right, float top, float high, bool pad, bool ready) {
        if (pad && card.pad >= 0) canvas.picture("charsel-" + std::to_string(card.pad + 1) + "pon", right - high * 1.35f, top - high * 0.1f, right, top + high * 1.25f), right -= high * 1.4f;
        for (const auto& [shown, name] : {std::pair{card.host, "mark-host"}, std::pair{ready && card.ready, "mark-ready"}})
            if (shown) canvas.picture(name, right - high, top, right, top + high, {.colour = colour::kWhite}), right -= high * 1.08f;
        return right;
    };
    const auto frame = [&] {  // who plays here
        const float t = std::clamp(h * 0.015f, 1.0f, 2.5f);
        for (const auto& [l, up, r, down] : {std::array{x, y, x + w, y + t}, std::array{x, y + h - t, x + w, y + h}, std::array{x, y + t, x + t, y + h - t}, std::array{x + w - t, y + t, x + w, y + h - t}})
            canvas.area(l, up, r, down, colour::kGreen);
    };
    if (kind == SeatKind::Full) {
        const bool large = size >= 0.75f;  // the original's words over the picture have room
        Canvas panel = drawGround(canvas, card.driver, box, card.ready && large);
        if (card.driver) panel.picture(card.driver->box, 0, 0, kWide, kHigh, {.colour = card.ready && large ? 0x80ffffffu : 0xffffffffu});
        else panel.picture("charsel-marquee", 32, 52, 232, 116);
        const float letters = std::clamp(size, 0.55f, 1.1f), line = 32 * letters;
        const bool whole = size >= 0.95f;
        if (!whole && card.driver) canvas.area(x, y, x + w, y + line * 0.82f, card.ready && !large ? 0xe0267a0c : 0xa0102008);
        const float right = marks(x + w - 3 * letters, y + 2 * letters, (whole ? 30 : 22) * letters, true, !large);
        float left = x + 4 * letters;
        if (card.avatar) {
            const float face = 28 * letters;
            drawAvatar(canvas, lists, card.avatar, left, y + 1, face, colour::kWhite);
            left += face;
        }
        brief(canvas, card.name, (left + right) / 2, y, right - left - 4, letters);
        if (card.driver && large) label(canvas, card.driver->name, x + w / 2, y + 36 * letters, w * 0.72f, letters);
        if (!card.driver) label(panel, card.status, kWide / 2, 68, 150, 1, ink);
        else if ((card.ready && large) || card.says) label(canvas, card.status, x + w / 2, large ? y + 68 * letters : y + h * 0.42f, w * 0.77f, std::max(letters, 0.7f), ink);
        if (card.pad >= 0) frame();
        return;
    }
    canvas.area(x, y, x + w, y + h, card.ready && card.driver ? kField : colour::kDarkGreen);
    const std::string& head = card.driver ? card.driver->head : std::string();
    if (kind == SeatKind::Portrait) {
        const float face = card.driver ? std::min(h - 2, w * 0.4f) : 0;
        if (card.driver) canvas.picture(head, x + 1, y + (h - face) / 2, x + 1 + face, y + (h + face) / 2);
        const float from = x + face + 3, letters = std::clamp(h / 68, 0.5f, 0.85f), mark = std::min(h * 0.4f, 18.0f);
        brief(canvas, card.name, (from + x + w - 2) / 2, y + h * 0.05f, x + w - 2 - from, letters);
        const float right = marks(x + w - 2, y + h * 0.54f, mark, card.pad >= 0, true);
        brief(canvas, card.driver && !card.says ? card.driver->shortName : card.status, (from + right) / 2, y + h * 0.52f, right - from, letters * 0.9f, ink, 0.4f);  // one of ten, known by the head beside it
        return;
    }
    // The head with its marks, and the name under it; in a long low cell beside it
    const bool long_ = w > 2.6f * h;
    const float face = long_ ? h - 1 : h * 0.68f, letters = std::clamp((long_ ? h : h * 0.42f) / 26, 0.3f, 0.62f), mark = std::min(face * 0.62f, 15.0f);
    if (card.driver) canvas.picture(head, x + 1, y, x + 1 + face, y + face);
    const float right = marks(x + w - 1, y + 1, mark, true, true);
    if (long_) brief(canvas, card.name, (x + face + right) / 2, y + (h - 26 * letters) / 2, right - x - face - 2, letters);
    else {
        if (card.says && !card.driver) brief(canvas, card.status, (x + face + right) / 2, y, right - x - face - 2, letters * 0.8f, ink);
        brief(canvas, card.name, x + w / 2, y + h - 27 * letters, w - 3, letters);
    }
}

void drawTeam(Canvas& canvas, const SeatCard& card, const Box& box, SeatKind kind) {
    if (card.sign.empty()) return;
    const auto [x, y, w, h] = box;
    const float t = std::clamp(h * 0.03f, 1.3f, 4.5f);
    for (const auto& [l, up, r, down] : {std::array{x, y, x + w, y + t}, std::array{x, y + h - t, x + w, y + h}, std::array{x, y + t, x + t, y + h - t}, std::array{x + w - t, y + t, x + w, y + h - t}})
        canvas.area(l, up, r, down, card.team);
    const float size = std::min(w / kWide, h / kHigh);
    float left, top, high;
    if (kind == SeatKind::Full) {  // under the number, the crown and the tick
        high = 34 * std::clamp(size, 0.6f, 1.2f), left = x + w - high - 2 * t;
        top = card.pad >= 0 ? y + h - (kHigh - (card.host ? 82 : 50)) * size : y + 34 * std::clamp(size, 0.55f, 1.1f);
    } else if (kind == SeatKind::Portrait) high = h * 0.42f, left = x + t, top = y + h - high - t;
    else high = std::min(h * 0.44f, 15.0f), left = x + (w > 2.6f * h ? h : h * 0.68f), top = y + t;
    canvas.picture(card.sign, left, top, left + high, top + high, {.colour = card.team});
}

void drawCountdown(Canvas& canvas, float seconds) {
    if (seconds <= 0) return;
    const float number = std::ceil(seconds), age = number - seconds;  // of this second
    const auto [down, high] = view::drop(age);
    const float gone = std::max(0.0f, (age - 0.7f) / 0.3f);
    const std::string text = std::to_string(static_cast<int>(number));
    constexpr float kSize = 5.5f;
    const float scale = kSize * high, wide = 1 / (high * std::sqrt(high));
    const float half = canvas.textSize("0", scale)[1] / 2, y = canvas.top() - 2 * half + (240 + canvas.lineHigh(kSize) / 2 - canvas.top()) * down + 420 * gone * gone;  // the feet stand
    const auto write = [&](Argb colour, float x, float up) {
        canvas.text(text, colour, 320 + x, y + up, {.scale = scale, .centred = true, .wide = wide});
    };
    for (int i = 0; i < 16; i++) {
        const float turn = static_cast<float>(i) * std::numbers::pi_v<float> / 8;
        write(colour::kBlack, 7 * std::cos(turn), 7 * std::sin(turn));
    }
    write(colour::kWhite, 0, 0);
}

}  // namespace rerun::shell

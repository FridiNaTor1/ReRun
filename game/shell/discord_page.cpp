#include "shell/discord_page.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

#include "art/drawing.h"

namespace rerun::shell {

const std::array<uint64_t, kCodeSize> kDiscordCode{
    0x1fca86d7f, 0x104869541, 0x1756a6f5d, 0x175186f5d, 0x174e29a5d, 0x10426f941, 0x1fd55557f, 0x00005f200, 0x036019b0c, 0x1991210bc, 0x01435ca63,
    0x1483982fc, 0x037f73f79, 0x1ca078e8e, 0x1ed2171a0, 0x1c32d93f7, 0x11de942e2, 0x068b4ddfa, 0x087a6121d, 0x16bfe239d, 0x13f16206a, 0x1f388dd70,
    0x13eae6a57, 0x14352e717, 0x1b429bbf1, 0x001a4bd1a, 0x1fdbd9158, 0x1042b3f1e, 0x1758a3ff2, 0x1758f0dae, 0x174a6d71b, 0x1042e3a0f, 0x1fcf85b50};

namespace {

constexpr float kLeft = 12, kTop = 102, kSide = 304;                    // the sheet
constexpr float kFieldLeft = 336, kFieldRight = 620, kFieldTop = 120, kFieldBottom = 248;  // the green field beside it
constexpr float kButtons = 317, kFirst = 258, kEach = 50;

using Corner = std::pair<int, int>;

bool dark(int x, int y) {
    constexpr int kSize = kCodeSize, kMiddle = kSize / 2, kSign = kCodeSign;
    if (x < 0 || y < 0 || x >= kSize || y >= kSize || (std::abs(x - kMiddle) <= kSign && std::abs(y - kMiddle) <= kSign)) return false;
    return kDiscordCode[static_cast<size_t>(y)] >> (kSize - 1 - x) & 1;
}

// As if by hand: no corner is quite where it belongs, and always at the same wrong place
art::Vec byHand(Corner at) {
    constexpr float kMost = 0.07f;
    const auto off = [&](uint32_t by) {
        uint32_t n = static_cast<uint32_t>(at.first) * 73856093u ^ static_cast<uint32_t>(at.second) * 19349663u ^ by;
        n = (n ^ n >> 13) * 1274126177u;
        return (static_cast<float>((n ^ n >> 16) % 1024) / 511.5f - 1) * kMost;
    };
    return {static_cast<float>(at.first) + kCodeEdge + off(1), static_cast<float>(at.second) + kCodeEdge + off(2)};
}

// In hundredths of a module, around the dark ones that touch each other: curves from the middle of one side to the middle of the next, so that every corner is round
std::string ink() {
    std::multimap<Corner, Corner> sides;  // the dark is on the right of each
    constexpr int kSize = kCodeSize;
    for (int y = 0; y < kSize; y++)
        for (int x = 0; x < kSize; x++) {
            if (!dark(x, y)) continue;
            if (!dark(x, y - 1)) sides.insert({{x, y}, {x + 1, y}});
            if (!dark(x + 1, y)) sides.insert({{x + 1, y}, {x + 1, y + 1}});
            if (!dark(x, y + 1)) sides.insert({{x + 1, y + 1}, {x, y + 1}});
            if (!dark(x - 1, y)) sides.insert({{x, y + 1}, {x, y}});
        }
    std::string out;
    const auto put = [&](art::Vec at) { out += std::to_string(std::lround(at.x * 100)) + " " + std::to_string(std::lround(at.y * 100)) + " "; };
    while (!sides.empty()) {
        std::vector<Corner> round;
        auto side = sides.begin();
        const Corner first = side->first;
        while (true) {
            const Corner from = side->first, to = side->second;
            round.push_back(from);
            sides.erase(side);
            if (to == first) break;
            // Two modules that touch at a corner only stay two: there it turns right
            const auto [one, end] = sides.equal_range(to);
            side = one;
            const Corner right{to.first - (to.second - from.second), to.second + (to.first - from.first)};
            for (auto next = one; next != end; ++next)
                if (next->second == right) side = next;
        }
        std::vector<art::Vec> corners;
        for (const Corner& corner : round) corners.push_back(byHand(corner));
        const auto between = [&](size_t i) {
            const art::Vec a = corners[i], b = corners[(i + 1) % corners.size()];
            return art::Vec{(a.x + b.x) / 2, (a.y + b.y) / 2};
        };
        out += "M", put(between(corners.size() - 1));
        for (size_t i = 0; i < corners.size(); i++) out += "Q", put(corners[i]), put(between(i));
        out += "Z";
    }
    return out;
}

// Drawn once for each height of the screen, like our other pictures
std::string sheet(Canvas& canvas) {
    constexpr std::array kHeights{480, 720, 960, 1080, 1440, 2160};
    const int height = *std::lower_bound(kHeights.begin(), kHeights.end() - 1, static_cast<int>(std::lround(canvas.pixels() * 480)));
    std::string name = "discord-code-" + std::to_string(height);
    if (canvas.owns(name)) return name;
    const auto pixels = static_cast<uint32_t>(std::lround(kSide * static_cast<float>(height) / 480));
    canvas.own(name, art::render(art::readDrawing(codeDrawing()), pixels, pixels));
    return name;
}

}  // namespace

std::string codeDrawing() {
    constexpr const char* kBolt = "<circle r='.95' fill='#383840'/><circle cx='-.1' cy='-.1' r='.6' fill='#827989'/><circle cx='-.25' cy='-.3' r='.25' fill='#aea7b4'/></g>";
    std::string out = "<svg viewBox='0 0 47 47'>"
        "<path fill='#56545c' stroke='#393840' stroke-width='.5' d='M.7 1.2L45.9 .4L46.6 1.4L46.5 46.4L1.4 46.7L.5 45.9Z'/>"
        "<path fill='#807989' stroke='#393840' stroke-width='.4' d='M.7 1.2L45.9 .5L45.7 45.5L.5 45.9Z'/>"
        "<path fill='#fff9e6' stroke='#14100a' stroke-width='.9' d='M2.8 2.7Q23 2.3 44.3 2.8Q43.9 23 44.4 44.2Q24 44.6 2.7 44.3Q3.1 24 2.8 2.7Z'/>";
    for (const char* at : {"1.75 2.1", "45.05 1.6", "1.65 45", "44.9 44.8"}) out += "<g transform='translate(" + std::string(at) + ") scale(.8)'>" + kBolt;
    out += "<path transform='scale(.01)' fill='#14100a' fill-rule='evenodd' d='" + ink() + "'/>";
    // The game's explosion, as in the frame of its first event
    return out + "<g transform='translate(19.3 19.4) scale(.083)'>"
        "<path fill='#14100a' stroke='#14100a' stroke-width='9' d='M24 2L29 2Q49 42 66 3L71 4Q62 35 96 32C63 45 68 64 103 73Q63 56 60 97L54 96Q45 59 17 97L12 96Q39 55 4 59Q26 47 0 28Q34 45 24 2Z'/>"
        "<path fill='#c60021' d='M24 2L29 2Q49 42 66 3L71 4Q62 35 96 32C63 45 68 64 103 73Q63 56 60 97L54 96Q45 59 17 97L12 96Q39 55 4 59Q26 47 0 28Q34 45 24 2Z'/>"
        "<path transform='translate(-4.8 -5.1) scale(1.11)' fill='#ffdf00' d='M31.4 21Q43 38 58.2 24.5Q55 41 70.31 39.9Q57.2 51 69.44 59.4Q51.72 55 50.71 74Q42.6 56 28 69Q34.31 57 17 52.61Q29 49 19.11 36Q36 41 31.4 21Z'/>"
        "</g></svg>";
}

DiscordPage::DiscordPage(Context& context) : ListPage(context, context.texts["discord_join"]) {
    const Texts& t = c.texts;
    if (c.state.openLink) add<Button>(t["discord_open"], kButtons, kFirst, [this] { c.state.openLink(kDiscord); });
    add<Button>(t["back"], kButtons, kFirst + kEach * static_cast<float>(items.size()), [this] { leaves_ = true; });
    girder.arrows = false;
    select(0);
}

void DiscordPage::onPress(size_t, bool accept) {
    if (accept) items[static_cast<size_t>(selected())]->press(0);
    else leaves_ = true, c.sounds.play("interfacepageturn");
}

bool DiscordPage::step(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before) {
    for (size_t p = 0; p < kSeats; p++) {
        const Hands& now = hands[p];
        const auto fresh = [&](bool Hands::*key) { return now.*key && !(before[p].*key); };
        if (now.tap) tap(now.x, now.y);
        if (fresh(&Hands::up)) move(p, 1, true);
        if (fresh(&Hands::down)) move(p, -1, true);
        if (fresh(&Hands::accept)) press(p, true);
        if (fresh(&Hands::back)) press(p, false);
    }
    Page::step();
    return std::exchange(leaves_, false);
}

void DiscordPage::draw(Canvas& canvas, double now) const {
    const Texts& t = c.texts;
    canvas.wall();
    canvas.picture(sheet(canvas), kLeft, kTop, kLeft + kSide, kTop + kSide);
    canvas.area(kFieldLeft - 12, kFieldTop - 12, kFieldRight, kFieldBottom, colour::kPanel);
    canvas.area(kFieldLeft, kFieldTop, kFieldRight, kFieldBottom, colour::kDarkGreen);
    constexpr float kMiddle = (kFieldLeft + kFieldRight) / 2, kWide = kFieldRight - kFieldLeft - 20;
    const std::string talk = canvas.wrapped(t["discord_talk"], kWide, 1);
    const float high = canvas.textSize(talk, 1)[1];
    canvas.text(talk, colour::kGreen, kMiddle, kFieldTop + 6 + std::max(0.0f, (78 - high) / 2), {.scale = 1, .centred = true, .maxWidth = kWide});
    canvas.text(std::string_view(kDiscord).substr(8), colour::kWhite, kMiddle, kFieldBottom - 38, {.scale = 0.9f, .centred = true, .small = true, .maxWidth = kWide});
    drawItems(canvas, now);
    if (const Item& last = *items.back(); !last.selected) canvas.button(Menu::Back, last.x + 288, last.y + 32, 16);
    girder.draw(canvas, since(now), title());
}

}  // namespace rerun::shell

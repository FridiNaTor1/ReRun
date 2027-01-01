#include "view/match_view.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "io/text.h"

namespace rerun::view {
namespace {

constexpr float kGap = 1 / 480.0f, kQuarter = 0.4984375f;

}  // namespace

bool besideEachOther(size_t seats, const match::Rules& rules, bool wanted, float width, float height) {
    return wanted && seats == 2 && rules.overdrive() && width > 1.5f * height;
}

Share shareOf(size_t seat, const std::vector<match::Seat>& seats, bool beside) {
    if (seats.size() <= 1) return {};
    if (beside) return {seat == 0 ? 0 : 1 - kQuarter, 0, kQuarter, 1};
    if (seats.size() == 2) return seat == 0 ? Share{0, 0, 1, 0.5f - kGap} : Share{0, 0.5f + kGap, 1, 0.5f - kGap};
    const size_t place = seats.size() == 3 ? std::min<size_t>(static_cast<size_t>(seats[seat].pad), 3) : seat;
    return {place % 2 ? 1 - kQuarter : 0, place / 2 ? 1 - kQuarter : 0, kQuarter, kQuarter};
}

Surroundings surroundingsOf(const LevelData& level) {
    const pita::LevelSettings settings = pita::levelSettings(ownLevel(level));
    Surroundings out;
    out.look.signals.fill(1);
    out.look.surroundings = settings.surroundings;
    out.look.light = settings.light.value_or(Scene::Look{}.light);
    out.farthest = settings.farthest;
    const uint32_t c = settings.background.value_or(0);
    out.background = (c & 0xff) << 16 | (c & 0xff00) | c >> 16;
    return out;
}

Vec3 surroundingsIn(Drawing drawing, const Vec3& ofLevel, bool hdLighting, const world::Picture* picture) {
    if (picture && picture->surroundings) {
        const auto& rgb = *picture->surroundings;
        return {rgb[0], rgb[1], rgb[2]};
    }
    if (drawing == Drawing::Plastic) return {};
    // The Xbox versions of TR1 have no ambient light. The later
    // editions use the ordinary arena value here.
    if (hdLighting && ofLevel == Vec3{}) return {0.125f, 0.125f, 0.125f};
    return ofLevel;
}

uint32_t backgroundIn(Drawing drawing, uint32_t ofLevel, bool hdLighting) {
    if (drawing == Drawing::Pencil) return kPaper;
    // HD Europe 0x1c9168: the render target gets a second clear
    // (0x1cc264–0x1cc290) after the one using background_color.
    return hdLighting ? 0xff000000u : ofLevel;
}

MatchView::MatchView(const Disc& disc, Flat& flat) : scene_(disc), display_(disc, flat), flat_(flat) {}

void MatchView::start(const LevelData& level, const match::MatchSetup& setup, std::vector<match::Seat> seats) {
    scene_.use(level);
    display_.use(level);
    effects_.use(level);
    things_ = {};
    around_ = surroundingsOf(level);
    ownSurroundings_ = around_.look.surroundings;
    setup_ = setup, seats_ = std::move(seats);
}

void MatchView::step(const world::Picture& picture) {
    picture_ = &picture;
    things_.take(picture);
    if (setup_.teams()) things_.paintFlags(flat_);
    scene_.keep(picture.made);
    around_.look.signals = picture.signals;
}

void MatchView::drawWorld(const Camera& camera, size_t player, const std::vector<Posed>& arrows, const gpu::Rect& rect, const Look& look, float pixel, Scene::FrameRows shared, gpu::Draw& skids) {
    gpu::Device& device = gpu::Get();
    device.SetViewport(rect);
    device.Clear(1, backgroundIn(look.drawing, around_.background, look.hdLighting), 1, 0, rect);
    around_.look.hdLighting = look.hdLighting;
    around_.look.samples = look.samples, around_.look.drawing = look.drawing, around_.look.pixel = pixel;
    around_.look.watched = player < picture_->cameras.size() ? picture_->cameras[player].watched : 0;
    around_.look.surroundings = surroundingsIn(look.drawing, ownSurroundings_, look.hdLighting, picture_);
    const Scene::Others others = effects_.of({*picture_, player, camera, static_cast<float>(rect.w) / static_cast<float>(rect.h), around_.look, things_.all(), &skids});
    scene_.draw(things_.all(), arrows, camera, around_.look, rect.w, rect.h, others, shared);
}

Shown demonstrationPart(float left) {
    constexpr float kLeast = 1 / 128.0f;  // 0x10ebd0
    if (left >= 0.5f) return {};
    if (left >= 0.2f) return {1, std::max(1 - (0.5f - left) * 3.33f, kLeast)};
    return {std::max(1 - (0.25f - left) * 5, kLeast), kLeast};
}

float widened(float focal, int percent) {
    if (percent == 100) return focal;  // to the last bit
    return 0.5f / std::tan(std::atan(0.5f / focal) * static_cast<float>(percent) / 100);
}

std::vector<MatchView::View> MatchView::views(const gpu::Rect& screen, const Look& look) const {
    std::vector<View> out;
    const auto add = [&](const gpu::Rect& rect, const world::SeenCamera& camera, size_t player) -> View& {
        View& view = out.emplace_back(View{rect, cameraOf(camera, static_cast<uint8_t>(player)), player, {}});
        view.camera.farthest = around_.farthest;
        view.camera.focal = widened(view.camera.focal, look.viewAngle);
        return view;
    };
    // The winner's scene has one picture, from what was the last player's camera (0x73e60). No displays; the signs over it are the shell's
    if (picture_->end) {
        add(screen, picture_->end->camera, picture_->cameras.empty() ? 0 : picture_->cameras.size() - 1);
        return out;
    }
    if (setup_.demo || picture_->opening.touring) {  // one picture, whoever sits here (0x198af0 leaves only the first camera)
        if (picture_->cameras.empty()) return out;
        const Shown shown = setup_.demo ? demonstrationPart(look.left) : Shown{};
        const auto part = [](int whole, float share) { return std::max(1, static_cast<int>(std::lround(static_cast<float>(whole) * share))); };
        gpu::Rect rect{0, 0, part(screen.w, shown.wide), part(screen.h, shown.high)};
        rect.x = screen.x + (screen.w - rect.w) / 2, rect.y = screen.y + (screen.h - rect.h) / 2;
        // As much is seen from left to right as before: `focal` counts by the height
        const size_t player = seats_.empty() ? 0 : picture_->touringCamera(seats_.front().player);
        add(rect, picture_->cameras[player], player).camera.focal *= static_cast<float>(rect.w * screen.h) / static_cast<float>(rect.h * screen.w);
        return out;
    }
    const bool beside = besideEachOther(seats_.size(), setup_.rules, look.beside, static_cast<float>(screen.w), static_cast<float>(screen.h));
    for (size_t seat = 0; seat < seats_.size(); seat++) {
        const size_t player = seats_[seat].player;
        if (player >= picture_->cameras.size()) continue;
        const Share part = shareOf(seat, seats_, beside);
        const auto of = [](int whole, float share) { return static_cast<int>(std::lround(static_cast<float>(whole) * share)); };
        View& view = add({screen.x + of(screen.w, part.left), screen.y + of(screen.h, part.top), of(screen.w, part.width), of(screen.h, part.height)}, picture_->cameras[player], player);
        // The original's halves are 0.6 of its zoom (0x10ed00) over a picture twice as wide for its height; `focal` counts by the height
        if (seats_.size() == 2 && !beside) view.camera.focal *= 0.6f * 2;
        // HD 0x1c9280: 1.25, by the width where the view is narrower than 4:3. Never nearer than with one view
        if (beside) view.camera.focal *= std::min(1.25f * 0.75f * static_cast<float>(view.rect.w) / static_cast<float>(view.rect.h), 1.0f);
        view.seat = seat;
        Display::Look& display = view.display;
        display.views = seats_.size(), display.beside = beside, display.halts = look.halts;
        display.left = part.left > 0, display.top = part.top > 0;
        display.radar = seat >= look.radar.size() || look.radar[seat];
        display.bigger = look.scoreSize, display.aspect = look.scoreAspect;
        if (display.views == 1) display.touchArea = look.touchArea;
    }
    return out;
}

void MatchView::sizeWorld(int width, int height) {
    if (width == world_.width && height == world_.height) return;
    gpu::Device& device = gpu::Get();
    if (world_.colour) device.DestroyTexture(world_.colour), device.DestroyTexture(world_.depth);
    world_ = {0, 0, width, height};
    if (!width) return;
    gpu::TextureInfo info;
    info.width = width, info.height = height;
    info.target = info.scene = true;
    world_.colour = device.CreateTexture(info, nullptr, "world");
    info.format = gpu::Format::Depth, info.discardDepth = true;
    world_.depth = device.CreateTexture(info, nullptr, "world's depth");
}

MatchView::~MatchView() { sizeWorld(0, 0); }

void MatchView::draw(const gpu::Rect& screen, const Look& look, std::span<HudBounds> hud) {
    if (!picture_) return;
    gpu::Device& device = gpu::Get();
    const bool displays = look.displays && !picture_->end && !setup_.demo;
    if (setup_.demo && !picture_->end && demonstrationPart(look.left).high < 1) around_.background = 0;
    const std::vector<View> all = views(screen, look);
    std::vector<std::optional<uint32_t>> shared;
    if (all.size() > 1) shared.resize(things_.all().size());
    gpu::Draw skids;
    const bool scaled = look.worldScale != 1 && look.colour;
    const auto world = [&](const View& view, const gpu::Rect& rect) {
        drawWorld(view.camera, view.player, displays ? display_.arrows(*picture_, setup_, view.player, view.camera, view.display, rect.w, rect.h) : std::vector<Posed>{}, rect, look, static_cast<float>(screen.h) / 480 * (scaled ? look.worldScale : 1), shared, skids);
    };
    if (scaled) {
        const auto of = [&](int pixels) { return std::max(1, static_cast<int>(std::lround(static_cast<float>(pixels) * look.worldScale))); };
        sizeWorld(of(screen.w), of(screen.h));
        device.SetTarget(world_.colour, world_.depth);
        device.SetViewport({0, 0, world_.width, world_.height});
        device.Clear(7, 0xff000000, 1, 0);
        for (const View& view : all) {
            const int left = of(view.rect.x - screen.x), top = of(view.rect.y - screen.y);
            world(view, {std::min(left, world_.width - 1) * (view.rect.x > screen.x), std::min(top, world_.height - 1) * (view.rect.y > screen.y), of(view.rect.w), of(view.rect.h)});
        }
        device.SetTarget(look.colour, look.depth);
        device.Clear(7, 0xff000000, 1, 0);
        device.SetViewport(screen);
        Flat::Style whole;
        whole.solid = true;
        const auto w = static_cast<float>(screen.w), h = static_cast<float>(screen.h);
        flat_.draw({world_.colour, static_cast<float>(world_.width), static_cast<float>(world_.height)}, {0, 0, w, h}, whole, screen.w, screen.h);
    } else sizeWorld(0, 0);
    for (const View& view : all) {
        if (scaled) device.SetViewport(view.rect);
        else world(view, view.rect);
        if (displays) {
            const auto bounds = display_.draw(*picture_, setup_, view.player, view.camera, view.display, view.rect.w, view.rect.h);
            if (view.seat < hud.size()) hud[view.seat] = bounds;
        }
    }
    if (!displays || picture_->opening.touring) return;
    std::optional<size_t> empty;
    for (size_t place = 0; seats_.size() == 3 && place < 4 && !empty; place++)
        if (std::none_of(seats_.begin(), seats_.end(), [&](const match::Seat& s) { return static_cast<size_t>(s.pad) == place; })) empty = place;
    device.SetViewport(screen);
    display_.drawBetween(*picture_, setup_, seats_.size(), empty, screen.w, screen.h);
}

}  // namespace rerun::view

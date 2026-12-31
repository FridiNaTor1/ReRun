#include "view/television.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <future>
#include <vector>

#include "art/drawing.h"
#include "view/scene.h"

namespace rerun::view {
namespace {

constexpr uint32_t kRoomVertex[] = {
#include "room.vert.inc"
};
constexpr uint32_t kRoomFragment[] = {
#include "room.frag.inc"
};
constexpr uint32_t kFlatVertex[] = {
#include "flat.vert.inc"
};
constexpr uint32_t kGlassFragment[] = {
#include "glass.frag.inc"
};

constexpr std::pair<std::string_view, std::string_view> kDrawings[] = {
#include "room.inc"
};

constexpr float kHigh = 1080;
// The set, in its own points from its middle. The HD version's glass has its corners at 688 and 687 beside the middle, 510 above and 511 below, and bulges by 16 and 12
// (tvoverlay, 1920 x 1080). Ours is as high and exactly 4:3, so that the whole picture fits
constexpr float kGlassWide = 1360, kGlassHigh = 1020, kBulgeX = 15, kBulgeY = 12;
constexpr float kFrame = 722;                          // from the middle to the outside of the frame
constexpr float kHalf = kHigh * 8 / 9;                 // the wood beside it ends here, 16:9
constexpr float kFillsScreen = 1.01f;                  // 0x344874: the set is drawn that much larger than the screen
constexpr float kInRoom = 0.87f;                       // its size once there is a room around it, and the shape of the screen from which on it has that
constexpr float kRoomFrom = 1.95f;                      // up to there only the wood gets wider
constexpr float kWood = 400;                           // that much there is of it
constexpr float kNarrowest = 1.36f;                    // less than that and the frame would have no room beside a picture of full height
constexpr int kSettle = 20;                          // pictures

struct Params {
    std::array<float, 4> colour, film, lamp, glow;
};

}  // namespace

bool TelevisionPlan::operator==(const TelevisionPlan& o) const {
    return kind == o.kind && point == o.point && size == o.size && x == o.x && y == o.y && panel == o.panel;
}

Box TelevisionPlan::alone(int width, int height) {
    const auto w = static_cast<float>(width), h = static_cast<float>(height);
    const float wide = std::round(std::min(w, h * 4 / 3)), high = std::round(std::min(h, w * 3 / 4));
    return {std::floor((w - wide) / 2), std::floor((h - high) / 2), wide, high};
}

TelevisionPlan TelevisionPlan::of(int width, int height) {
    TelevisionPlan out;
    const auto w = static_cast<float>(width), h = static_cast<float>(height);
    const float shape = w / h;
    out.point = h / kHigh;
    if (shape < kNarrowest) {  // 4:3 and narrower: the picture alone, as large as it can be
        out.picture = alone(width, height);
        return out;
    }
    const bool room = shape > kRoomFrom;
    out.kind = room ? Kind::Room : Kind::Set;
    out.size = room ? kInRoom : kFillsScreen;
    out.x = w / 2 / out.point;
    out.y = kHigh / 2 - (room ? 13.0f : 0.0f);  // its feet need more than the top
    out.panel = (room ? kHalf : out.x / out.size) - kFrame;
    const float unit = out.point * out.size;
    out.picture = {out.x * out.point - kGlassWide / 2 * unit, out.y * out.point - kGlassHigh / 2 * unit, kGlassWide * unit, kGlassHigh * unit};
    return out;
}

Television::Television() {
    gpu::Device& device = gpu::Get();
    gpu::ProgramInfo program;
    program.name = "room";
    program.vertex = kRoomVertex, program.vertexBytes = sizeof kRoomVertex;
    program.fragment = kRoomFragment, program.fragmentBytes = sizeof kRoomFragment;
    program.inputs = {gpu::Missing::Zero, gpu::Missing::Zero};
    room_ = device.CreateProgram(program);
    program.name = "glass";
    program.vertex = kFlatVertex, program.vertexBytes = sizeof kFlatVertex;
    program.fragment = kGlassFragment, program.fragmentBytes = sizeof kGlassFragment;
    tube_ = device.CreateProgram(program);
    layout_ = device.Layout(Flat::cornerLayout());
    gpu::TextureInfo info;
    info.target = true;
    for (int i = 0; i < kLights; i++) {
        info.width = 128 >> i, info.height = 96 >> i;
        lights_[static_cast<size_t>(i)] = device.CreateTexture(info, nullptr, "film's light");
    }
}

Television::~Television() {
    for (const auto& [name, kept] : pieces_) gpu::Get().DestroyTexture(kept.picture.texture);
    sizeFilm(0, 0);
    for (const gpu::Handle light : lights_) gpu::Get().DestroyTexture(light);
}

void Television::sizeFilm(int width, int height) {
    if (width == filmWidth_ && height == filmHeight_) return;
    gpu::Device& device = gpu::Get();
    if (film_) device.DestroyTexture(film_), device.DestroyTexture(filmDepth_);
    film_ = filmDepth_ = 0, filmWidth_ = width, filmHeight_ = height;
    if (!width) return;
    gpu::TextureInfo info;
    info.width = width, info.height = height;
    info.target = info.scene = true;
    film_ = device.CreateTexture(info, nullptr, "film");
    info.format = gpu::Format::Depth, info.discardDepth = true;
    filmDepth_ = device.CreateTexture(info, nullptr, "film's depth");
}

void Television::lightOf() {
    gpu::Handle from = film_;
    for (const gpu::Handle to : lights_) gpu::Get().Copy(from, to), from = to;
}

void Television::make(const TelevisionPlan& plan) {
    wanted_.clear();
    asks_ = true;
    around(plan), front(plan);
    asks_ = false;
    struct Made {
        float width, height, left, top;
        Image image;
    };
    std::vector<std::future<Made>> made;
    for (const auto& one : wanted_)
        made.push_back(std::async(std::launch::async, [name = std::string_view(one.first), scale = one.second] {
            const auto found = std::find_if(std::begin(kDrawings), std::end(kDrawings), [&](const auto& d) { return d.first == name; });
            const art::Drawing drawing = art::readDrawing(found->second);
            const auto pixels = [&](float size) { return static_cast<uint32_t>(std::max(1L, std::lround(size * scale))); };
            return Made{drawing.width, drawing.height, drawing.left, drawing.top, art::render(drawing, pixels(drawing.width), pixels(drawing.height))};
        }));
    for (size_t i = 0; i < made.size(); i++) {
        const Made one = made[i].get();
        Kept& kept = pieces_[wanted_[i].first];
        if (kept.picture.texture) gpu::Get().DestroyTexture(kept.picture.texture);
        kept = {{uploadPicture(one.image, wanted_[i].first), one.width, one.height}, wanted_[i].second, one.left, one.top};
    }
}

// The drawing's 0, 0 comes to x, y, pixels of the screen. `part`: of the drawing, in its points from its corner; it repeats what goes past it
void Television::put(std::string_view name, float x, float y, float scale, const Light& light, bool mirrored, const Box* part) {
    if (asks_) {
        const auto found = pieces_.find(std::string(name));
        const bool is = found != pieces_.end() && (found->second.scale == scale || settled_ < kSettle);
        if (!is && std::none_of(wanted_.begin(), wanted_.end(), [&](const auto& w) { return w.first == name; })) wanted_.emplace_back(name, scale);
        return;
    }
    const Kept& kept = pieces_.at(std::string(name));
    const Picture& picture = kept.picture;
    const Box all = part ? *part : Box{0, 0, picture.width, picture.height};
    const float wide = all.width * scale, high = all.height * scale;
    // On whole pixels, so that each of the drawing is one of the screen
    const float left = std::round(mirrored ? x - (kept.left + all.x) * scale - wide : x + (kept.left + all.x) * scale), top = std::round(y + (kept.top + all.y) * scale);
    const float right = left + std::round(wide), bottom = top + std::round(high);
    if (right <= 0 || left >= static_cast<float>(width_)) return;
    float u0 = all.x / picture.width, u1 = (all.x + all.width) / picture.width;
    const float v0 = all.y / picture.height, v1 = (all.y + all.height) / picture.height;
    if (mirrored) std::swap(u0, u1);
    const Flat::Corner a{left, top, u0, v0}, b{right, top, u1, v0}, c{right, bottom, u1, v1}, d{left, bottom, u0, v1};
    const Flat::Corner corners[] = {a, b, c, a, c, d};
    gpu::Device& device = gpu::Get();
    gpu::Draw draw;
    std::memcpy(device.Vertices(sizeof corners, sizeof(Flat::Corner), draw.vertexOffset[0]), corners, sizeof corners);
    const float point = static_cast<float>(height_) / kHigh;
    const std::array<float, 4> target{2.0f / static_cast<float>(width_), -2.0f / static_cast<float>(height_), -1, 1};
    // Evening: what no light falls on is a little blue
    const Params params{{light.ambient * 0.94f, light.ambient * 0.98f, light.ambient * 1.06f, light.film},
                        {glass_.x, glass_.y, 1 / glass_.width, 1 / glass_.height},
                        {lampX_, lampY_, 1 / (330 * point), light.lamp},
                        {1.0f, 0.80f, 0.48f, 1 / (640 * point)}};
    draw.program = room_, draw.layout = layout_, draw.vertices[0] = gpu::kStream, draw.count = std::size(corners);
    draw.uniform[0] = device.Uniform(&target, sizeof target), draw.uniform[2] = device.Uniform(&params, sizeof params);
    draw.texture[0] = picture.texture, draw.texture[1] = lights_.back();
    gpu::Sampler sampler;
    draw.sampler[0] = sampler.Key();
    if (!part) sampler.u = sampler.v = gpu::Address::Clamp, draw.sampler[0] = sampler.Key();
    sampler.u = sampler.v = gpu::Address::Clamp;
    draw.sampler[1] = sampler.Key();
    draw.state.blend = 1, draw.state.source = gpu::Factor::SrcAlpha, draw.state.destination = gpu::Factor::InvSrcAlpha;
    draw.state.depthTest = draw.state.depthWrite = 0, draw.state.cull = gpu::Cull::None;
    device.Add(draw);
}

void Television::room(const TelevisionPlan& plan) {
    const float p = plan.point, half = plan.x;
    constexpr Light kWall{0.40f, 0.62f, 0.32f}, kFar{0.47f, 0.60f, 0.26f}, kNear{0.52f, 0.56f, 0.26f}, kLamp{0.96f, 0.12f, 0};
    const auto at = [&](std::string_view name, float x, float y, const Light& light, float size = 1) { put(name, (half + x) * p, y * p, p * size, light); };
    // What stands next to the set keeps to the middle of the wall that is seen there; what is farther out is only on wide screens
    constexpr float kCase = 865;
    const float beside = std::clamp((kCase + half) / 2, 1015.0f, 1090.0f);
    lampX_ = (half - beside) * p, lampY_ = 330 * p;
    // Both begin in the middle and go on to the sides, as far as there is something to see
    const Box paper{-half, 0, 2 * half, 910};
    put("wall", half * p, 0, p, kWall, false, &paper);
    const Box floor{-half, 0, 2 * half, 180};
    put("skirting", half * p, 900 * p, p, kFar, false, &floor);
    at("lamplight", -beside, 190, {1, 0.2f, 0});
    at("window", -1600, 62, kFar);
    at("picture1", beside, 226, kFar, 0.84f);
    at("clock", 1452, 262, kFar);
    at("picture2", 1762, 300, kFar);
    at("rug", 0, 985, kFar);
    at("sideboard", 1606, 562, kNear);
    at("armchair", -1602, 494, kNear);
    at("cactus", beside, 592, kNear);
    at("lamp", -beside, 190, kLamp);
}

void Television::set(const TelevisionPlan& plan) {
    const float unit = plan.point * plan.size;
    const auto x = [&](float points) { return plan.x * plan.point + points * unit; };
    const auto y = [&](float points) { return plan.y * plan.point + (points - kHigh / 2) * unit; };
    constexpr Light kSet{0.86f, 0.24f, 0};
    if (plan.kind == TelevisionPlan::Kind::Room) {
        put("aerial", x(-60), y(-134), unit, {0.8f, 0.3f, 0.1f});
        put("tv-case", x(-kHalf), y(0), unit, {0.80f, 0.24f, 0.12f});
    }
    // As much of the wood as there is place for, from the frame on outwards; what lies on it gets smaller with it
    const Box wood{kWood - plan.panel - 1, 0, plan.panel + 1, kHigh};
    put("tv-wood", x(-kFrame - kWood), y(0), unit, kSet, false, &wood);
    put("tv-wood", x(kFrame + kWood), y(0), unit, kSet, true, &wood);
    const float part = std::min(1.0f, plan.panel / (kHalf - kFrame)), middle = kFrame + plan.panel / 2;
    if (plan.panel > 60) {
        for (const float side : {-1.0f, 1.0f}) put("tv-speaker", x(side * middle - 113 * part), y(1066 - 536 * part), unit * part, kSet);
        put("tv-knob1", x(middle - 104 * part), y(30), unit * part, kSet);
        put("tv-knob2", x(middle - 104 * part), y(30 + 228 * part), unit * part, kSet);
    }
}

void Television::glass(const TelevisionPlan& plan) {
    constexpr int kAcross = 24, kDown = 18;
    std::vector<Flat::Corner> corners;
    const float unit = plan.point * plan.size;
    const auto corner = [&](int across, int down) {
        const float u = static_cast<float>(across) / kAcross, v = static_cast<float>(down) / kDown;
        const float outX = (2 * u - 1) * 4 * v * (1 - v) * kBulgeX * unit, outY = (2 * v - 1) * 4 * u * (1 - u) * kBulgeY * unit;
        return Flat::Corner{glass_.x + u * glass_.width + outX, glass_.y + v * glass_.height + outY, u, v};
    };
    for (int down = 0; down < kDown; down++)
        for (int across = 0; across < kAcross; across++) {
            const Flat::Corner a = corner(across, down), b = corner(across + 1, down), c = corner(across + 1, down + 1), d = corner(across, down + 1);
            corners.insert(corners.end(), {a, b, c, a, c, d});
        }
    gpu::Device& device = gpu::Get();
    gpu::Draw draw;
    std::memcpy(device.Vertices(corners.size() * sizeof(Flat::Corner), sizeof(Flat::Corner), draw.vertexOffset[0]), corners.data(), corners.size() * sizeof(Flat::Corner));
    const std::array<float, 4> target{2.0f / static_cast<float>(width_), -2.0f / static_cast<float>(height_), -1, 1};
    draw.program = tube_, draw.layout = layout_, draw.vertices[0] = gpu::kStream, draw.count = static_cast<uint32_t>(corners.size());
    draw.uniform[0] = device.Uniform(&target, sizeof target);
    draw.texture[0] = film_;
    gpu::Sampler sampler;
    sampler.u = sampler.v = gpu::Address::Clamp;
    draw.sampler[0] = sampler.Key();
    draw.state.depthTest = draw.state.depthWrite = 0, draw.state.cull = gpu::Cull::None;
    device.Add(draw);
}

void Television::around(const TelevisionPlan& plan) {
    if (plan.kind == TelevisionPlan::Kind::Room) room(plan);
    set(plan);
}

void Television::front(const TelevisionPlan& plan) {
    const float unit = plan.point * plan.size, x = plan.x * plan.point - kHalf * unit, y = plan.y * plan.point - kHigh / 2 * unit;
    put("tv-glass", x, y, unit, {1, 0, 0});
    put("tv-frame", x, y, unit, {0.90f, 0.42f, 0});
}

void Television::size(int width, int height) {
    if (width != width_ || height != height_) width_ = width, height_ = height, settled_ = 0;
    else settled_ = std::min(settled_ + 1, kSettle + 1);
}

void Television::prepare(int width, int height) {
    const TelevisionPlan plan = TelevisionPlan::of(width, height);
    if (plan.kind == TelevisionPlan::Kind::Bare) return;
    size(width, height);
    settled_ = kSettle;
    make(plan);
}

void Television::rest() {
    sizeFilm(0, 0);
}

void Television::draw(gpu::Handle colour, gpu::Handle depth, const gpu::Rect& screen, bool alone, const std::function<void(const gpu::Rect&)>& draw) {
    gpu::Device& device = gpu::Get();
    TelevisionPlan plan = TelevisionPlan::of(screen.w, screen.h);
    if (alone) plan = {.picture = TelevisionPlan::alone(screen.w, screen.h)};
    const auto black = [&] {
        device.SetTarget(colour, depth);
        device.Clear(7, 0xff000000, 1, 0);
    };
    glass_ = plan.picture;
    if (plan.kind == TelevisionPlan::Kind::Bare) {
        black();
        const auto whole = [](float v) { return static_cast<int>(std::lround(v)); };
        return draw({screen.x + whole(glass_.x), screen.y + whole(glass_.y), whole(glass_.width), whole(glass_.height)});
    }
    size(screen.w, screen.h);
    sizeFilm(static_cast<int>(std::lround(glass_.width)), static_cast<int>(std::lround(glass_.height)));
    device.SetTarget(film_, filmDepth_);
    device.SetViewport({0, 0, filmWidth_, filmHeight_});
    device.Clear(7, 0xff000000, 1, 0);
    draw({0, 0, filmWidth_, filmHeight_});
    lightOf();
    black();
    device.SetViewport(screen);
    if (settled_ <= kSettle) make(plan);
    around(plan);
    glass(plan);
    front(plan);
}

}  // namespace rerun::view

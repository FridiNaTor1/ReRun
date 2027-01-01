#include "view/inside.h"

#include <algorithm>
#include <map>

#include "view/scene.h"

namespace rerun::view {
namespace {

constexpr uint32_t kTogether = 6;  // triangles in one box
constexpr float kBentReach = 3;    // what is bent may reach so much farther from its middle

// Three axes and back, askew so that no ray runs along the edges of something that stands upright
constexpr std::array<Vec3, 6> kWays = [] {
    constexpr Vec3 kAxes[] = {{0.9354f, 0.3148f, 0.1607f}, {-0.3359f, 0.9306f, 0.1457f}, {-0.1037f, -0.1903f, 0.9762f}};
    std::array<Vec3, 6> out{};
    for (size_t i = 0; i < 3; i++)
        for (size_t k = 0; k < 3; k++) out[i * 2][k] = kAxes[i][k], out[i * 2 + 1][k] = -kAxes[i][k];
    return out;
}();
// So many of them have to go out more often than they go in. Not all: a hill has no bottom, and a car's body holes. But more than two, for a bridge
// without an underside is not around an eye below it, nor is its rail
constexpr int kEnough = 3;
constexpr int kSeen = 2;  // of 25 places
// A hill of one sheet, with no sides but the slope, is out of reach of most ways. An eye behind it sees hardly anything but it
constexpr int kBehind = 16;

// The place that comes to `p`, for axes at right angles of any length
Vec3 back(const Transform& place, const Vec3& way) {
    Vec3 out;
    for (size_t k = 0; k < 3; k++) {
        const float size = dot(place.axis[k], place.axis[k]);
        out[k] = size > 0 ? dot(way, place.axis[k]) / size : 0;
    }
    return out;
}

}  // namespace

Inside::Inside(const pita::Mesh& mesh) {
    std::map<uint8_t, std::vector<Triangle>> own;
    for (const pita::Triangle& t : mesh.triangles) {
        const pita::Vertex *a = &mesh.vertices[t.corner[0]], *b = &mesh.vertices[t.corner[1]], *c = &mesh.vertices[t.corner[2]];
        if (a->frame == b->frame && a->frame == c->frame) own[a->frame].push_back({a->position, b->position - a->position, c->position - a->position});
        else loose_.push_back({a->position, b->position, c->position}), looseFrames_.push_back({a->frame, b->frame, c->frame});
    }
    for (auto& [frame, triangles] : own) {
        frames_.resize(std::max<size_t>(frames_.size(), frame + 1u));
        const auto first = static_cast<uint32_t>(triangles_.size());
        triangles_.insert(triangles_.end(), triangles.begin(), triangles.end());
        Frame& out = frames_[frame];
        out.root = sort(first, static_cast<uint32_t>(triangles.size()), 0);
        const Box& box = boxes_[out.root];
        out.middle = (box.low + box.high) * 0.5f, out.radius = length(box.high - box.low) * 0.5f;
    }
}

uint32_t Inside::sort(uint32_t first, uint32_t count, int depth) {
    Box box{{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}, first, count};
    const auto all = std::span(triangles_).subspan(first, count);
    for (const Triangle& t : all)
        for (const Vec3& p : {t.corner, t.corner + t.toSecond, t.corner + t.toThird})
            for (size_t k = 0; k < 3; k++) box.low[k] = std::min(box.low[k], p[k]), box.high[k] = std::max(box.high[k], p[k]);
    const auto at = static_cast<uint32_t>(boxes_.size());
    boxes_.push_back(box);
    if (count <= kTogether) return at;
    // Split where the boxes of both halves are smallest for what is in them: a ground has triangles of all sizes, and halves of equal number lie over each other
    size_t axis = 0;
    uint32_t half = 0;
    float least = 1e30f, border = 0;
    const auto middle = [&axis](const Triangle& t) { return t.corner[axis] + (t.toSecond[axis] + t.toThird[axis]) / 3; };
    for (size_t k = 0; k < 3 && depth < 40; k++) {  // `cross` has room for 64
        const size_t before = std::exchange(axis, k);
        struct Part {
            Vec3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
            uint32_t count = 0;
            void add(const Vec3& a, const Vec3& b) {
                for (size_t i = 0; i < 3; i++) low[i] = std::min(low[i], a[i]), high[i] = std::max(high[i], b[i]);
            }
            float cost() const {
                const Vec3 s = high - low;
                return count ? (s[0] * s[1] + s[1] * s[2] + s[2] * s[0]) * static_cast<float>(count) : 0;
            }
        };
        constexpr size_t kParts = 16;
        std::array<Part, kParts> parts;
        const float size = (box.high[k] - box.low[k]) / kParts;
        if (size <= 0) {
            axis = before;
            continue;
        }
        for (const Triangle& t : all) {
            Part& part = parts[std::min(static_cast<size_t>(std::max(0.f, (middle(t) - box.low[k]) / size)), kParts - 1)];
            part.count++;
            for (const Vec3& p : {t.corner, t.corner + t.toSecond, t.corner + t.toThird}) part.add(p, p);
        }
        std::array<float, kParts> after{};
        Part sum;
        for (size_t i = kParts - 1; i > 0; i--) sum.add(parts[i].low, parts[i].high), sum.count += parts[i].count, after[i] = sum.cost();
        sum = {};
        bool better = false;
        for (size_t i = 0; i + 1 < kParts; i++) {
            sum.add(parts[i].low, parts[i].high), sum.count += parts[i].count;
            if (const float cost = sum.cost() + after[i + 1]; sum.count && sum.count < count && cost < least) least = cost, half = sum.count, border = box.low[k] + size * static_cast<float>(i + 1), better = true;
        }
        if (!better) axis = before;
    }
    if (half) {
        const auto second = std::ranges::partition(all, [&](const Triangle& t) { return middle(t) < border; });
        half = static_cast<uint32_t>(second.begin() - all.begin());
    }
    if (!half || half == count) std::ranges::nth_element(all, all.begin() + (half = count / 2), {}, middle);  // all at one place
    sort(first, half, depth + 1);
    const uint32_t other = sort(first + half, count - half, depth + 1);
    boxes_[at].first = other, boxes_[at].count = 0;
    return at;
}

void Inside::cross(const Ray& ray, const Triangle& t, Crossed& crossed) {
    const Vec3 side = rerun::cross(ray.along, t.toThird);
    const float facing = dot(t.toSecond, side);  // below 0: with the way that the triangle faces
    if (facing == 0) return;
    const Vec3 way = ray.from - t.corner;
    const float u = dot(way, side) / facing;
    if (u < 0 || u >= 1) return;
    const Vec3 other = rerun::cross(way, t.toSecond);
    const float v = dot(ray.along, other) / facing, far = dot(t.toThird, other) / facing;
    if (v < 0 || u + v >= 1 || far <= 0) return;
    crossed.out += facing < 0 ? 1 : -1;
    if (far < crossed.nearest) crossed.nearest = far, crossed.behind = facing < 0;
}

void Inside::cross(const Ray& ray, uint32_t root, Crossed& crossed) const {
    Vec3 over;
    for (size_t k = 0; k < 3; k++) over[k] = 1.0f / (ray.along[k] != 0 ? ray.along[k] : 1e-20f);
    std::array<uint32_t, 64> next;
    size_t waiting = 0;
    next[waiting++] = root;
    while (waiting) {
        const uint32_t at = next[--waiting];
        const Box& box = boxes_[at];
        float from = 0, to = 1e9f;
        for (size_t k = 0; k < 3; k++) {
            const float a = (box.low[k] - ray.from[k]) * over[k], b = (box.high[k] - ray.from[k]) * over[k];
            from = std::max(from, std::min(a, b)), to = std::min(to, std::max(a, b));
        }
        if (from > to * 1.00001f) continue;
        if (!box.count) next[waiting++] = at + 1, next[waiting++] = box.first;
        for (uint32_t i = 0; i < box.count; i++) cross(ray, triangles_[box.first + i], crossed);
    }
}

Inside::Sides Inside::sides(const Posed& thing, const Camera& camera, float aspect) const {
    const float high = camera.nearest / camera.upwards(), wide = high * aspect;
    const Vec3 &right = camera.place.axis[0], &up = camera.place.axis[1];
    const Vec3 middle = camera.place.position + camera.place.axis[2] * camera.nearest;
    const float reach = std::sqrt(wide * wide + high * high);
    const auto bendOf = [&](size_t frame) -> const Bend* {
        for (const Bent& b : thing.bends)
            if (b.frame == frame) return &b.now;
        return nullptr;
    };
    const auto placeOf = [&](size_t frame) -> const Transform& { return thing.frames[std::min(frame, thing.frames.size() - 1)]; };
    bool near = false;
    for (size_t i = 0; i < frames_.size() && !near; i++) {
        if (frames_[i].radius < 0) continue;
        const Transform& place = placeOf(i);
        const Bend* bend = thing.bends.empty() ? nullptr : bendOf(i);
        const Vec3 way = (bend ? bentPlace(*bend, frames_[i].middle) : place(frames_[i].middle)) - middle;
        const float far = frames_[i].radius * length(place.axis[0]) * (bend ? kBentReach : 1) + reach;
        near = dot(way, way) < far * far;
    }
    if (!near) return {};

    // What does not stand still in its frame is put into the world
    std::vector<Triangle> placed;
    const auto put = [&](const std::array<Vec3, 3>& p) { placed.push_back({p[0], p[1] - p[0], p[2] - p[0]}); };
    const auto at = [&](size_t frame, const Vec3& p) {
        const Bend* bend = thing.bends.empty() ? nullptr : bendOf(frame);
        return bend ? bentPlace(*bend, p) : placeOf(frame)(p);
    };
    for (size_t i = 0; i < loose_.size(); i++) {
        std::array<Vec3, 3> p;
        for (size_t k = 0; k < 3; k++) p[k] = at(looseFrames_[i][k], loose_[i][k]);
        put(p);
    }
    std::vector<size_t> still;
    for (size_t i = 0; i < frames_.size(); i++) {
        if (frames_[i].radius < 0) continue;
        const Bend* bend = thing.bends.empty() ? nullptr : bendOf(i);
        if (!bend) {
            still.push_back(i);
            continue;
        }
        const auto add = [&](const auto& self, uint32_t root) -> void {
            const Box& box = boxes_[root];
            if (!box.count) return self(self, root + 1), self(self, box.first);
            for (uint32_t k = 0; k < box.count; k++) {
                const Triangle& t = triangles_[box.first + k];
                put({bentPlace(*bend, t.corner), bentPlace(*bend, t.corner + t.toSecond), bentPlace(*bend, t.corner + t.toThird)});
            }
        };
        add(add, frames_[i].root);
    }
    const auto meets = [&](const Vec3& from, const Vec3& along) {
        Crossed crossed;
        for (const size_t i : still) cross({back(placeOf(i), from - placeOf(i).position), back(placeOf(i), along)}, frames_[i].root, crossed);
        for (const Triangle& t : placed) cross({from, along}, t, crossed);
        return crossed;
    };
    const auto place = [&](float x, float y) { return middle + right * (wide * x) + up * (high * y); };
    Sides out;
    constexpr float kPlaces[] = {-0.95f, 0, 0.95f, -0.5f, 0.5f};
    const auto look = [&](size_t x, size_t y) {
        const Vec3 from = place(kPlaces[x], kPlaces[y]);
        out.seen += meets(from, from - camera.place.position).behind;
    };
    for (size_t i = 0; i < 9; i++) look(i / 3, i % 3);
    if (!out.seen) return out;  // most often
    for (size_t x = 0; x < 5; x++)
        for (size_t y = 0; y < 5; y++)
            if (x > 2 || y > 2) look(x, y);
    if (out.seen < kSeen) return out;
    for (const Vec3& eye : {middle, place(-1, -1), place(1, -1), place(-1, 1), place(1, 1)}) {
        int ways = 0;
        for (const Vec3& way : kWays) ways += meets(eye, way).out > 0;
        out.ways = std::max(out.ways, ways);
        if (ways >= kEnough) break;
    }
    return out;
}

bool Inside::holds(const Posed& thing, const Camera& camera, float aspect) const {
    return around(sides(thing, camera, aspect));
}

bool Inside::around(const Sides& sides) { return sides.seen >= (sides.ways >= kEnough ? kSeen : kBehind) && sides.ways > 0; }

}  // namespace rerun::view

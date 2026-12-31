#include "view/film.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

#include "io/file.h"
#include "view/match_view.h"

namespace rerun::view {
namespace {

Vec3 mixed(const Vec3& a, const Vec3& b, float part) { return a + (b - a) * part; }

// The largest angle between two of the same axes
float turned(const CutsceneCamera& a, const CutsceneCamera& b) {
    float most = 0;
    for (size_t k = 0; k < 9; k += 3) most = std::max(most, std::acos(std::clamp(a.axes[k] * b.axes[k] + a.axes[k + 1] * b.axes[k + 1] + a.axes[k + 2] * b.axes[k + 2], -1.0f, 1.0f)));
    return most;
}

std::vector<const pita::Pack*> packsOf(const pita::Level& level) {
    std::vector<const pita::Pack*> out;
    for (const pita::Instance& instance : level.instances) out.push_back(instance.pack);
    return out;
}

Vec3 unpacked(const std::array<int16_t, 3>& n) {
    return {static_cast<float>(n[0]) / 32767.0f, static_cast<float>(n[1]) / 32767.0f, static_cast<float>(n[2]) / 32767.0f};
}

}  // namespace

Film::Film(const Disc& disc, std::string_view name)
    : data_(disc.level(name)), level_(ownLevel(data_)), scene_(Cutscene::parse(disc.cutscene(name), packsOf(level_))) {
    const std::vector<Posed> all = pose(level_);
    std::vector<bool> taken(all.size());
    for (size_t i = 0; i < scene_.packs().size(); i++) {
        const pita::Pack* pack = scene_.packs()[i];
        size_t at = 0;
        while (all.at(at).pack != pack || taken[at]) at++;
        taken[at] = true;
        Posed thing = all[at];
        const CutsceneTrack& track = scene_.tracks()[i];
        if (track.kind == CutsceneTrack::Posed) {  // its bones put it into the world
            if (track.vertices.size() != pack->mesh->vertices.size()) throw FormatError("a film's track does not fit its mesh");
            thing.frames.assign(thing.frames.size(), {});
        }
        outlines_.push_back(track.kind == CutsceneTrack::Posed ? outlineAtRest(*pack, *pack->mesh) : std::vector<ShapePoint>{});
        if (!outlines_.back().empty() && outlines_.back().size() != track.outlineVertices.size()) throw FormatError("a film's track does not fit its outline");
        things_.push_back(std::move(thing));
    }
}

bool Film::cutBefore(size_t picture) const {
    if (picture == 0 || picture >= scene_.frameCount()) return true;
    const auto way = [&](size_t to) { return to > 0 && to < scene_.frameCount() ? length(scene_.camera(to).position - scene_.camera(to - 1).position) : 0.0f; };
    const auto turn = [&](size_t to) { return to > 0 && to < scene_.frameCount() ? turned(scene_.camera(to), scene_.camera(to - 1)) : 0.0f; };
    const float far = way(picture), round = turn(picture);
    return far > 5 || (far > 1.25f && far > 2 * std::max(way(picture - 1), way(picture + 1))) ||
           (round > 0.5f && round > 2 * std::max(turn(picture - 1), turn(picture + 1)));
}

// 0x1683f0
void Film::posed(size_t index, const CutsceneShape& shape, Shape& out) const {
    const CutsceneTrack& track = scene_.tracks()[index];
    const auto moved = [&](const Vec3& place, const Vec3& normal, const CutsceneTrack::PosedVertex& v) {
        ShapePoint p{};
        for (size_t b = 0; b < 4 && (b == 0 || v.weight[b] != 0); b++) {
            const BonePose& bone = shape.bones[v.bone[b]];
            const auto& a = bone.axes;
            const Transform t{bone.position, {{{a[0], a[1], a[2]}, {a[3], a[4], a[5]}, {a[6], a[7], a[8]}}}};
            p.position = p.position + t(place) * v.weight[b];
            p.normal = p.normal + t.turn(normal) * v.weight[b];
        }
        p.normal = normalized(p.normal);
        return p;
    };
    const std::vector<pita::Vertex>& mesh = scene_.packs()[index]->mesh->vertices;
    out.mesh.resize(mesh.size());
    for (size_t i = 0; i < mesh.size(); i++) out.mesh[i] = moved(mesh[i].position, unpacked(mesh[i].normal), track.vertices[i]);
    const std::vector<ShapePoint>& outline = outlines_[index];
    out.outline.resize(outline.size());
    for (size_t i = 0; i < outline.size(); i++) out.outline[i] = moved(outline[i].position, outline[i].normal, track.vertices.at(track.outlineVertices[i]));
}

const Film::Shown& Film::shown(size_t number) {
    Shown* oldest = kept_.data();
    for (Shown& s : kept_) {
        if (s.number == number) return s;
        const auto away = [&](const Shown& other) { return other.number > number ? other.number - number : number - other.number; };
        if (away(s) > away(*oldest)) oldest = &s;
    }
    work(number, *oldest);
    return *oldest;
}

void Film::work(size_t number, Shown& out) const {
    const CutsceneFrame frame = scene_.frame(number);
    out.number = number;
    out.shapes.assign(frame.shapes.size(), {});
    std::map<const pita::Mesh*, Shape> given;  // the shapes that this picture brings. The original writes them into the mesh
    for (size_t i = 0; i < frame.shapes.size(); i++) {
        const CutsceneShape& shape = frame.shapes[i];
        const CutsceneTrack& track = scene_.tracks()[i];
        out.shapes[i].visible = shape.visible;
        if (!shape.visible) continue;
        if (track.kind == CutsceneTrack::Posed) posed(i, shape, out.shapes[i]);
        if (shape.vertices.empty()) continue;
        Shape& own = given[scene_.packs().at(shape.sameAs)->mesh];
        own = {};  // the last one counts
        for (const pita::Vertex& v : shape.vertices) own.mesh.push_back({v.position, unpacked(v.normal)}), own.uv.push_back(textureAt(v));
        for (size_t k = 0; k < track.outlineVertices.size(); k++) own.outline.push_back({shape.vertices.at(track.outlineVertices[k]).position, unpacked(shape.outlineNormals[k])});
    }
    // Everything that has the same mesh is drawn with it. In the disc's films all morphed ones get their shape in the same picture
    for (size_t i = 0; i < frame.shapes.size(); i++) {
        if (!out.shapes[i].visible || scene_.tracks()[i].kind == CutsceneTrack::Posed) continue;
        if (const auto own = given.find(scene_.packs()[i]->mesh); own != given.end()) out.shapes[i] = own->second, out.shapes[i].visible = true;
    }
    for (Shape& s : out.shapes) {
        for (const ShapePoint& p : s.mesh) s.middle = s.middle + p.position;
        if (!s.mesh.empty()) s.middle = s.middle * (1.0f / static_cast<float>(s.mesh.size()));
    }
}

// The places in the picture go on too, as far as that can be told: where the picture repeats, a step back by a whole one is none, and what still is
// more than a quarter is a leap (the noise that comes, a fade that begins). Ours: the original shows no moment between two pictures
void Film::slide(size_t track, std::vector<std::array<float, 2>>& uv, const std::vector<std::array<float, 2>>& later, float part) const {
    constexpr float kLeap = 0.25f;
    if (uv.empty() || uv.size() != later.size()) return;
    const pita::Pack& pack = *scene_.packs()[track];
    for (size_t k = 0; k < 2; k++) {
        bool repeats = true;
        for (const pita::MeshPart& p : pack.mesh->parts)
            for (const uint32_t texture : p.textures) {
                const pita::TextureLook look = pita::textureLook(pack.objects.at(texture));
                repeats &= look.isRamp() || (k ? look.addressV() : look.addressU()) == 0;
            }
        const float whole = repeats ? std::round(later[0][k] - uv[0][k]) : 0.0f;
        float most = 0;
        for (size_t i = 0; i < uv.size(); i++) most = std::max(most, std::abs(later[i][k] - whole - uv[i][k]));
        if (most > kLeap) continue;
        for (size_t i = 0; i < uv.size(); i++) uv[i][k] += (later[i][k] - whole - uv[i][k]) * part;
    }
}

bool Film::leaps(size_t track, size_t number) {
    const auto way = [&](size_t to) {
        if (to == 0 || to >= pictures() || cutBefore(to)) return 0.0f;
        const Shape &a = shown(to - 1).shapes[track], &b = shown(to).shapes[track];
        return a.visible && b.visible ? length(b.middle - a.middle) : 0.0f;
    };
    const float far = way(number + 1);
    return far > 0.6f && far > 4 * std::max(way(number), way(number + 2));
}

const Film::Moment& Film::at(double picture) {
    picture = std::clamp(picture, 0.0, static_cast<double>(pictures() - 1));
    if (picture == at_) return moment_;
    at_ = picture;
    const auto first = static_cast<size_t>(picture);
    const size_t second = cutBefore(first + 1) ? first : first + 1;
    const float part = second == first ? 0.0f : static_cast<float>(picture - static_cast<double>(first));

    const CutsceneCamera &a = scene_.camera(first), &b = scene_.camera(second);
    Camera& camera = moment_.camera;
    camera = {};
    camera.place.position = mixed(a.position, b.position, part);
    for (size_t k = 0; k < 3; k++)  // the file's first axis points left, ours right
        camera.place.axis[k] = normalized(mixed({a.axes[3 * k], a.axes[3 * k + 1], a.axes[3 * k + 2]}, {b.axes[3 * k], b.axes[3 * k + 1], b.axes[3 * k + 2]}, part)) * (k == 0 ? -1.0f : 1.0f);
    camera.focal = 0.5f / std::tan((a.fieldOfView + (b.fieldOfView - a.fieldOfView) * part) * 0.5f);
    moment_.light = mixed(a.light, b.light, part);

    moment_.things.clear();
    for (size_t i = 0; i < things_.size(); i++) {
        const Shape& now = shown(first).shapes[i];
        if (!now.visible) continue;
        Shaped& out = moment_.things.emplace_back(Shaped{things_[i], now.mesh, now.outline, now.uv});
        if (part == 0) continue;
        const Shape& next = shown(second).shapes[i];
        if (!next.visible || leaps(i, first)) continue;
        const auto mix = [&](std::vector<ShapePoint>& points, const std::vector<ShapePoint>& later) {
            if (points.size() != later.size()) return;
            for (size_t k = 0; k < points.size(); k++) points[k] = {mixed(points[k].position, later[k].position, part), normalized(mixed(points[k].normal, later[k].normal, part))};
        };
        mix(out.mesh, next.mesh), mix(out.outline, next.outline);
        slide(i, out.uv, next.uv, part);
    }
    return moment_;
}

}  // namespace rerun::view

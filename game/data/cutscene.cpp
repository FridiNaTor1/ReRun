#include "data/cutscene.h"

#include <algorithm>

#include "io/inflate.h"
#include "pita/object_reader.h"

namespace rerun {
namespace {

constexpr uint32_t kFrameBytes = 0x58;

std::vector<uint32_t> readNumbers(ByteReader& in) {
    std::vector<uint32_t> out(in.count(4));
    for (uint32_t& v : out) v = in.u32();
    return out;
}

// Meshes that a cutscene moves carry a number at +1c; the tracks are in its order (0x13200)
uint32_t cutsceneNumber(const pita::Pack& pack) {
    for (const uint32_t i : pack.packObject().references(0x80)) return pack.objects.at(i).word(0x1c);
    return 0;
}

}  // namespace

Cutscene Cutscene::parse(std::vector<uint8_t> file, const std::vector<const pita::Pack*>& packs) {
    Cutscene out;
    out.file_ = std::move(file);
    ByteReader in(out.file_);
    if (in.u32() != 1) throw FormatError("cutscene of another version");
    in.u32();  // not known; differs from scene to scene
    const uint32_t tracks = in.u32(), frames = in.u32(), posed = in.u32(), setupBytes = in.u32();
    if (size_t{frames} * kFrameBytes + setupBytes > in.left()) throw FormatError("cutscene is cut off");

    const size_t setup = in.at() + size_t{frames} * kFrameBytes;
    size_t at = setup + setupBytes;
    for (uint32_t i = 0; i < frames; i++) {
        const uint32_t sectors = in.u32();
        Place place{at, in.u32(), in.u32()};
        if (at + sectors != in.u32() || place.packed > sectors) throw FormatError("cutscene frames are out of order");
        at += sectors;
        out.places_.push_back(place);
        CutsceneCamera camera;
        camera.position = pita::readVec3(in);
        for (float& v : camera.axes) v = in.f32();
        camera.fieldOfView = in.f32();
        camera.nearest = in.f32();
        camera.farthest = in.f32();
        camera.light = pita::readVec3(in);
        out.cameras_.push_back(camera);
    }
    if (at != out.file_.size()) throw FormatError("cutscene has bytes left");

    ByteReader shapes(out.file_, setup);
    for (uint32_t i = 0; i < tracks; i++) {
        CutsceneTrack track;
        const uint32_t kind = shapes.u32();
        if (kind > CutsceneTrack::Posed) throw FormatError("cutscene track of an unknown kind");
        track.kind = static_cast<CutsceneTrack::Kind>(kind);
        if (kind != CutsceneTrack::Still) {
            track.outlineVertices = readNumbers(shapes);
            track.shadowVertices = readNumbers(shapes);
        }
        if (kind == CutsceneTrack::Posed) {
            track.vertices.resize(shapes.count(32));
            for (CutsceneTrack::PosedVertex& v : track.vertices) {
                for (float& w : v.weight) w = shapes.f32();
                for (uint32_t& b : v.bone) b = shapes.u32();
            }
            track.bones = shapes.u32();
            for (const CutsceneTrack::PosedVertex& v : track.vertices)
                for (size_t b = 0; b < 4 && (b == 0 || v.weight[b] != 0); b++)
                    if (v.bone[b] >= track.bones) throw FormatError("cutscene vertex on a bone that is not there");
        }
        out.tracks_.push_back(std::move(track));
    }
    if (shapes.at() > setup + setupBytes) throw FormatError("cutscene tracks are longer than their block");
    const auto found = std::count_if(out.tracks_.begin(), out.tracks_.end(), [](const CutsceneTrack& t) { return t.kind == CutsceneTrack::Posed; });
    if (found != static_cast<std::ptrdiff_t>(posed)) throw FormatError("cutscene has another number of posed tracks");

    for (const pita::Pack* pack : packs)
        if (cutsceneNumber(*pack)) out.packs_.push_back(pack);
    std::stable_sort(out.packs_.begin(), out.packs_.end(), [](const pita::Pack* a, const pita::Pack* b) { return cutsceneNumber(*a) < cutsceneNumber(*b); });
    if (out.packs_.size() != tracks) throw FormatError("cutscene moves " + std::to_string(tracks) + " packs, there are " + std::to_string(out.packs_.size()));
    return out;
}

CutsceneFrame Cutscene::frame(size_t index) const {
    const Place& place = places_.at(index);
    const std::vector<uint8_t> data = inflate(Bytes(file_).subspan(place.at, place.packed), place.size);
    ByteReader in(data);
    CutsceneFrame out;
    out.shapes.resize(tracks_.size());
    for (CutsceneShape& shape : out.shapes) shape.visible = in.u8() != 0;
    for (size_t i = 0; i < tracks_.size(); i++) {
        const CutsceneTrack& track = tracks_[i];
        CutsceneShape& shape = out.shapes[i];
        if (!shape.visible || track.kind == CutsceneTrack::Still) continue;
        if (track.kind == CutsceneTrack::Posed) {
            shape.bones.resize(track.bones);
            for (BonePose& bone : shape.bones) {
                bone.position = pita::readVec3(in);
                for (float& v : bone.axes) v = in.f32();
            }
            continue;
        }
        shape.sameAs = in.u32();
        if (!in.u32()) continue;
        shape.vertices.resize(packs_.at(shape.sameAs)->mesh->vertices.size());
        for (pita::Vertex& v : shape.vertices) v = pita::readVertex(in);
        if (in.u32() != track.outlineVertices.size()) throw FormatError("cutscene frame with another number of normals");
        shape.outlineNormals.resize(track.outlineVertices.size());
        for (auto& normal : shape.outlineNormals)
            for (int16_t& n : normal) n = in.i16();
    }
    if (in.left()) throw FormatError("cutscene frame has bytes left");
    return out;
}

}  // namespace rerun

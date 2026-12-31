#pragma once
// The GameCube's disc of 2001 has the Xbox's content in files of its own: other names here and there, objects in another order, numbers that
// were rounded again, a few things left out. Here its files become the Xbox's by a table that holds only what differs (gamecube_changes.bin, made by
// tools/gamecube_changes.cpp). Batches and levels are the Xbox's to the last bit from then on, and packs have every number of the Xbox's. The
// GameCube's own stay its shapes, pictures and sounds.
#include <functional>
#include <string_view>
#include <vector>

#include "formats/pix.h"
#include "pita/pack.h"

namespace rerun::pita {

// An archive as the Xbox's: its names, and none that it lacks. Packs in it are read by readPack like any other
PixArchive fromGameCube(const PixArchive& disc);

// A pack from such an archive: a mark, its place in the table, and the disc's own file
bool isGameCubePack(Bytes file);
Pack readGameCubePack(Bytes file);

// A pose in eight bytes: whole 64ths of a metre, and x, y and z of the turn as 1024ths, 512ths and 1024ths. Its w is never below 0
FramePose readCubePose(ByteReader& in);

// For the table: a pack's file without the data of its shapes and poses, whose places readRawPack notes. In place of each stands where the single bits went on behind it
struct CutPlace {
    size_t begin = 0, end = 0;
    uint16_t bits = 0;
};
Pack readRawPack(Bytes file, std::vector<CutPlace>& places, bool gameCube);
std::vector<uint8_t> withoutShapes(Bytes file, const std::vector<CutPlace>& places);
Pack readBarePack(Bytes file, const std::function<void(Pack&)>& attach);  // `attach` gives it shapes and poses

// How a pack gets the GameCube's shapes
struct Shapes {
    std::vector<uint8_t> meshes;             // for each of the Xbox's meshes the GameCube's; empty: in order
    std::vector<uint16_t> textures;          // for each of the GameCube's textures the Xbox's, or 0xffff; empty: in order
    static constexpr uint16_t kOwnPicture = 0x8000;  // added to it: the Xbox's picture, which the GameCube's disc has as well
    std::vector<uint8_t> frames;             // for each of the GameCube's frames the Xbox's; empty: in order
    std::vector<std::vector<uint8_t>> corners;  // instead: the Xbox's frame of every corner, for each of the GameCube's meshes
    bool keepPlaces = true;                  // false: corners stay where they are in the whole pack, though their frames lie elsewhere
    // Where another shape stands for one that the GameCube lacks: the box that it has to fill, for a frame
    struct Fit {
        uint8_t frame;
        Vec3 low, high;
    };
    std::vector<Fit> fits;
    // The joints that the animations move, in the Xbox's order, and the poses of those that the GameCube lacks: each sequence, each key, each joint
    std::vector<uint8_t> joints, poses;
    // Where contacts go by the numbers of the mesh's corners: for each of the Xbox's the GameCube's
    std::vector<uint16_t> order;
};
void attachShapes(Pack& pack, const Pack& gameCube, const Shapes& shapes);

// Changes from one list of bytes to another. Three streams: lengths, bytes to add, bytes that are new
struct Changes {
    std::vector<uint8_t> lengths, added, fresh;
};
std::vector<uint8_t> applyChanges(Bytes from, ByteReader& lengths, ByteReader& added, ByteReader& fresh);
void writeNumber(std::vector<uint8_t>& out, uint32_t number);  // seven bits a byte
uint32_t readNumber(ByteReader& in);

}  // namespace rerun::pita

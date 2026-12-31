#pragma once
// Pictures of the game: .dds (DXT1, DXT5 with all their sizes), .tga and .bmp (24 and 32 bit), unpacked to RGBA8.
#include <cstdint>
#include <string_view>
#include <vector>

#include "io/byte_reader.h"

namespace rerun {

struct ImageLevel {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgba;
};

struct Image {
    std::vector<ImageLevel> levels;  // the full size first, then the smaller ones
    bool hasAlpha = false;

    uint32_t width() const { return levels.empty() ? 0 : levels[0].width; }
    uint32_t height() const { return levels.empty() ? 0 : levels[0].height; }
};

// Add up to this many smaller levels, stopping at one by one.
void addLevels(Image& image, int count);
// Gives the see-through rim of a cut-out picture the colour of the solid part beside it: what it was cut from would shine through there
Image withCleanRim(Image image);
// Without the faint frame that some cut-out pictures of the discs have along their edges
Image withoutFaintFrame(Image image);

Image readDds(Bytes file);
Image readGtf(Bytes file);
Image readPsmp(Bytes file);
Image readGkm(Bytes file);  // the GameCube's: tiles of CMPR or RGB5A3
Image readTga(Bytes file);  // raw level only, for shading ramps
Image readBmp(Bytes file);
Image readPng(Bytes file);  // 8 bits a channel with transparency, not interlaced: as our own are
Image readImage(std::string_view name, Bytes file);  // by extension, with generated smaller sizes for TGA

}  // namespace rerun

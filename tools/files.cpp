// Looks into the player's own disc.
//   rerun_files DISC list [ARCHIVE]              the archives, or what is in one: rtd/cf_JG1_arena.pix, smallFiles.dat
//   rerun_files DISC unpack ARCHIVE FOLDER       all its files, each at its own name
//   rerun_files DISC picture LEVEL NAME OUT.png  a texture that this level sees, its own or a shared one
//   rerun_files DISC sound LEVEL NAME OUT.wav
//   rerun_files DISC speech [DRIVER EVENT LINE OUT.wav]
//   rerun_files DISC cutscene NAME               CS_BTI: its length, its things, where the camera goes
//   rerun_files DISC beats NAME                  of a piece of music
// What the packs are made of: func_fields.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include "data/beat_marks.h"
#include "data/cutscene.h"
#include "data/disc.h"
#include "data/speech.h"
#include "formats/pix.h"
#include "formats/small_files.h"
#include "formats/wave.h"
#include "io/file.h"
#include "io/text.h"
#include "platform/png.h"

using namespace rerun;
namespace fs = std::filesystem;

namespace {

void save(const fs::path& to, Bytes data) {
    if (to.has_parent_path()) fs::create_directories(to.parent_path());
    if (!writeFile(to, data.data(), data.size())) throw std::runtime_error(to.string() + " cannot be written");
}

template <typename Archive>
void files(const Archive& archive, const char* folder) {
    size_t bytes = 0;
    for (const auto& file : archive.files()) {
        const bool named = !file.name.empty();  // the last entry of smallFiles.dat is not
        if (folder && named) save(insidePath(folder, file.name), archive.data(file));
        else std::printf("%10u  %s\n", file.size, named ? file.name.c_str() : folder ? "without a name, left out" : "without a name");
        bytes += file.size;
    }
    std::printf("%zu files, %zu bytes\n", archive.files().size(), bytes);
}

void archive(const Disc& disc, const std::string& name, const char* folder) {
    if (lowerText(name).ends_with(".pix")) files(PixArchive::open(disc.path(name)), folder);
    else files(SmallFiles::open(disc.path(name)), folder);
}

void archives(const Disc& disc) {
    std::vector<fs::path> found;
    for (const auto& entry : fs::directory_iterator(disc.path("rtd")))
        if (lowerText(entry.path().extension().string()) == ".pix") found.push_back("rtd" / entry.path().filename());
    std::ranges::sort(found);
    for (const fs::path& path : found) std::printf("%s\n", path.generic_string().c_str());
    std::printf("smallFiles.dat\n");
}

void picture(const Disc& disc, const char* level, const char* name, const char* to) {
    const LevelData data = disc.level(level);
    const std::optional<Image> image = data.texture(name);
    if (!image || image->levels.empty()) throw std::runtime_error(std::string("no texture ") + name);
    const ImageLevel& full = image->levels[0];
    if (!writePng(to, full.rgba.data(), static_cast<int>(full.width), static_cast<int>(full.height), image->hasAlpha)) throw std::runtime_error(std::string(to) + " cannot be written");
    std::printf("%u x %u, %zu sizes%s\n", full.width, full.height, image->levels.size(), image->hasAlpha ? ", with alpha" : "");
}

void hear(const Wave& wave, const char* to) {
    save(to, writeWav(wave));
    std::printf("%.2f s, %u channels, %u Hz\n", static_cast<double>(wave.frames()) / wave.rate, wave.channels, wave.rate);
}

uint32_t number(const char* text) {
    char* end = nullptr;
    const unsigned long value = std::strtoul(text, &end, 0);
    if (end == text || *end || value > 0xffffffffUL) throw std::runtime_error(std::string(text) + " is no number");
    return static_cast<uint32_t>(value);
}

void lines(const Speech& speech) {
    for (uint32_t driver = 0; driver < speech.driverCount(); driver++)
        for (uint32_t event = 0; event < Speech::kEvents; event++) {
            std::printf("driver %u, event %u:", driver, event);
            for (uint32_t line = 0; line < Speech::lineCount(event); line++)
                if (speech.has(Speech::place(driver, event, line))) std::printf(" %u", line);
            std::printf("\n");
        }
}

void line(const Speech& speech, uint32_t driver, uint32_t event, uint32_t which, const char* to) {
    if (driver >= speech.driverCount() || event >= Speech::kEvents || which >= Speech::lineCount(event) || !speech.has(Speech::place(driver, event, which)))
        throw std::runtime_error("no such line");
    hear(speech.line(Speech::place(driver, event, which)), to);
}

void cutscene(const Disc& disc, const std::string& name) {
    LevelData data;
    data.add(PixArchive::open(disc.path("rtd/" + name + ".pix")));
    data.readPacks();
    const pita::Level level = ownLevel(data);
    std::vector<const pita::Pack*> packs;
    for (const pita::Instance& instance : level.instances) packs.push_back(instance.pack);
    const Cutscene scene = Cutscene::parse(disc.read(name + ".cut"), packs);
    std::printf("%zu pictures, %.1f s\n", scene.frameCount(), static_cast<double>(scene.frameCount()) / 30);
    const char* const kinds[] = {"still", "morphed", "posed"};
    for (size_t i = 0; i < scene.tracks().size(); i++) {
        const CutsceneTrack& track = scene.tracks()[i];
        std::printf("%3zu  %-8s %u bones  %s\n", i, kinds[track.kind], track.bones, i < scene.packs().size() && scene.packs()[i] ? scene.packs()[i]->name.c_str() : "");
    }
    for (size_t frame = 0; frame < scene.frameCount(); frame += 30) {
        const CutsceneCamera& camera = scene.camera(frame);
        std::printf("%5.1f s  camera at %.2f %.2f %.2f\n", static_cast<double>(frame) / 30, double(camera.position[0]), double(camera.position[1]), double(camera.position[2]));
    }
}

void beats(const Disc& disc, const std::string& name) {
    const std::vector<uint8_t> file = disc.read("piLaunch/" + name + ".bin");
    const BeatMarks found = readBeatMarks(file);
    std::printf("%g beats a second, %zu marks\n", double(found.beatsPerSecond), found.marks.size());
    for (const BeatMarks::Mark& mark : found.marks) std::printf("%8.3f  %.3f\n", double(mark.time), double(mark.strength));
}

int usage() {
    std::fprintf(stderr, "rerun_files DISC list [ARCHIVE] | unpack ARCHIVE FOLDER | picture LEVEL NAME OUT.png | sound LEVEL NAME OUT.wav |\n"
                         "                 speech [DRIVER EVENT LINE OUT.wav] | cutscene NAME | beats NAME\n");
    return 2;
}

}  // namespace

int main(int count, char** words) {
    if (count < 3) return usage();
    try {
        const Disc disc(words[1]);
        const std::string what = words[2];
        const int more = count - 3;
        char** const rest = words + 3;
        if (what == "list" && more == 0) archives(disc);
        else if (what == "list" && more == 1) archive(disc, rest[0], nullptr);
        else if (what == "unpack" && more == 2) archive(disc, rest[0], rest[1]);
        else if (what == "picture" && more == 3) picture(disc, rest[0], rest[1], rest[2]);
        else if (what == "sound" && more == 3) {
            const std::optional<Wave> wave = disc.level(rest[0]).sound(rest[1]);
            if (!wave) throw std::runtime_error(std::string("no sound ") + rest[1]);
            hear(*wave, rest[2]);
        } else if (what == "speech" && (more == 0 || more == 4)) {
            const Speech speech = Speech::read(disc);
            if (more) line(speech, number(rest[0]), number(rest[1]), number(rest[2]), rest[3]);
            else lines(speech);
        } else if (what == "cutscene" && more == 1) cutscene(disc, rest[0]);
        else if (what == "beats" && more == 1) beats(disc, rest[0]);
        else return usage();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}

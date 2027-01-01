#include "data/disc.h"

#include <algorithm>
#include <utility>

#include "data/menu_lists.h"
#include "data/weapon_signs.h"
#include "io/file.h"
#include "io/text.h"
#include "match_memory.h"
#include "pita/arena_poses.h"
#include "pita/gamecube.h"
#include "pita/original.h"
#include "pita/parts.h"
#include "match/characters.h"

namespace rerun {
namespace {

// Packs that every level may use (the original loads them at its start)
constexpr std::array<std::string_view, 2> kSharedLevels{"rh_piLaunchInGame", "rh_piLaunch"};
constexpr std::array<std::string_view, 2> kLaterLevels{"dw_pil", "rh_cd1e"};
constexpr std::string_view kBossBash = "rh_sp4_arena";

// The later discs shorten two film names in both the level and the track file.
std::string localFilm(std::string_view name, pita::Layout layout) {
    if (layout != pita::Layout::Xbox) {
        if (sameText(name, "cs_opening3")) return "cs_open3";
        if (sameText(name, "cs_dmu_fix0")) return "cs_dmuf";
    }
    return lowerText(name);
}

// A match counts with the length of its music. The GameCube's tracks are the same, but cut elsewhere: these are the Xbox's, in blocks of 64 samples
struct Track {
    std::string_view name;
    uint32_t blocks;
};
constexpr Track kTracks[] = {
    {"babbling5", 159523}, {"bohemianrhapsody", 150694}, {"celdamagethemesong", 76486}, {"countscastle", 152926}, {"deathvalley", 169014},
    {"desertcharacterintro", 20064}, {"interfaceloop", 95183}, {"junglecharacterintro", 19808}, {"lunarcy", 148443}, {"mesamadness", 140983},
    {"monstermash", 157401}, {"shmoevsthevolcano", 149297}, {"shootingstars", 150345}, {"spacecharacterintro", 19840}, {"swampstomp", 157584},
    {"templeofboom", 148691}, {"transylvaniacharacterintro", 20096}, {"wildwoolywest", 150721}};

// By their names on the Xbox. On the GameCube they begin with dw
constexpr std::string_view kRenamedArenas[] = {"cf_DS4_Arena", "cf_JG1_Arena", "cf_JG2_Arena"};

// HD 0x236d14: the sides change over along z, and with them the order of the corners
std::shared_ptr<const pita::Pack> mirrored(const pita::Pack& from) {
    auto pack = std::make_shared<pita::Pack>(from);
    pack->meshes.clear();
    for (const pita::Mesh* mesh : from.meshes)
        for (pita::Object& object : pack->objects) {
            if (object.mesh.get() != mesh) continue;
            auto own = std::make_shared<pita::Mesh>(*mesh);
            for (pita::Vertex& v : own->vertices) v.position[2] = -v.position[2], v.normal[2] = static_cast<int16_t>(-std::max<int>(v.normal[2], -32767));
            for (pita::Triangle& t : own->triangles) std::swap(t.corner[0], t.corner[1]);
            for (pita::MeshOutline& outline : own->outlines) {
                for (Vec3& at : outline.positions) at[2] = -at[2];
                for (auto* list : {&outline.edges, &outline.faces})
                    for (pita::OutlineEdge& one : *list) std::swap(one.index[0], one.index[1]);
            }
            pack->meshes.push_back(own.get());
            object.mesh = std::move(own);
            break;
        }
    pack->mesh = pack->meshes.empty() ? nullptr : pack->meshes.front();
    return pack;
}

std::string memberName(std::string_view name) {
    auto key = lowerText(name);
    std::replace(key.begin(), key.end(), '\\', '/');
    return key;
}

}  // namespace

void LevelData::add(PixArchive archive, std::vector<uint8_t> sounds) {
    banks_.push_back(std::move(sounds));
    archives_.push_back(std::move(archive));
    const std::vector<PixFile>& files = archives_.back().files();
    for (size_t i = 0; i < files.size(); i++) files_.try_emplace(memberName(files[i].name), archives_.size() - 1, i);
}

void LevelData::readPacks(pita::Layout layout) {
    for (const PixArchive& archive : archives_)
        for (const PixFile& file : archive.files()) {
            if (!sameText(extension(file.name), ".drp")) continue;
            auto pack = std::make_unique<pita::Pack>(pita::readPack(archive.data(file), layout));
            // The later cliff sign has two textured parts without
            // a ramp or light of their own. They would both be black
            // with Xbox unlit shading. Use the arena light on them.
            if (layout != pita::Layout::Xbox && sameText(pack->name, "mxDS2Dropoff"))
                for (auto& object : pack->objects)
                    if (object.mesh)
                        for (auto& part : object.mesh->parts) part.flags |= 1;
            if (const pita::Object* head = pita::headOf(*pack)) heads_.insert(lowerText(pita::pictureOf(*head)));
            if (finder_.try_emplace(lowerText(pack->name), pack.get()).second) packs_.push_back(std::move(pack));
        }
    // HD 0x237b60: its file of the right arrow holds another thing, and the game draws the left one mirrored. Only the picture: rules read the file
    if (layout == pita::Layout::HD)
        if (const pita::Pack* left = pack("mxDirArrowL"))
            for (const auto& one : packs_)
                if (sameText(one->name, "mxDirArrowR")) one->shown = mirrored(*left);
}

const pita::Pack* LevelData::pack(std::string_view name) const {
    const auto it = finder_.find(lowerText(name));
    return it == finder_.end() ? nullptr : it->second;
}

const pita::Pack* LevelData::shownBy(std::string_view batch) const {
    std::string name(batch);
    std::erase(name, '_');
    const pita::Pack* own = pack(name);
    return own ? own : laterPictures().pack(name);
}

const pita::Pack& LevelData::original(const pita::Pack& pack, const std::string& name) const {
    if (asInstalled || (name == pack.name && !pita::hasOriginal(pack))) return pack;
    const std::scoped_lock guard(originals_->lock);
    const OutsideMatch outside;
    auto& made = originals_->packs[{&pack, name}];
    if (!made) {
        made = std::make_unique<pita::Pack>(pack);
        made->name = name;
        pita::makeOriginal(*made);
    }
    return *made;
}

const pita::Pack& LevelData::later(const pita::Pack& pack) const {
    if (asInstalled || !pita::hasLater(pack)) return pack;
    const std::scoped_lock guard(originals_->lock);
    const OutsideMatch outside;
    auto& made = originals_->packs[{&pack, "later"}];
    if (!made) {
        made = std::make_unique<pita::Pack>(pack);
        pita::makeLater(*made);
    }
    return *made;
}

std::optional<Bytes> LevelData::file(std::string_view name) const {
    const auto it = files_.find(memberName(name));
    if (it == files_.end()) return std::nullopt;
    const PixArchive& archive = archives_[it->second.first];
    return archive.data(archive.files()[it->second.second]);
}

void LevelData::addLater(std::shared_ptr<const LevelData> later) {
    later_ = std::move(later);
    std::vector<std::string> open;
    const auto want = [&](std::string_view name) {
        const std::string key = lowerText(name), file = "rtd\\" + key + ".drb";
        if (!name.empty() && !this->file(file) && later_->file(file) && laterBatches_.insert(key).second) open.push_back(key);
    };
    const auto wantAll = [&](const std::vector<pita::Value>& values) {
        for (const pita::Value& value : values)
            if (const auto* text = std::get_if<std::string>(&value.data)) want(*text);
    };
    for (const LaterWeapon& weapon : kLaterWeapons) want(weapon.batch);
    want("rh_TeamFlagA"), want("rh_TeamFlagB");
    while (!open.empty()) {
        const pita::Level level = *later_->batch(std::exchange(open.back(), {}));
        open.pop_back();
        for (const pita::InstanceObject& object : level.objects) wantAll(object.values);
        for (const pita::Instance& instance : level.instances)
            for (const pita::Object& object : instance.pack->objects) wantAll(object.values);
    }
}

namespace {

// Some editions install the glider and its wings only in SP1.
bool gliderBatch(std::string_view name) {
    return sameText(name, "jh_Glider") || sameText(name, "jh_LeftGliderWing") || sameText(name, "jh_RightGliderWing");
}

bool coinBatch(std::string_view name) { return lowerText(name).starts_with("rh_coin"); }

}  // namespace

bool LevelData::hasCoins() const { return hasBatch("rh_coinPenny") && hasBatch("rh_coinNickle") && hasBatch("rh_coinDime"); }

bool LevelData::hasBatch(std::string_view name) const {
    if (laterArena_ && gliderBatch(name)) return laterArena_->hasBatch(name);
    if (coins_ && coinBatch(name)) return coins_->hasBatch(name);
    return file("rtd\\" + std::string(name) + ".drb") || laterBatches_.contains(lowerText(name));
}

std::optional<pita::Level> LevelData::batch(std::string_view name, bool overdriveRules) const {
    if (laterArena_ && overdriveRules && gliderBatch(name)) return laterArena_->batch(name, true);
    if (const auto bytes = file("rtd\\" + std::string(name) + ".drb"))
        return overdriveRules ? pita::readOverdriveBatch(*bytes, finder_) : pita::readBatch(*bytes, finder_);
    if (laterBatches_.contains(lowerText(name))) return later_->batch(name, overdriveRules);
    if (const auto from = overdriveRules ? std::string_view{} : pita::originalSource(name); !from.empty()) {
        auto level = batch(from);
        std::string own = lowerText(name);
        std::erase(own, '_');
        if (level)
            for (pita::Instance& instance : level->instances) instance.pack = &original(*instance.pack, own);
        return level;
    }
    if (coins_ && coinBatch(name)) return coins_->batch(name, overdriveRules);
    return std::nullopt;
}

std::optional<Image> LevelData::flatTexture(std::string_view name) const {
    // HD's pages and display are of another design, blue and with other shapes. Only what is the same drawing is taken from there
    const std::string key = lowerText(name);
    const bool drawn = key.starts_with("icon") || key.starts_with("charicon") || key.starts_with("unlock-");
    auto image = picture(name, drawn);
    // White shines through around some heads, and on a plain plate a frame can be seen around T. Wrecks
    if (image && (key.starts_with("charicon") || heads_.contains(key))) return withoutFaintFrame(withCleanRim(std::move(*image)));
    return image;
}

namespace {

// Two solid things on the GameCube have pictures whose format has no colour left where they say that they are see-through, and that is most of them:
// the back of the jungle's signs and a piece of Violet's skull. What the Xbox's have there, on average
void fillBare(Image& image, std::string_view name) {
    const std::array<uint8_t, 3> colour = sameText(name, "tr3billboardaxback") ? std::array<uint8_t, 3>{110, 92, 64} : std::array<uint8_t, 3>{142, 159, 167};
    for (ImageLevel& level : image.levels)
        for (size_t i = 0; i + 4 <= level.rgba.size(); i += 4)
            if (!level.rgba[i + 3]) std::ranges::copy(colour, level.rgba.begin() + static_cast<std::ptrdiff_t>(i));
}

}  // namespace

std::optional<Image> LevelData::picture(std::string_view name, bool finished) const {
    const auto loose = [&](std::string_view kind) -> std::optional<Image> {
        const auto path = "rtd/texture/" + lowerText(name) + std::string(kind);
        if (!loose_ || !loose_->hasMember(path)) return std::nullopt;
        return readImage(path, loose_->read(path));
    };
    // HD 0x1d1144: always the finished picture outside, but for the ramps of light. The archives still have a TGA of the same
    // name for each, now and then of something else (laser: a glow, outside the gun), often four times smaller
    if (finished && !lowerText(name).starts_with("xshade"))
        if (auto image = loose(".gtf")) return image;
    for (const char* kind : {".dds", ".psm", ".gtf", ".gkm", ".tga", ".bmp"}) {
        const std::string path = "rtd\\texture\\" + std::string(name) + kind;
        const auto data = file(path);
        if (!data) continue;
        Image image = readImage(path, *data);
        if (std::string_view(kind) == ".gkm" && (sameText(name, "tr3billboardaxback") || sameText(name, "crskull-id12"))) fillBare(image, name);
        return image;
    }
    for (const char* kind : {".gtf", ".tga"})
        if (auto image = loose(kind)) return image;
    if (laterArena_)
        if (auto extra = laterArena_->picture(name, finished)) return extra;
    if (later_)
        if (auto extra = later_->picture(name, finished)) return extra;
    if (coins_) return coins_->picture(name, finished);
    return std::nullopt;
}

std::optional<Wave> LevelData::sound(std::string_view name) const {
    const auto path = "rtd/waves/" + lowerText(name);
    if (const auto it = files_.find(path + ".xwv"); it != files_.end()) {
        const auto [index, slot] = it->second;
        const auto data = archives_[index].data(archives_[index].files()[slot]);
        if (!banks_[index].empty()) return readPss(data, banks_[index]);
        return readWave(data);
    }
    if (const auto data = file(path + ".wav")) return readWave(*data);
    if (loose_ && loose_->hasMember(path + ".wav")) return readWave(loose_->read(path + ".wav"));
    if (laterArena_)
        if (auto extra = laterArena_->sound(name)) return extra;
    if (const auto found = extraSounds_.find(lowerText(name)); found != extraSounds_.end()) return found->second;
    if (later_)
        if (auto extra = later_->sound(name)) return extra;
    if (coins_) return coins_->sound(name);
    return std::nullopt;
}

void LevelData::addPiece(std::string_view name, Piece piece) {
    pieces_.insert_or_assign(lowerText(name), std::make_unique<Piece>(std::move(piece)));
}

const Piece* LevelData::piece(std::string_view name) const {
    const auto it = pieces_.find(lowerText(name));
    return it == pieces_.end() ? nullptr : it->second.get();
}

pita::Level ownLevel(const LevelData& data) {
    const PixArchive& own = data.archives().front();
    for (const PixFile& file : own.files())
        if (sameText(extension(file.name), ".drl")) return pita::readLevel(own.data(file), data.packs());
    throw FormatError("the archive has no level");
}

Disc::Disc(std::filesystem::path root, const std::filesystem::path& update) : root_(std::move(root)) {
    auto base = path("USRDIR/CELDAMAGE.DPK");
    if (base.empty()) base = path("CELDAMAGE.DPK");
    if (!base.empty()) {
        layout_ = pita::Layout::HD;
        game_ = std::make_shared<DpkArchive>(base);
        if (!update.empty()) update_ = std::make_shared<DpkArchive>(update);
    } else {
        if (!update.empty()) throw FormatError("update requires the base DPK");
        if (!path("SMALLF~1.DAT").empty()) layout_ = pita::Layout::Overdrive;
        else gameCube_ = !path("opening.bnr").empty();
    }
}

std::vector<uint8_t> Disc::setting(std::string_view name) const {
    if (layout_ != pita::Layout::Xbox && sameText(name, "levels.txt")) name = "levels1E.txt";
    if (game_) return read(name);
    const char* all = layout_ == pita::Layout::Xbox ? "smallFiles.dat" : "SMALLF~1.DAT";
    const auto place = path(all);
    if (place.empty()) throw FormatError(std::string("the disc has no ") + all);
    const auto small = SmallFiles::open(place);
    const auto bytes = small.find(name);
    std::vector<uint8_t> out(bytes.begin(), bytes.end());
    if (gameCube_ && sameText(name, "levels.txt"))
        for (const std::string_view arena : kRenamedArenas) {
            const auto at = std::ranges::search(out, arena.substr(2), {}, lowerChar, lowerChar).begin();
            if (at - out.begin() >= 2 && at != out.end()) std::copy_n(arena.begin(), 2, at - 2);
        }
    return out;
}

bool Disc::hasMember(std::string_view name) const {
    const auto key = memberName(name);
    return (update_ && update_->files().contains(key)) || (game_ && game_->files().contains(key));
}

std::string Disc::edition() const {
    const std::string own = gameCube_ ? "gc" : layout_ == pita::Layout::HD ? "ps3" : layout_ == pita::Layout::Overdrive ? "ps2" : "xbox";
    return laterDisc_ ? own + "+" + laterDisc_->edition() : own;
}

void Disc::addArchive(LevelData& out, std::string_view level) const {
    auto stem = lowerText(level);
    std::string dir = "rtd/";
    const bool cut = layout_ != pita::Layout::Xbox && stem.starts_with("cs_");
    if (cut) dir += "cut/";
    if (layout_ == pita::Layout::Overdrive && stem.size() > 8 && path(dir + stem + ".pix").empty())
        stem = stem.substr(0, 6) + "~1";
    if (gameCube_)
        for (const std::string_view arena : kRenamedArenas)
            if (sameText(stem, arena)) stem.replace(0, 2, "dw");
    auto pix = PixArchive::parse(read(dir + stem + ".pix"));
    if (gameCube_) pix = pita::fromGameCube(pix);
    if (std::none_of(pix.files().begin(), pix.files().end(), [&](const PixFile& file) {
            return sameText(extension(file.name), ".drl") && sameText(baseName(file.name), level);
        }))
        throw FormatError("archive does not contain the level " + std::string(level));
    if (layout_ == pita::Layout::Overdrive)
        out.add(std::move(pix), read((cut ? "rtd/pss/cut/" : "rtd/pss/") + stem + ".pss"));
    else out.add(std::move(pix));
}

std::vector<uint8_t> Disc::cutscene(std::string_view level) const {
    const char* dir = layout_ == pita::Layout::HD ? "rtd/cut/" : layout_ == pita::Layout::Overdrive ? "cut/" : "";
    return read(dir + localFilm(level, layout_) + ".cut");
}

std::vector<uint8_t> Disc::read(std::string_view name) const {
    if (game_) {
        const auto key = memberName(name);
        if (update_ && update_->files().contains(key)) return update_->read(key);
        return game_->read(key);
    }
    const std::filesystem::path file = path(name);
    if (file.empty()) throw FormatError("the disc has no " + std::string(name));
    return readFile(file);
}

std::optional<size_t> LevelData::character(std::string_view batch) const {
    // Alternate batch names in the same ten menu slots. Leave PS2's eleventh
    // entry available by its own name only.
    constexpr std::pair<std::string_view, std::string_view> names[] = {
        {"rh_Skully", "jh_Violet"}, {"rh_BT", "jh_BTBruno"}, {"rh_Shtumpy", "jh_Sinder"},
        {"rh_Dominique", "jh_Dominique"}, {"rh_FowlMouth", "jh_Fowlmouth"}, {"rh_KungPow", "jh_Flemming"},
        {"rh_Chuck", "jh_WhackAngus"}, {"rh_Rodzilla", "jh_TWrecks"}, {"rh_Wackula", "jh_CountEarl"},
        {"rh_Brain", "jh_Brain"}};
    for (size_t i = 0; i < characters.size(); ++i) {
        if (sameText(characters[i], batch)) return i;
        if (i >= std::size(names)) continue;
        const auto [xbox, later] = names[i];
        if ((sameText(characters[i], later) && sameText(batch, xbox)) ||
            (sameText(characters[i], xbox) && sameText(batch, later))) return i;
    }
    return std::nullopt;
}

LevelData Disc::level(std::string_view name) const {
    return level(name, hasLaterWeapons() ? ArenaContent::Later : ArenaContent::Xbox);
}

LevelData Disc::level(std::string_view name, ArenaContent host) const {
    if (host == ArenaContent::Later && !hasLaterWeapons()) throw FormatError("the host requires a later edition");
    if (host == ArenaContent::Xbox && sameText(name, kBossBash)) throw FormatError("Boss Bash requires later content");
    LevelData out;
    out.content_ = host;
    if (laterDisc_ && sameText(name, kBossBash)) {
        out = laterDisc_->level(name);
        out.pieces_.clear();  // the music is this disc's
        addMusic(out);
        return out;
    }
    if (game_) out.loose_ = std::make_shared<Disc>(*this);
    // Recordings contain the source disc's level name. Match common arenas
    // by the code in levels.txt and keep both names for the same DRL.
    auto local = lowerText(name);
    const bool otherPrefix = layout_ == pita::Layout::Xbox ? local.starts_with("rh_")
                                                         : local.starts_with("cf_") || local.starts_with("dw_");
    if ((otherPrefix || hasLaterWeapons()) && local.ends_with("_arena")) {
        for (const auto& arena : readArenas(*this)) {
            if (sameText(arena.level, local) || (otherPrefix && arena.level.size() > 3 && sameText(arena.level.substr(3), local.substr(3)))) {
                // HD Europe 0x44c160 and PS2 0x350bb0. The shared controller's serialized pair is stale.
                if (host == ArenaContent::Later) {
                    constexpr std::array<int32_t, 2> pairs[match::kWorlds][match::kArenasInWorld]{
                        {{2, 7}, {30, -1}, {9, -1}}, {{5, 13}, {1, -1}, {6, -1}},
                        {{21, 8}, {16, -1}, {18, -1}}, {{3, 4}, {14, -1}, {12, -1}}};
                    if (match::isBossBash(arena.world, arena.place)) out.arenaRewards = {17, -1};
                    else if (arena.world < match::kWorlds && arena.place < match::kArenasInWorld) out.arenaRewards = pairs[arena.world][arena.place];
                } else if (layout_ != pita::Layout::Xbox && arena.world < match::kWorlds && arena.place < match::kArenasInWorld) {
                    // Xbox host, later files. Their one shared controller lacks the per-arena Xbox pairs (VERSIONS.md).
                    constexpr std::array<int32_t, 2> xbox[match::kWorlds][match::kArenasInWorld]{
                        {{2, 7}, {21, -1}, {9, -1}}, {{5, 16}, {6, -1}, {24, -1}},
                        {{14, 8}, {29, -1}, {17, -1}}, {{3, 4}, {25, -1}, {12, -1}}};
                    out.arenaRewards = xbox[arena.world][arena.place];
                }
                local = lowerText(arena.level);
                break;
            }
        }
    }
    if (layout_ != pita::Layout::Xbox) {
        if (local.starts_with("cs_")) local = localFilm(local, layout_);
        if (local == "rh_pilaunch") local = "rh_cd1e";
        if (local == "rh_pilaunchingame") local = "dw_pil";
    }
    addArchive(out, local);
    if (!sameText(local, name)) {
        const auto file = out.files_.at("rtd/" + local + ".drl");
        out.files_.try_emplace("rtd/" + lowerText(name) + ".drl", file);
    }
    for (const std::string_view shared : layout_ == pita::Layout::Xbox ? kSharedLevels : kLaterLevels)
        if (!sameText(shared, local)) addArchive(out, shared);
    out.readPacks(layout_);
    // TR3 retains the pivot and deck but drops their functions. The
    // mansion has the same two functions, command and three sounds.
    // PS2 sound references can only be read with the mansion's bank.
    if (layout_ != pita::Layout::Xbox && out.pack("dwTR3TeeteringHayCart")) {
        LevelData mansion;
        addArchive(mansion, "rh_tr1_arena");
        if (const auto data = mansion.file("rtd/jhTR1TeeteringHayCart0.drp"))
            out.cart_ = std::make_unique<pita::Pack>(pita::readPack(*data, layout_));
        if (layout_ == pita::Layout::Overdrive)
            for (const auto* sound : {"tr3haycartlaunch", "tr3haycartreset", "tr3haycarttip"})
                if (auto wave = mansion.sound(sound)) out.extraSounds_.emplace(sound, std::move(*wave));
    }
    if (layout_ == pita::Layout::Xbox) addMusic(out);
    if (layout_ == pita::Layout::Overdrive) {
        const auto small = SmallFiles::open(path("SMALLF~1.DAT"));
        for (const auto& entry : small.files()) {
            if (!sameText(extension(entry.name), ".bte")) continue;
            const auto title = baseName(entry.name);
            auto stem = lowerText(title);
            if (stem.size() > 8) stem = stem.substr(0, 6) + "~1";
            const auto file = path("rtd/music/" + stem + ".xma");
            if (file.empty()) continue;
            out.addPiece(title, {readBeatMarks(small.data(entry)), vagSeconds(readStart(file, 48), std::filesystem::file_size(file))});
        }
    }
    if (game_) {
        for (const auto& [key, member] : game_->files()) {
            if (!key.starts_with("pilaunch/") || !key.ends_with(".bte")) continue;
            const auto title = baseName(key);
            const auto music = "music/" + std::string(title) + ".ogg";
            if (hasMember(music)) out.addPiece(title, {readBeatMarks(read(key)), vorbisSeconds(read(music))});
        }
    }
    for (const CarEntry& car : readCars(*this)) out.characters.push_back(car.batch);
    const auto materials = setting("materials.dat");
    out.materials.assign(materials.begin(), materials.end());
    if (later_ && host == ArenaContent::Later) {
        out.addLater(later_);
        if (local.ends_with("_arena")) {
            for (const auto& arena : readArenas(*laterDisc_)) {
                if (!sameText(arena.level.substr(3), local.substr(3))) continue;
                auto extra = std::make_shared<LevelData>();
                laterDisc_->addArchive(*extra, arena.level);
                extra->readPacks(laterDisc_->layout());
                // References in the later DRL use its own shared packs, never the Xbox ones.
                extra->finder_.insert(later_->finder_.begin(), later_->finder_.end());
                out.laterArena_ = std::move(extra);
                break;
            }
        }
    }
    return out;
}

double Disc::musicSeconds(std::string_view title) {
    for (const Track& track : kTracks)
        if (sameText(track.name, title)) return track.blocks * 64.0 / 44100;
    throw FormatError("music of an unknown name: " + std::string(title));
}

void Disc::addMusic(LevelData& out) const {
    if (gameCube_) {
        const auto small = SmallFiles::open(path("smallFiles.dat"));
        for (const SmallFile& file : small.files())
            if (sameText(extension(file.name), ".bte") && !path("rtd/music/" + std::string(baseName(file.name)) + ".xma").empty())
                out.addPiece(baseName(file.name), {readBeatMarks(small.data(file)), musicSeconds(baseName(file.name))});
        return;
    }
    const auto music = path("rtd/music");
    if (music.empty()) return;
    for (const std::filesystem::path& file : listFiles(music)) {
        const std::filesystem::path beats = path("piLaunch\\" + file.stem().string() + ".bin");
        if (beats.empty()) continue;
        out.addPiece(file.stem().string(), {readBeatMarks(readFile(beats)), XboxAdpcm::read(readStart(file, 256)).seconds()});
    }
}

void Disc::addCoins(LevelData& data) const {
    if (data.hasCoins()) return;
    const Disc& from = laterDisc_ ? *laterDisc_ : *this;
    if (from.layout_ == pita::Layout::Xbox || data.content_ == ArenaContent::Xbox) throw FormatError("52 Pickup requires later content");
    auto coins = std::make_shared<LevelData>();
    if (from.game_) coins->loose_ = std::make_shared<Disc>(from);
    from.addArchive(*coins, kBossBash);
    coins->readPacks(from.layout_);
    data.coins_ = std::move(coins);
    if (!data.hasCoins()) throw FormatError("the arena of Boss Bash has no coins");
}

void Disc::addLater(const Disc& later) {
    if (layout_ != pita::Layout::Xbox) return;
    if (later.layout_ == pita::Layout::Xbox) throw FormatError("that folder has the Xbox version too, not a later one");
    later_ = std::make_shared<LevelData>(later.shared());
    laterDisc_ = std::make_shared<Disc>(later);
}

LevelData Disc::shared() const {
    LevelData out;
    if (game_) out.loose_ = std::make_shared<Disc>(*this);
    for (const std::string_view level : kLaterLevels) addArchive(out, level);
    out.readPacks(layout_);

    // Boss Bash contains the sign sets of all four worlds. Make just those packs
    // and their textures available for drawing in an Xbox arena. No extra batches.
    LevelData signs;
    addArchive(signs, kBossBash);
    signs.readPacks(layout_);
    std::unordered_set<std::string> textures;
    for (auto& pack : signs.packs_) {
        const auto* part = weaponSigns(*pack);
        if (!part) continue;
        for (uint32_t one : part->textures) textures.insert(lowerText(pita::textureLook(pack->objects.at(one)).file));
        if (out.finder_.try_emplace(lowerText(pack->name), pack.get()).second) out.packs_.push_back(std::move(pack));
    }
    for (const auto& [name, source] : signs.files_)
        if (name.starts_with("rtd/texture/") && textures.contains(std::string(baseName(name))))
            out.files_.try_emplace(name, out.archives_.size() + source.first, source.second);
    for (auto& archive : signs.archives_) {
        out.archives_.push_back(std::move(archive));
        out.banks_.emplace_back();
    }
    return out;
}

std::filesystem::path Disc::path(std::string_view name) const {
    if (update_ && (sameText(name, "USRDIR/EBOOT.ELF") || sameText(name, "EBOOT.ELF"))) {
        const auto folder = update_->path().parent_path();
        const auto program = findOnDisc(folder.empty() ? "." : folder, "EBOOT.ELF");
        if (!program.empty()) return program;
    }
    return findOnDisc(root_, name);
}

}  // namespace rerun

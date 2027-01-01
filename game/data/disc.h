#pragma once
// The unpacked disc folder: where its files are, and a level's packs with the shared ones it needs.
#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "data/beat_marks.h"
#include "formats/dpk.h"
#include "formats/image.h"
#include "formats/pix.h"
#include "formats/small_files.h"
#include "formats/wave.h"
#include "pita/pack.h"

namespace rerun {

// What the game itself needs of a piece of music (0x1f0ab0): its beats, and its length, after which it begins again
struct Piece {
    BeatMarks marks;
    double seconds = 0;
};

// Weapons that the Xbox disc lacks, by their number, and the batches they come from
struct LaterWeapon {
    uint8_t number;
    std::string_view batch;
};
constexpr std::array<LaterWeapon, 5> kLaterWeapons{{{1, "dwSword"}, {13, "dw_JavelinLauncher"}, {18, "dw_SheepGun"}, {20, "jh_CloakingDevice"}, {30, "jh_LightningGun"}}};

class Disc;

// In a mixed match every machine uses the host's selection.
enum class ArenaContent { Xbox, Later };

// Everything of some .pix files by name. Later files do not replace what earlier ones had.
class LevelData {
public:
    void add(PixArchive archive, std::vector<uint8_t> sounds = {});
    // Reads every object pack of the archives; instances can be made afterwards
    void readPacks(pita::Layout layout = pita::Layout::Xbox);
    const pita::PackFinder& packs() const { return finder_; }
    const pita::Pack* pack(std::string_view name) const;
    // The same pack with the Xbox's numbers, for a match with the original rules (pita/original.h). Made when first asked for, and kept
    const pita::Pack& original(const pita::Pack& pack) const { return original(pack, pack.name); }
    const pita::Pack& later(const pita::Pack& pack) const;  // and the Xbox's with the later numbers, for the later rules
    std::optional<Bytes> file(std::string_view name) const;  // rtd\texture\x.dds
    // The later shared packs for drawing. A name may also occur in the original level with different properties.
    const LevelData& laterPictures() const { return later_ ? *later_ : *this; }
    // What a batch of one pack shows, from the arena or else from the later packs. The batch is jh_WoodchipBT, its pack jhWoodchipBT
    const pita::Pack* shownBy(std::string_view batch) const;
    bool hasBatch(std::string_view name) const;
    std::optional<pita::Level> batch(std::string_view name, bool overdriveRules = false) const;  // rtd\x.drb with the packs of its own version
    std::optional<Image> texture(std::string_view name) const { return picture(name, true); }  // greyrock0
    // The same for the pages and the display: the drivers' heads without the white rims and the faint frames that the discs have around some
    std::optional<Image> flatTexture(std::string_view name) const;
    std::optional<Wave> sound(std::string_view name) const;
    void addPiece(std::string_view name, Piece piece);
    const Piece* piece(std::string_view name) const;  // null when the disc has no beats for it
    bool asInstalled = false;  // for tools/match_editions: original() changes nothing
    // The cars that can be driven, by match::CharacterId: the list of menu.txt
    std::vector<std::string> characters;
    std::optional<size_t> character(std::string_view batch) const;
    // Later editions choose the pair by the arena's position in levels.txt. The Xbox disc alone supplies it in the level.
    std::optional<std::array<int32_t, 2>> arenaRewards;
    std::string materials;  // materials.dat of smallFiles.dat: what surfaces are like
    ArenaContent arenaContent() const { return content_; }
    const pita::Pack* cartMechanism() const { return cart_.get(); }
    const LevelData* laterArena() const { return laterArena_.get(); }
    const std::vector<PixArchive>& archives() const { return archives_; }
    bool hasCoins() const;  // for 52 Pickup

private:
    std::optional<Image> picture(std::string_view name, bool finished) const;
    friend class Disc;
    ArenaContent content_ = ArenaContent::Xbox;
    std::unique_ptr<pita::Pack> cart_;  // the working hay cart from the mansion, for original rules in the castle
    std::unordered_map<std::string, Wave> extraSounds_;
    std::shared_ptr<const LevelData> laterArena_;  // extra objects in the corresponding arena's own PIX
    // The later versions' weapons beside a level of the Xbox disc. What this level has stays as it is; found besides are only the batches that those
    // weapons need and the disc lacks
    void addLater(std::shared_ptr<const LevelData> later);
    std::shared_ptr<const LevelData> later_;
    std::unordered_set<std::string> laterBatches_;
    std::shared_ptr<const LevelData> coins_;  // Boss Bash's archive, for its three coins alone
    std::shared_ptr<const Disc> loose_;  // HD members outside the PIX files
    std::vector<PixArchive> archives_;
    std::vector<std::vector<uint8_t>> banks_;  // PS2 sound references are local to one PIX

    std::unordered_map<std::string, std::pair<size_t, size_t>> files_;  // archive, file
    std::vector<std::unique_ptr<pita::Pack>> packs_;
    struct Originals {
        std::mutex lock;  // several matches may share a level
        std::map<std::pair<const pita::Pack*, std::string>, std::unique_ptr<pita::Pack>> packs;
    };
    std::unique_ptr<Originals> originals_ = std::make_unique<Originals>();
    const pita::Pack& original(const pita::Pack& pack, const std::string& name) const;
    pita::PackFinder finder_;
    std::unordered_set<std::string> heads_;  // the pictures of the cars' drivers
    std::unordered_map<std::string, std::unique_ptr<Piece>> pieces_;
};

pita::Level ownLevel(const LevelData& data);  // the arena's own file

class Disc {
public:
    explicit Disc(std::filesystem::path root, const std::filesystem::path& update = {});
    pita::Layout layout() const { return layout_; }
    bool gameCube() const { return gameCube_; }  // the Xbox version's content in files of its own (pita/gamecube.h)
    // xbox, gc, ps2 or ps3, and the later version beside it: xbox+ps3. The countries' discs of one version play alike
    std::string edition() const;
    // A settings file, in the small archive or at the root of a DPK.
    std::vector<uint8_t> setting(std::string_view name) const;

    bool hasMember(std::string_view name) const;  // in a DPK or its update
    std::filesystem::path path(std::string_view name) const;
    std::vector<uint8_t> read(std::string_view name) const;
    std::vector<uint8_t> cutscene(std::string_view level) const;
    static double musicSeconds(std::string_view title);  // of the Xbox's music, for the GameCube
    // A level's own .pix, then the shared ones: cars and weapons, menu, and the pieces of music
    LevelData level(std::string_view name) const;
    LevelData level(std::string_view name, ArenaContent host) const;
    // 52 Pickup in another arena than Boss Bash, whose archive alone has the coins. Needs a later version
    void addCoins(LevelData& data) const;
    // For an Xbox disc: `later` has one of the later versions, whose weapons every level gets beside its own from now on. Boss Bash comes from there
    // as a whole
    void addLater(const Disc& later);
    const Disc* later() const { return laterDisc_.get(); }
    // A picture of Boss Bash in piLaunch, which only the later versions have
    std::string bossPicture(std::string_view name) const {
        const Disc& from = laterDisc_ ? *laterDisc_ : *this;
        return "piLaunch\\" + std::string(name) + (from.layout_ == pita::Layout::HD ? ".gtf" : ".psm");
    }
    bool hasLaterWeapons() const { return later_ || layout_ != pita::Layout::Xbox; }

private:
    LevelData shared() const;  // only the cars, weapons and the like that every level may use
    friend class LevelData;
    void addArchive(LevelData& out, std::string_view level) const;
    void addMusic(LevelData& out) const;
    std::filesystem::path root_;
    pita::Layout layout_ = pita::Layout::Xbox;
    bool gameCube_ = false;
    std::shared_ptr<const DpkArchive> game_, update_;
    std::shared_ptr<const LevelData> later_;
    std::shared_ptr<const Disc> laterDisc_;
};

}  // namespace rerun

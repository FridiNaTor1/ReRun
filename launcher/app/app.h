#pragma once
// The launcher's pages and what they do. main.cpp owns the window and the running game.
#include <functional>
#include <optional>
#include <string>
#include <utility>

#include "core/browse.h"
#include "core/dialog.h"
#include "core/failure.h"
#include "core/game.h"
#include "core/settings.h"
#include "core/updater.h"
#include "ui/scene.h"
#include "ui/stage.h"
#include "words.h"

namespace rerun::launcher {

enum class Page : uint8_t { Main, Files, Version, Browse, Found, Working, Settings, Update, About, Thanks, Notices, Starting };

class App {
public:
    App(ui::Paint& paint, ui::Controls& controls);
    ~App();
    void start();  // what happens by itself when the launcher comes up
    void frame(const ui::Intent& intent, float width, float dt);

    // For main.cpp: each is asked once
    bool takeQuit() { return std::exchange(quit_, false); }
    std::optional<PlaySelection> takePlay() { return std::exchange(play_, std::nullopt); }
    std::optional<update::Plan> takePlan() { return std::exchange(plan_, std::nullopt); }
    void gameEnded(int code);
    void gameFailed(const std::string& why);
    void wantsToQuit();  // the window's cross
    bool resting() const;  // nothing moves: the same picture would come again
    const Settings& settings() const { return settings_; }
    void setWholeScreen(bool whole) { settings_.wholeScreen = whole, save(); }
    bool works() const { return workRan_ || updater_.busy(); }
    bool isStarting() const { return page_ == Page::Starting; }

    // For pictures of the pages
    void show(const std::string& page);
    static const std::vector<std::string>& pageNames();
    void walk(const std::string& page);  // there as a player gets there, with everything that moves on the way
    void pretend(const std::string& language, bool calm);
    void setTime(float time) { time_ = time; }

private:
    void draw(Page page);
    void mainPage();
    void filesPage();
    void versionPage();
    void browsePage();
    void foundPage();
    void workingPage();
    void settingsPage();
    void updatePage();
    void aboutPage();
    void thanksPage(), noticesPage();
    void startingPage();
    void question();

    void go(Page page);
    void ask(std::string words, std::function<void()> yes, bool danger = false);
    void say(std::string words);  // with only OK
    void sayFailure(const Failure& failure);
    bool newTrace() const;               // of a fault that the player was not asked about
    void saveReport();                   // core/report.h, and where it is
    void offerReport(std::string words);  // after a fault
    void save();
    void play(const std::optional<PlaySelection>& version);
    void browseTo(const std::filesystem::path& folder);
    void beginBrowsing(bool forFolder);
    void lookAt(const std::filesystem::path& source);
    void beginWork(Work::Kind kind);
    void finishWork();
    std::string nameOf(install::Version version) const;
    std::string problem(install::Status status, const std::string& file, uint64_t needed) const;
    ui::Rect billboard(std::string_view title, float bottom = 716, float width = 1120);
    // Buttons beside each other, from the right; the one that was chosen, by its number
    struct Choice {
        std::string id, words;
        ui::Stage::Look look = ui::Stage::Look::Wood;
        bool enabled = true;
    };
    int buttons(ui::Rect paper, const std::vector<Choice>& all, float height = 74);
    void refresh();  // which versions are installed
    ui::Picture logo();

    ui::Paint& paint_;
    ui::Stage stage_;
    ui::Scene scene_;
    Words words_;
    Settings settings_;
    std::vector<InstalledVersion> installed_;
    std::optional<PlaySelection> playing_;       // the one that PLAY starts
    Work work_;
    Updater updater_;
    SystemDialog dialog_;
    ui::Picture logo_;

    Page page_ = Page::Main, before_ = Page::Main;
    float time_ = 0, dt_ = 0, change_ = 10;  // seconds since the page changed
    ui::Spring camera_;
    float atOnce_ = -1;             // seconds until the game starts by itself
    bool workRan_ = false;

    install::Version version_ = install::Version::Unknown;  // of the version's page
    std::filesystem::path source_;                          // that is looked at or installed
    bool forFolder_ = false;
    std::filesystem::path folder_;
    std::vector<BrowseEntry> entries_;
    std::vector<BrowsePlace> places_;
    bool readable_ = true;
    Work::State ended_;                                     // of the last work, for its page
    std::string helped_, notices_;
    bool steamThere_ = false, steamAdded_ = false, desktopAdded_ = false;

    struct Question {
        std::string words;
        std::function<void()> yes;  // none: only OK
        bool danger = false;
        std::string focus;          // where it goes back to
        float age = 0;
    };
    std::optional<Question> question_;

    bool quit_ = false;
    std::optional<PlaySelection> play_;
    std::optional<update::Plan> plan_;
    std::optional<Work::State> shownWork_;        // pictures of the pages
    std::optional<Updater::State> shownUpdate_;
};

}  // namespace rerun::launcher

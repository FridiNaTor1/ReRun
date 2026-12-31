#include "app.h"

#include <algorithm>
#include <cmath>

#include "assets.h"
#include "core/places.h"
#include "core/process.h"
#include "core/report.h"
#include "core/steam.h"
#include "core/desktop_entry.h"
#include "platform/log.h"

namespace fs = std::filesystem;

namespace rerun::launcher {

using namespace ui;
using art::kWhite;

namespace {
constexpr float kOut = 0.15f, kIn = 0.38f, kLands = kOut + kIn * 0.5f;  // a page goes, the next one falls into its place
constexpr float kAtOnce = 3;
}  // namespace

App::App(Paint& paint, Controls& controls) : paint_(paint), stage_(controls), settings_(loadSettings()) {
    words_.select(languageFor(settings_.language));
    const auto file = asset("logo.png");
    logo_ = paint_.load(withCleanRim(readPng({file.data(), file.size()})), "logo");
    refresh();
    stage_.focus("main.play");
}

App::~App() { work_.cancel(), updater_.cancel(); }

void App::start() {
    if (const auto result = update::takeResult()) {
        if (result->ok) say(words_("update_done", {result->version}));
        else say(words_("update_failed", {result->key.empty() ? result->detail : words_(result->key, {result->detail})}));
    }
    update::cleanup(update::detectInstall());
    if (!question_ && newTrace()) offerReport(words_("broke_off_before"));
    if (settings_.looksForUpdates && update::checksAllowed()) updater_.look();
    if (settings_.startsAtOnce && !question_ && playing_) atOnce_ = kAtOnce;
}

void App::refresh() {
    installed_ = installedVersions(settings_), playing_ = versionToPlay(settings_, installed_);
    steamThere_ = steamAdded_ = false;
    if (const auto steam = steam::find()) steamThere_ = true, steamAdded_ = steam::added(*steam, launcherProgram());
    desktopAdded_ = desktop::possible() && desktop::added(launcherProgram());
}

void App::save() {
    if (!saveSettings(settings_)) log::print("the launcher's settings could not be written: %s", textOf(settingsFile()).c_str());
}

std::string App::nameOf(install::Version version) const {
    const std::string id(install::versionId(version)), name = words_("version_" + id);
    return name.empty() ? id : name;
}

// ---------------------------------------------------------------- from page to page

void App::go(Page page) {
    if (page == page_) return;
    before_ = page_, page_ = page, change_ = settings_.calm ? 10.0f : 0.0f;
    if (page == Page::Main || page == Page::Files || page == Page::Settings) refresh();
}

void App::ask(std::string words, std::function<void()> yes, bool danger) {
    question_ = Question{std::move(words), std::move(yes), danger, question_ ? question_->focus : stage_.focused(), 0};
    stage_.focus(danger ? "ask.no" : question_->yes ? "ask.yes" : "ask.ok");
}
void App::say(std::string words) { ask(std::move(words), {}); }
void App::sayFailure(const Failure& failure) { say(words_(failure.key, {failure.detail})); }

bool App::newTrace() const {
    const std::string trace = report::lastTrace();
    return !trace.empty() && trace != settings_.toldTrace;
}
void App::saveReport() {
    const fs::path file = report::save(settings_);
    if (file.empty()) return say(words_("write_failed", {textOf(userFolder())}));
#ifdef __ANDROID__  // where nobody gets at the folder
    ask(words_("report_done", {textOf(file.filename())}) + "\n" + words_("report_share"), [file] { share(file); });
#else
    if (!inGameMode()) openOutside(textOf(file.parent_path()));  // there the browser of files has nowhere to be seen
    say(words_("report_done", {shortPath(file.parent_path() / "") + "\n" + textOf(file.filename())}));
#endif
}
void App::offerReport(std::string words) {
    settings_.toldTrace = report::lastTrace(), save();
    ask(std::move(words) + "\n" + words_("report_ask"), [this] { saveReport(); });
}

void App::wantsToQuit() {
    if (work_.state().runs && page_ == Page::Working) ask(words_("quit_while_working"), [this] { quit_ = true; }, true);
    else quit_ = true;
}

void App::play(const std::optional<PlaySelection>& version) {
    // Asked again now: only what is there to the last file is started
    if (!version || !install::allThere(version->base.folder) || (version->later && !install::allThere(version->later->folder))) {
        say(words_("not_complete"));
        refresh();
        return;
    }
    play_ = version;
    go(Page::Starting);
}

void App::gameEnded(int code) {
    log::print("the game ended with %d", code);
    settings_.language = loadSettings().language;
    words_.select(languageFor(settings_.language));
    page_ = Page::Main, before_ = Page::Main, change_ = settings_.calm ? 10.0f : kOut;
    refresh();
    stage_.focus("main.play");
    if (code != 0) offerReport(words_("game_broke_off", {std::to_string(code)}));
    else if (newTrace()) offerReport(words_("broke_off_before"));  // Android does not say how a program ended
}
void App::gameFailed(const std::string& why) {
    page_ = before_ = Page::Main, change_ = 10;
    stage_.focus("main.play");
    say(why.empty() ? words_("game_missing") : words_("start_failed", {why}));
}

bool App::resting() const { return settings_.calm && change_ > 1 && !question_ && !work_.state().runs && atOnce_ < 0 && page_ != Page::Starting && !dialog_.isOpen(); }

Rect App::billboard(std::string_view title, float bottom, float width) { return stage_.billboard(title, std::min(width, stage_.width() - 90), 92, bottom, 21); }

int App::buttons(Rect paper, const std::vector<Choice>& all, float height) {
    const float gap = 26;
    float most = (paper.w - gap * static_cast<float>(all.size() - 1)) / static_cast<float>(all.size());
    most = std::min(most, 330.0f);
    float x = paper.x + paper.w - (most + gap) * static_cast<float>(all.size()) + gap;
    int out = -1;
    for (size_t i = 0; i < all.size(); i++, x += most + gap)
        if (stage_.button(all[i].id, all[i].words, {x, paper.y + paper.h - height, most, height}, static_cast<uint32_t>(i) + 3, all[i].look, all[i].enabled)) out = static_cast<int>(i);
    return out;
}

void App::draw(Page page) {
    switch (page) {
        case Page::Main: return mainPage();
        case Page::Files: return filesPage();
        case Page::Version: return versionPage();
        case Page::Browse: return browsePage();
        case Page::Found: return foundPage();
        case Page::Working: return workingPage();
        case Page::Settings: return settingsPage();
        case Page::Update: return updatePage();
        case Page::About: return aboutPage();
        case Page::Thanks: return thanksPage();
        case Page::Notices: return noticesPage();
        case Page::Starting: return startingPage();
    }
}

void App::frame(const Intent& given, float width, float dt) {
    Intent intent = given;
    if (dialog_.isOpen()) intent = {};
    time_ += dt, dt_ = dt;
    const float before = change_;
    change_ += dt;
    if (atOnce_ >= 0) {
        if (intent.any || intent.scroll != 0) atOnce_ = -1, intent = {};
        else if ((atOnce_ -= dt) <= 0) atOnce_ = -1, play(playing_);
    }
    if (work_.state().runs) workRan_ = true;
    else if (workRan_) workRan_ = false, finishWork();
    if (const auto chosen = dialog_.take()) {
        if (forFolder_) settings_.folder = *chosen, save(), go(Page::Settings);
        else lookAt(*chosen);
    }
    if (const auto state = updater_.state(); state.phase == Updater::Phase::Loaded && page_ == Page::Update && !plan_) {
        plan_ = state.plan;
        return;
    }

    constexpr float kCamera[] = {0, 230, 300, 360, 360, 360, -230, 150, -120, -145, -170, 0};
    static_assert(std::size(kCamera) == static_cast<size_t>(Page::Starting) + 1);
    const float goal = kCamera[static_cast<size_t>(page_)];
    if (settings_.calm) camera_ = {goal, 0};
    else camera_.step(goal, dt, 7, 0.8f);
    scene_ = {width, time_, camera_.at, settings_.calm};
    drawScene(paint_, scene_);

    stage_.begin(paint_, intent, width, time_, dt, settings_.calm);
    const bool leaves = change_ < kOut;
    if (leaves) {
        stage_.deaf();
        const float part = change_ / kOut;
        const auto keep = paint_.with(Transform::move(width / 2, 400 + 950 * part * part) * Transform::turn(7 * part * part) * Transform::move(-width / 2, -400));
        draw(before_);
    } else {
        const float part = (change_ - kOut) / kIn;
        if (before < kLands && change_ >= kLands) stage_.kickAll();
        if (question_) stage_.deaf();
        const auto keep = paint_.with(Transform::move(0, part < 1 ? 860 * (dropped(part) - 1) : 0));
        draw(page_);
        stage_.pointer();
    }
    if (!leaves && page_ != Page::Main) dust(paint_, {width / 2, 736}, std::min(860.0f, width * 0.6f), change_ - kLands);
    if (!leaves && page_ == Page::Main) dust(paint_, {width / 2 + std::min(width * 0.265f, 420.0f), 742}, 90, change_ - kLands);
    std::string game = words_("bar_no_game");
    if (playing_) {
        std::string titles = nameOf(playing_->base.version);
        if (playing_->later) titles += " + " + nameOf(playing_->later->version);
        game = words_("bar_game", {titles});
    }
    stage_.bar("ReRun " + update::currentVersion() + "   |   " + game);
    if (question_) question();
    stage_.end();
}

void App::question() {
    Question& q = *question_;
    const float W = stage_.width();
    q.age += dt_;
    paint_.fill(box(0, 0, W, 800), rgb(0x1a1013, 0.55f));
    stage_.cover();
    const float fall = settings_.calm ? 1 : dropped(q.age / 0.4f), w = std::min(760.0f, W - 120);
    Lettering l = Stage::plain(30, kWhite, Align::Middle);
    const std::string words = paint_.wrapped(q.words, w - 110, l);
    const float lines = 1 + static_cast<float>(std::count(words.begin(), words.end(), '\n')), h = lines * 36 + 190, y = 390 - h / 2;
    bool yes = false, no = false;
    {
        const auto keep = paint_.with(Transform::move(0, 700 * (fall - 1)));
        art::chain(paint_, {W / 2 - w * 0.36f, -20}, {W / 2 - w * 0.36f, y + 14}, 15), art::chain(paint_, {W / 2 + w * 0.36f, -20}, {W / 2 + w * 0.36f, y + 14}, 15);
        art::hardShadow(paint_, box(W / 2 - w / 2, y, w, h), {14, 16});
        art::plate(paint_, W / 2 - w / 2, y, w, h, 77, art::kDarkMetal, 10);
        l.edgeWidth = 2.5f;
        paint_.text(words, {W / 2, y + 72}, l);
        const float by = y + h - 102;
        if (q.yes) {
            yes = stage_.button("ask.yes", words_("yes"), {W / 2 - 230, by, 210, 70}, 1, q.danger ? Stage::Look::Danger : Stage::Look::Metal);
            no = stage_.button("ask.no", words_("no"), {W / 2 + 20, by, 210, 70}, 2, Stage::Look::Metal);
        } else no = stage_.button("ask.ok", words_("ok"), {W / 2 - 110, by, 220, 70}, 1, Stage::Look::Metal);
    }
    no |= stage_.backPressed();
    if (!yes && !no) return;
    const Question answered = std::move(q);
    question_.reset();
    if (!answered.focus.empty()) stage_.focus(answered.focus);
    if (yes) answered.yes();
}

// ---------------------------------------------------------------- work on the files

void App::lookAt(const fs::path& source) {
    source_ = source;
    std::error_code error;  // a bad disc is told by the page that reads it
    settings_.lastSource = fs::is_directory(source, error) ? source : source.parent_path();
    save();
    ended_ = {};
    work_.identify(source, settings_.versionsFolder());
    workRan_ = true;
    go(Page::Found);
}

void App::beginWork(Work::Kind kind) {
    if (kind == Work::Kind::Install) work_.install(source_, settings_.versionsFolder());
    else if (kind == Work::Kind::Verify) work_.verify(folderOf(settings_, version_));
    else work_.uninstall(folderOf(settings_, version_));
    workRan_ = true;
    go(Page::Working);
    stage_.focus("work.stop");
}

void App::finishWork() {
    ended_ = work_.state();
    if (question_ && question_->yes) question_.reset();  // "stop?" has nothing to stop any more
    refresh();
    if (ended_.kind == Work::Kind::Identify) {
        version_ = ended_.source.version;
        stage_.focus(ended_.source.status == install::Status::Ok ? "found.install" : "found.other");
    } else stage_.focus("work.next");
}

std::string App::problem(install::Status status, const std::string& file, uint64_t needed) const {
    using install::Status;
    switch (status) {
        case Status::Ok: return "";
        case Status::Unsupported: return words_("source_unsupported");
        case Status::Incomplete: return words_("source_incomplete", {file});
        case Status::BadData: return words_("source_bad", {file});
        case Status::UnsafeDestination: return words_("unsafe_folder");
        case Status::WrongVersion: return words_("wrong_version");
        case Status::NoSpace: return words_("no_space", {sizeText(needed)});
        case Status::Cancelled: return words_("cancelled");
        case Status::OtherGame: return words_("source_other_game");
        case Status::CutShort: return words_("source_cut_short");
        case Status::Packed: return words_("source_packed");
        case Status::IoError: return file.empty() ? words_("source_unreadable") : words_("write_failed", {file});
    }
    return "";
}

void App::beginBrowsing(bool forFolder) {
    forFolder_ = forFolder;
#ifdef __ANDROID__
    if (page_ == Page::Found) go(Page::Files);
    dialog_.open(false, {}, {});
    return;
#endif
    places_ = browsePlaces();
    std::error_code error;
    if (!settings_.lastSource.empty() && fs::is_directory(settings_.lastSource, error)) places_.insert(places_.begin(), {"place_last", "", settings_.lastSource});
    browseTo(forFolder ? (fs::is_directory(settings_.versionsFolder(), error) ? settings_.versionsFolder() : home()) : places_.front().path);
    go(Page::Browse);
    stage_.focus("browse.list");
}

void App::browseTo(const fs::path& folder) {
    const fs::path from = folder_;
    folder_ = folder;
    entries_ = browse(folder, !forFolder_, &readable_);
    if (folder.has_parent_path() && folder.parent_path() != folder) entries_.insert(entries_.begin(), {folder.parent_path(), words_("folder_up"), true, 0});
    // Back out of a folder the choice stays on it
    int at = entries_.size() > 1 && !entries_.empty() && entries_[0].path == folder.parent_path() ? 1 : 0;
    for (size_t i = 0; i < entries_.size(); i++)
        if (i > 0 && entries_[i].path == from) at = static_cast<int>(i);
    stage_.jump("browse.list", at);
}

}  // namespace rerun::launcher

// Every page: what stands on it and where
#include <algorithm>
#include <cmath>

#include "app.h"
#include "assets.h"
#include "core/desktop_entry.h"
#include "core/places.h"
#include "core/process.h"
#include "core/steam.h"
#include "version.h"

namespace fs = std::filesystem;

namespace rerun::launcher {

using namespace ui;
using art::kWhite;
using art::Puff;
using Button = Controls::Button;
using Look = Stage::Look;

namespace {
constexpr Colour kBrown = rgb(0x6b5a3a);
// Words over several lines, from the upper edge; how high they are
float lines(Paint& p, std::string_view words, Vec corner, float width, const Lettering& style) {
    const std::string all = p.wrapped(words, width, style);
    p.text(all, {corner.x + (style.align == Align::Middle ? width / 2 : 0), corner.y + style.size * 0.82f}, style);
    return (1 + static_cast<float>(std::count(all.begin(), all.end(), '\n'))) * style.size * style.leading;
}
}  // namespace

// ---------------------------------------------------------------- the signpost

void App::mainPage() {
    Paint& p = paint_;
    const float W = stage_.width(), logoX = W / 2 - std::min(W * 0.225f, 330.0f), post = std::min(W / 2 + std::min(W * 0.265f, 420.0f), W - 268);  // the tip of the largest sign stays on the screen
    {
        const float breath = settings_.calm ? 0 : std::sin(time_ * 1.7f), width = 540, height = width * logo_.height / logo_.width;
        const auto keep = p.with(Transform::move(logoX, 318 + 4 * breath) * Transform::turn(0.7f * breath) * Transform::scale(1 + 0.008f * breath, 1 - 0.008f * breath));
        p.picture(logo_, {-width / 2, -height / 2}, width, height);
    }
    p.fill(ellipse({post + 60, 738}, 130, 12), art::kBlack.faded(0.35f));
    art::shaded(p, rough(box(post - 17, 70, 36, 672), 4, 12), art::kDarkWood, {-10, 0});
    const Puff stones[] = {{post - 44, 744, 22}, {post + 46, 746, 25}, {post, 752, 30}};
    art::cloud(p, stones, 5, {rgb(0xb08a63), rgb(0x7d5c3d)});

    const bool ready = playing_.has_value();
    const struct {
        const char *id, *words;
    } signs[] = {{"main.play", ready ? "play" : "install"}, {"main.files", "game_files"}, {"main.settings", "settings"}, {"main.about", "about"}, {"main.quit", "quit"}};
    int chosen = -1;
    // The chosen one hangs in front of the others
    for (const bool front : {false, true}) {
        float y = 100;
        for (int i = 0; i < 5; i++) {
            const float h = i ? 90 : 132, w = i ? 380 - 14 * static_cast<float>(i % 2) : 452;
            const bool on = stage_.focused() == signs[i].id;
            if (on == front && stage_.sign(signs[i].id, words_(signs[i].words), {post - w / 2, y, w, h}, i % 2 == 1, static_cast<uint32_t>(i), i == 0)) chosen = i;
            y += h + 17;
        }
    }
    const Updater::State update = shownUpdate_ ? *shownUpdate_ : updater_.state();
    if (atOnce_ >= 0) {
        const std::string words = words_("starts_at_once", {std::to_string(static_cast<int>(std::ceil(atOnce_)))});
        const Rect at{logoX - 260, 628, 520, 62};
        art::plate(p, at.x, at.y, at.w, at.h, 5, art::kDarkMetal, 5);
        p.fill(box(at.x + 24, at.y + at.h - 16, (at.w - 48) * atOnce_ / 3, 5), art::kYellow);
        const Lettering l = p.fitted(words, at.w - 60, Stage::plain(24, art::kWhite, Align::Middle));
        p.text(words, {at.x + at.w / 2, at.y + 34}, l);
    } else if (update.phase == Updater::Phase::There && update.version != settings_.passedVersion && !work_.state().runs) {
        stage_.aside("main.new");
        if (stage_.button("main.new", words_("new_version", {update.version}), {logoX - 190, 624, 380, 74}, 9, Look::Danger)) go(Page::Update), stage_.focus("update.now");
    }
    stage_.hints({{Button::Move, words_(stage_.controls().family() == input::Family::Keyboard ? "hint_point" : "hint_move")}, {Button::Accept, words_("hint_choose")}});
    switch (chosen) {
        case 0:
            if (ready) play(playing_);
            else beginBrowsing(false);
            break;
        case 1: go(Page::Files), stage_.focus("files.install"); break;
        case 2: go(Page::Settings), stage_.focus("set.language"); break;
        case 3: go(Page::About), stage_.focus("about.thanks"); break;
        case 4: wantsToQuit(); break;
        default: break;
    }
}

// ---------------------------------------------------------------- the game's files

void App::filesPage() {
    using install::Version;
    const Rect paper = billboard(words_("game_files"));
    Paint& p = paint_;
    const auto all = install::versions();
    const bool extras = playing_ && (playing_->later || has(playing_->base.version, Content::NewWeapons));
    float y = paper.y;
    if (!playing_) y += lines(p, words_(installed_.empty() ? "files_none" : "files_some"), {paper.x, y}, paper.w, Stage::plain(26));
    else {
        std::string summary = words_("content_original");
        if (extras) summary += " + " + words_("content_boss_bash") + " + " + words_("content_new_weapons");
        const Lettering style = p.fitted(summary, paper.w, Stage::plain(26));
        p.text(summary, {paper.x, y + 22}, style);
        y += 30;
    }
    y += 4 + lines(p, words_("files_recommended"), {paper.x, y + 4}, paper.w, Stage::plain(26, art::kRed.light));
    y += 14;
    const float room = paper.y + paper.h - 92 - 84 - y, high = std::min(60.0f, room / static_cast<float>(all.size()));
    Version shown = Version::Unknown;
    for (const Version version : all) {
        const std::string id = "files." + std::string(install::versionId(version));
        const auto found = std::find_if(installed_.begin(), installed_.end(), [&](const InstalledVersion& i) { return i.version == version; });
        const char* state = found == installed_.end() ? "state_absent" : !found->complete ? "state_unfinished" : !canPlay(version) ? "state_waits" : playing_ && playing_->base.version == version ? "state_plays" : "state_ready";
        if (stage_.row(id, nameOf(version), words_(state), {paper.x, y, paper.w, high}, true, true)) version_ = version, go(Page::Version), stage_.focus(found != installed_.end() && playing_ && playing_->base.version == version ? "version.verify" : "version.first");
        if (stage_.focused() == id) shown = version;
        y += high;
    }
    if (shown != Version::Unknown && !(playing_ && playing_->base.version == shown)) {  // what the playing one has stands above already
        std::string words = words_("content_original");
        if (has(shown, Content::BossBash)) words += " + " + words_("content_boss_bash");
        if (has(shown, Content::NewWeapons)) words += "\n+ " + words_("content_new_weapons");
        lines(p, words, {paper.x + 10, y + 12}, paper.w - 20, Stage::plain(23, kBrown));
    }
    std::vector<Choice> actions{{"files.back", words_("back")}, {"files.install", words_("files_install"), Look::Metal}};
#ifdef __ANDROID__
    actions.push_back({"files.hd", words_("files_hd_folder"), Look::Metal});
#endif
    switch (buttons(paper, actions)) {
        case 0: go(Page::Main), stage_.focus("main.files"); break;
        case 1: beginBrowsing(false); break;
        case 2: dialog_.open(true, {}, {}); break;
        default: break;
    }
    stage_.hints({{Button::Accept, words_("hint_choose")}, {Button::Back, words_("hint_back")}});
    if (!question_ && stage_.backPressed()) go(Page::Main), stage_.focus("main.files");
}

void App::versionPage() {
    using install::Version;
    const Rect paper = billboard(nameOf(version_));
    Paint& p = paint_;
    const auto found = std::find_if(installed_.begin(), installed_.end(), [&](const InstalledVersion& i) { return i.version == version_; });
    const bool there = found != installed_.end(), complete = there && found->complete;
    const bool chosen = complete && playing_ && playing_->base.version == version_;
    float y = paper.y + 24, width = 0;
    stage_.tag(words_(!there ? "state_absent" : !complete ? "state_unfinished" : !canPlay(version_) ? "state_waits" : chosen ? "state_plays" : "state_ready"), {paper.x, y}, 44, complete ? art::kGreen : there ? art::kRed : art::kDarkMetal, &width);
    y += 48;
    for (const auto& [content, key] : {std::pair{Content::Original, "content_original"}, std::pair{Content::BossBash, "content_boss_bash"}, std::pair{Content::NewWeapons, "content_new_weapons"}}) {
        const bool in = has(version_, content);
        const Vec at{paper.x + 22, y + 14};
        // A tick or a cross, as with a thick brush
        if (in) {
            const Vec tick[] = {at + Vec{-14, 0}, at + Vec{-3, 12}, at + Vec{17, -15}};
            p.line(tick, 15, art::kBlack), p.line(tick, 8, art::kGreen.light);
        } else {
            const Vec a[] = {at + Vec{-11, -11}, at + Vec{11, 11}}, b[] = {at + Vec{11, -11}, at + Vec{-11, 11}};
            p.line(a, 14, art::kBlack), p.line(b, 14, art::kBlack), p.line(a, 7, art::kRed.light), p.line(b, 7, art::kRed.light);
        }
        y += 14 + lines(p, words_(key), {paper.x + 58, y}, paper.w - 60, Stage::plain(28, in ? art::kBlack : rgb(0x8a7c5e)));
    }
    if (!has(version_, Content::BossBash)) y += 6 + lines(p, words_("content_other_edition"), {paper.x, y + 6}, paper.w, Stage::plain(23, kBrown));
    if (!there && !canPlay(version_)) lines(p, words_("plays_later"), {paper.x, y + 8}, paper.w, Stage::plain(25, art::kRed.light));
    if (there) lines(p, words_("installed_at", {shortPath(found->folder)}), {paper.x, y + 8}, paper.w, Stage::plain(21, kBrown));
    const auto away = [&] { go(Page::Files), stage_.focus("files." + std::string(install::versionId(version_))); };
    if (!there) {
        const int pressed = buttons(paper, {{"version.back", words_("back")}, {"version.first", words_("install"), Look::Metal}});
        if (pressed == 0) away();
        if (pressed == 1) beginBrowsing(false);
    } else {
        std::vector<Choice> all{{"version.remove", words_("version_remove"), Look::Danger}, {"version.verify", words_("version_verify"), Look::Metal, complete}};
        if (complete) all.push_back({"version.first", words_("version_play"), Look::Wood, !chosen && canPlay(version_)});
        else all.push_back({"version.first", words_("version_continue"), Look::Wood});
        switch (buttons(paper, all)) {
            case 0: ask(words_("remove_question", {nameOf(version_)}), [this] { beginWork(Work::Kind::Uninstall); }, true); break;
            case 1: beginWork(Work::Kind::Verify); break;
            case 2:
                if (complete) settings_.plays = install::versionId(version_), save(), refresh(), stage_.focus("version.verify");
                else beginBrowsing(false);
                break;
            default: break;
        }
    }
    stage_.hints({{Button::Accept, words_("hint_choose")}, {Button::Back, words_("hint_back")}});
    if (!question_ && stage_.backPressed()) away();
}

// ---------------------------------------------------------------- choosing a file or folder

void App::browsePage() {
    const Rect paper = billboard(words_(forFolder_ ? "choose_folder" : "choose_source"));
    Paint& p = paint_;
    const Lettering path = Stage::plain(23, kBrown);
    std::string where = shortPath(folder_);
    // The end of a long path says more than its beginning
    if (p.width(where, path) > paper.w) {
        while (where.size() > 8 && p.width("\u2026" + where, path) > paper.w) where.erase(0, 1);
        while (!where.empty() && (static_cast<unsigned char>(where[0]) & 0xC0) == 0x80) where.erase(0, 1);
        where = "\u2026" + where;
    }
    p.text(where, {paper.x, paper.y + 20}, path);
    const float top = paper.y + 36, bottom = paper.y + paper.h - 90, side = std::min(250.0f, paper.w * 0.27f);
    float y = top;
    const fs::path* to = nullptr;
    fs::path next;
    for (size_t i = 0; i < places_.size() && y + 46 <= bottom; i++, y += 48)
        if (stage_.row("browse.place" + std::to_string(i), places_[i].key.empty() ? places_[i].name : words_(places_[i].key), "", {paper.x - 14, y, side, 46})) next = places_[i].path, to = &next;
    // Leave room for the pointing glove and its spring to the left of the file list.
    const float start = side + 78;
    const Rect inside{paper.x + start, top, paper.w - start, bottom - top};
    const auto picked = stage_.list("browse.list", static_cast<int>(entries_.size()), 50, inside, [&](int i, Rect at, bool) {
        const BrowseEntry& e = entries_[static_cast<size_t>(i)];
        const float middle = at.y + at.h / 2;
        const bool up = i == 0 && e.path == folder_.parent_path();
        if (e.folder) {
            const Vec folder[] = {{at.x + 16, middle - 13}, {at.x + 30, middle - 14}, {at.x + 35, middle - 8}, {at.x + 52, middle - 8}, {at.x + 51, middle + 14}, {at.x + 17, middle + 14}};
            art::shaded(p, folder, up ? art::kMetal : art::kGold, {-2, -5}, 3);
        } else {
            const auto keep = p.with(Transform::move(at.x + 34, middle) * Transform::scale(0.34f, 0.34f));
            art::disc(p, 20);
        }
        float right = at.x + at.w - 14;
        if (!e.folder) {
            const std::string size = sizeText(e.bytes);
            p.text(size, {right, middle + 8}, Stage::plain(21, kBrown, Align::Right));
            right -= p.width(size, Stage::plain(21)) + 16;
        }
        const Lettering l = p.fitted(e.name, right - at.x - 66, Stage::plain(25));
        p.text(e.name, {at.x + 66, middle + p.capHeight(l) / 2}, l);
    });
    const bool nothing = entries_.empty() || (entries_.size() == 1 && entries_[0].path == folder_.parent_path());
    if (nothing || !readable_) lines(p, words_(!readable_ ? "folder_closed" : forFolder_ ? "folder_empty_folders" : "folder_empty"), {inside.x + 20, inside.y + 70}, inside.w - 40, Stage::plain(25, kBrown));
    bool uses = stage_.intent().more && !question_ && page_ == Page::Browse;
    std::vector<Choice> all{{"browse.use", words_("use_folder"), Look::Metal, readable_}};
    if (SystemDialog::possible()) all.insert(all.begin(), {"browse.system", words_("system_chooser")});
    const int pressed = buttons(paper, all, 70);
    if (pressed >= 0 && all[static_cast<size_t>(pressed)].id == "browse.system") dialog_.open(forFolder_, words_(forFolder_ ? "choose_folder" : "choose_source"), folder_);
    else if (pressed >= 0) uses = true;
    if (picked.chosen >= 0) {
        const BrowseEntry& e = entries_[static_cast<size_t>(picked.chosen)];
        next = e.path;
        if (e.folder) to = &next;
        else lookAt(next);
    }
    if (uses) {
        if (forFolder_) settings_.folder = folder_, save(), go(Page::Settings), stage_.focus("set.folder");
        else lookAt(folder_);
    } else if (to) browseTo(next), stage_.focus("browse.list");
    stage_.hints({{Button::More, words_("hint_use_folder")}, {Button::Accept, words_("hint_choose")}, {Button::Back, words_("hint_back")}});
    if (!question_ && stage_.backPressed()) {
        if (forFolder_) go(Page::Settings), stage_.focus("set.folder");
        else go(Page::Files), stage_.focus("files.install");
    }
}

void App::foundPage() {
    using install::Status;
    const Work::State state = shownWork_ ? *shownWork_ : ended_;
    const bool looks = state.kind == Work::Kind::None, ok = !looks && state.source.status == Status::Ok;
    const Rect paper = billboard(words_(looks ? "looking_for" : ok ? "found" : "not_found"), 660, 940);
    Paint& p = paint_;
    if (looks) {
        const auto keep = p.with(Transform::move(paper.x + paper.w / 2, paper.y + 150) * Transform::scale(1.7f, 1.7f));
        art::wheel(p, settings_.calm ? 0 : time_ * 400);
        p.text(words_("looking"), {0, 110}, Stage::plain(20, art::kBlack, Align::Middle));
        stage_.hints({{Button::Back, words_("hint_back")}});
    } else if (ok) {
        {
            const auto keep = p.with(Transform::move(paper.x + paper.w - 100, paper.y + 92) * Transform::turn(8) * Transform::scale(1.7f, 1.7f));
            art::disc(p, settings_.calm ? 20 : time_ * 90, {rgb(0xd7d5e0), rgb(0xf26fb0)});
        }
        const std::string name = nameOf(state.source.version);
        const Lettering l = p.fitted(name, paper.w - 230, Stage::loud(54, art::kYellow, 6));
        p.text(name, {paper.x + 4, paper.y + 62}, l);
        float y = paper.y + 100;
        y += 6 + lines(p, words_("found_room", {sizeText(state.source.bytes), sizeText(state.room)}), {paper.x, y}, paper.w - 210, Stage::plain(27));
        y += 6 + lines(p, words_("found_to", {shortPath(folderOf(settings_, state.source.version))}), {paper.x, y}, paper.w - (y < paper.y + 180 ? 210.0f : 0), Stage::plain(23, kBrown));
        const auto found = std::find_if(installed_.begin(), installed_.end(), [&](const InstalledVersion& i) { return i.version == state.source.version; });
        if (found != installed_.end() && found->complete) y += lines(p, words_("found_there"), {paper.x, y + 4}, paper.w, Stage::plain(25));
        if (!canPlay(state.source.version)) y += lines(p, words_("plays_later"), {paper.x, y + 4}, paper.w, Stage::plain(25, art::kRed.light));
        std::string more;
        if (has(state.source.version, Content::BossBash)) more = words_("content_boss_bash") + "\n" + words_("content_new_weapons");
        if (!more.empty()) lines(p, more, {paper.x, y + 10}, paper.w, Stage::plain(24, art::kGreen.dark));
    } else lines(p, problem(state.source.status, state.source.file, 0), {paper.x, paper.y + 40}, paper.w, Stage::plain(29));
    if (!looks) {
        std::vector<Choice> all{{"found.other", words_("another")}};
        if (ok) all.push_back({"found.install", words_("install"), Look::Metal});
        const int pressed = buttons(paper, all);
        if (pressed == 0) beginBrowsing(false);
        else if (pressed == 1) beginWork(Work::Kind::Install);
        stage_.hints({{Button::Accept, words_("hint_choose")}, {Button::Back, words_("hint_back")}});
    }
    if (!question_ && stage_.backPressed()) work_.cancel(), beginBrowsing(false);
}

// ---------------------------------------------------------------- work, and how it went

void App::workingPage() {
    using install::Status;
    using Kind = Work::Kind;
    Work::State state = shownWork_ ? *shownWork_ : work_.state();
    Paint& p = paint_;
    const bool runs = state.runs || (!shownWork_ && workRan_);
    if (runs) {
        const Rect paper = billboard(words_(state.kind == Kind::Install ? "installing" : state.kind == Kind::Verify ? "verifying" : "removing"), 660, 980);
        const float part = state.total ? static_cast<float>(static_cast<double>(state.done) / static_cast<double>(state.total)) : 0;
        const std::string percent = std::to_string(static_cast<int>(part * 100)) + " %";
        p.text(percent, {paper.x + paper.w / 2, paper.y + 92}, Stage::loud(96, art::kYellow, 8, Align::Middle));
        stage_.progress({paper.x + 10, paper.y + 146, paper.w - 20, 62}, part);
        const bool checks = state.phase == install::Progress::Phase::Checking && state.kind == Kind::Install;
        if (state.total) p.text(checks ? words_("work_checking") : words_("work_part", {sizeText(state.done), sizeText(state.total)}), {paper.x + paper.w / 2, paper.y + 262}, Stage::plain(28, art::kBlack, Align::Middle));
        p.text(state.file, {paper.x + paper.w / 2, paper.y + 302}, p.fitted(state.file, paper.w, Stage::plain(22, kBrown, Align::Middle)));
        const bool stops = buttons(paper, {{"work.stop", words_("stop")}}) == 0;
        stage_.hints({{Button::Back, words_("hint_stop")}});
        if (!question_ && (stops || stage_.backPressed())) ask(words_("stop_question"), [this] { work_.cancel(); });
        return;
    }
    if (!shownWork_) state = ended_;
    const Status status = state.result.status;
    const bool ok = status == Status::Ok, stopped = status == Status::Cancelled, damaged = state.kind == Kind::Verify && !state.result.damaged.empty();
    const Rect paper = billboard(words_(ok ? "done" : stopped ? "stopped" : "went_wrong"), 660, 940);
    const Vec at{paper.x + 130, paper.y + 150};
    if (ok) {
        const float turn = settings_.calm ? 0 : time_ * 14, size = settings_.calm ? 112 : 112 + 5 * std::sin(time_ * 9);
        art::burst(p, at, size, 12, turn, 6, {art::kYellow, rgb(0xff8a00)}, 5);
        const Vec tick[] = {at + Vec{-34, 2}, at + Vec{-8, 28}, at + Vec{42, -34}};
        p.line(tick, 30, art::kBlack), p.line(tick, 19, art::kGreen.light);
    } else {
        const Puff smoke[] = {{at.x - 52, at.y + 26, 40}, {at.x + 48, at.y + 30, 44}, {at.x - 24, at.y - 20, 50}, {at.x + 34, at.y - 24, 42}, {at.x, at.y + 34, 46}};
        art::cloud(p, smoke, 5);
        const auto keep = p.with(Transform::move(at.x, at.y) * Transform::turn(-24) * Transform::scale(1.1f, 1.1f));
        if (stopped) art::wheel(p, 10);
        else art::wrench(p);
    }
    const std::string name = nameOf(version_);
    std::string words;
    if (ok) words = words_(state.kind == Kind::Install ? "install_done" : state.kind == Kind::Verify ? "verify_done" : "remove_done", {name});
    else if (stopped) words = words_(state.kind == Kind::Install ? "install_stopped" : state.kind == Kind::Verify ? "verify_stopped" : "remove_stopped");
    else if (damaged) words = words_("verify_damaged", {std::to_string(state.result.damaged.size())});
    else words = problem(status, state.result.file, state.result.bytesNeeded);
    lines(p, words, {paper.x + 280, paper.y + 88}, paper.w - 290, Stage::plain(31));
    const bool playable = ok && state.kind == Kind::Install && canPlay(version_);
    const auto away = [&] { go(Page::Files), stage_.focus("files.install"); };
    if (playable) {
        const int pressed = buttons(paper, {{"work.back", words_("back")}, {"work.next", words_("play"), Look::Metal}}, 80);
        if (pressed == 0) away();
        if (pressed == 1) play(playing_);
    } else if (damaged) {
        const int pressed = buttons(paper, {{"work.back", words_("back")}, {"work.next", words_("version_repair"), Look::Metal}});
        if (pressed == 0) away();
        if (pressed == 1) beginBrowsing(false);
    } else if (buttons(paper, {{"work.next", words_("ok"), Look::Metal}}) == 0) away();
    stage_.hints({{Button::Accept, words_("hint_choose")}, {Button::Back, words_("hint_back")}});
    if (!question_ && stage_.backPressed()) away();
}

// ---------------------------------------------------------------- settings

void App::settingsPage() {
    const Rect paper = billboard(words_("settings"));
    Paint& p = paint_;
    const int count = 7 + (steamThere_ || steamAdded_ ? 1 : 0) + (desktop::possible() ? 1 : 0) + (inGameMode() ? 0 : 1);
    const float high = std::min(58.0f, (paper.h - 74) / static_cast<float>(count));
    float y = paper.y - 6;
    std::string help;
    const auto next = [&](const char* id, const char* helps) {
        const Rect at{paper.x, y, paper.w, high};
        y += high;
        if (stage_.focused() == id) help = helps;
        return at;
    };
    const std::string on = words_("on"), off = words_("off");
    std::vector<std::string> names;
    int language = 0;
    for (const Language& one : languages()) {
        if (one.tag == words_.tag()) language = static_cast<int>(names.size());
        names.push_back(one.name);
    }
    if (stage_.choice("set.language", words_("set_language"), names, language, next("set.language", "set_language_help"))) {
        settings_.language = languages()[static_cast<size_t>(language)].tag;
        words_.select(settings_.language), save();
    }
    std::vector<std::string> editions{words_("set_auto")}, ids{""};
    int current = 0;
    for (const auto& one : installed_) {
        if (!one.complete || !canPlay(one.version)) continue;
        ids.emplace_back(install::versionId(one.version));
        if (settings_.plays == ids.back()) current = static_cast<int>(editions.size());
        editions.push_back(nameOf(one.version));
    }
    if (stage_.choice("set.base", words_("set_base"), editions, current, next("set.base", "set_base_help"))) {
        settings_.plays = ids[static_cast<size_t>(current)];
        save();
        playing_ = versionToPlay(settings_, installed_);
    }
    if (stage_.toggle("set.updates", words_("set_updates"), settings_.looksForUpdates, on, off, next("set.updates", "set_updates_help"))) save();
    if (stage_.row("set.look", words_("set_look_now"), "", next("set.look", "set_look_now_help"), true, true)) {
        if (update::checksAllowed() && updater_.state().phase != Updater::Phase::Looking) updater_.look();
        go(Page::Update), stage_.focus("update.now");
    }
    if (stage_.toggle("set.once", words_("set_at_once"), settings_.startsAtOnce, on, off, next("set.once", "set_at_once_help"))) save();
    if (!inGameMode() && stage_.toggle("set.whole", words_("set_whole_screen"), settings_.wholeScreen, on, off, next("set.whole", "set_whole_screen_help"))) save();
    if (stage_.toggle("set.calm", words_("set_calm"), settings_.calm, on, off, next("set.calm", "set_calm_help"))) save();
#ifndef __ANDROID__
    if (stage_.row("set.folder", words_("set_folder"), shortPath(settings_.versionsFolder()), next("set.folder", "set_folder_help"), true, true)) beginBrowsing(true);
    try {
        if (steamThere_ || steamAdded_)
            if (stage_.row("set.steam", words_("set_steam"), steamAdded_ ? words_("is_added") : "", next("set.steam", "set_steam_help"), true, !steamAdded_))
                if (const auto steam = steam::find()) {
                    steam::add(*steam, launcherProgram(), {asset("steam/grid.png"), asset("steam/wide.png"), asset("steam/hero.png"), asset("logo.png"), asset("icon/256.png")});
                    refresh(), say(words_("steam_done"));
                }
        if (desktop::possible() && stage_.row("set.desktop", words_("set_desktop"), desktopAdded_ ? words_("is_added") : "", next("set.desktop", "set_desktop_help"), true, !desktopAdded_)) {
            if (desktopAdded_) desktop::remove();
            else desktop::add(launcherProgram(), {{256, asset("icon/256.png")}, {64, asset("icon/64.png")}});
            refresh();
            if (desktopAdded_) say(words_("desktop_done"));
        }
    } catch (const Failure& failure) {
        sayFailure(failure);
    }
#endif
    if (!help.empty()) lines(p, words_(help), {paper.x + 10, paper.y + paper.h - 58}, paper.w - 20, Stage::plain(23, kBrown));
    stage_.hints({{Button::Change, words_("hint_change")}, {Button::Accept, words_("hint_choose")}, {Button::Back, words_("hint_back")}});
    if (!question_ && stage_.backPressed()) go(Page::Main), stage_.focus("main.settings");
}

// ---------------------------------------------------------------- a new version

void App::updatePage() {
    using Phase = Updater::Phase;
    const Updater::State state = shownUpdate_ ? *shownUpdate_ : updater_.state();
    const Rect paper = billboard(words_("update"), 700, 1000);
    Paint& p = paint_;
    const auto away = [&] { go(Page::Main), stage_.focus("main.play"); };
    std::string words;
    if (state.phase == Phase::Idle) words = words_(update::checksAllowed() ? "update_no_info" : kPublished ? "update_not_package" : "net_not_yet");
    else if (state.phase == Phase::None) words = words_("update_none");
    else if (state.phase == Phase::Failed) words = words_(state.key, {state.detail});
    if (!words.empty()) {
        lines(p, words, {paper.x, paper.y + 60}, paper.w, Stage::plain(31));
        const int pressed = buttons(paper, {{"update.page", words_("update_page")}, {"update.now", words_("ok"), Look::Metal}});
        if (pressed == 0) openOutside(update::kReleasesPage);
        if (pressed == 1) away();
    } else if (state.phase == Phase::Looking) {
        const auto keep = p.with(Transform::move(paper.x + paper.w / 2, paper.y + 150) * Transform::scale(1.7f, 1.7f));
        art::wheel(p, settings_.calm ? 0 : time_ * 400);
        p.text(words_("update_looking"), {0, 110}, Stage::plain(20, art::kBlack, Align::Middle));
    } else if (state.phase == Phase::There) {
        float y = paper.y + 2;
        y += 10 + lines(p, words_("update_there", {state.version, update::currentVersion()}), {paper.x, y}, paper.w, Stage::plain(29, art::kRed.light));
        std::string notes = state.notes;
        if (!state.canReplace) notes = words_(state.whyNot) + "\n\n" + notes;
        stage_.reading("update.notes", notes, {paper.x, y, paper.w, paper.y + paper.h - 96 - y}, Stage::plain(25));
        const int pressed = buttons(paper, {{"update.skip", words_("update_skip")}, {"update.later", words_("update_later")}, {"update.now", words_(state.canReplace ? "update_now" : "update_page"), Look::Metal}});
        if (pressed == 0) settings_.passedVersion = state.version, save(), away();
        if (pressed == 1) away();
        if (pressed == 2) {
            if (state.canReplace) updater_.load(), stage_.focus("update.stop");
            else openOutside(state.page.empty() ? update::kReleasesPage : state.page);
        }
    } else {
        const float part = state.total ? static_cast<float>(static_cast<double>(state.done) / static_cast<double>(state.total)) : 0;
        p.text(words_("update_loading", {state.version}), {paper.x + paper.w / 2, paper.y + 70}, Stage::loud(46, art::kYellow, 5.5f, Align::Middle));
        stage_.progress({paper.x + 10, paper.y + 146, paper.w - 20, 62}, part);
        if (state.total) p.text(words_("work_part", {sizeText(state.done), sizeText(state.total)}), {paper.x + paper.w / 2, paper.y + 262}, Stage::plain(28, art::kBlack, Align::Middle));
        p.text(words_("update_restart"), {paper.x + paper.w / 2, paper.y + 306}, Stage::plain(23, kBrown, Align::Middle));
        if (buttons(paper, {{"update.stop", words_("stop")}}) == 0) updater_.cancel(), stage_.focus("update.now");
    }
    stage_.hints({{Button::Accept, words_("hint_choose")}, {Button::Back, words_("hint_back")}});
    if (!question_ && stage_.backPressed()) {
        if (state.phase == Phase::Loading || state.phase == Phase::Looking) updater_.cancel();
        away();
    }
}

// ---------------------------------------------------------------- about, and what others have made

void App::aboutPage() {
    const Rect paper = billboard(words_("about"));
    Paint& p = paint_;
    const float width = 230, side = paper.w - width - 30;
    p.picture(logo_, {paper.x + side + 30, paper.y + 4}, width, width * logo_.height / logo_.width);
    float y = paper.y + 8;
    const std::string version = words_("about_version", {update::currentVersion()});
    p.text("RERUN", {paper.x, y + 48}, Stage::loud(62, art::kYellow, 6));
    y += 66;
    y += 16 + lines(p, version + (*kCommit ? "  (" + std::string(kCommit) + ", " + kBuildDate + ")" : ""), {paper.x, y}, side, Stage::plain(24, kBrown));
    y += 14 + lines(p, words_("about_text"), {paper.x, y}, side, Stage::plain(28));
    y = std::max(y, paper.y + 14 + width * logo_.height / logo_.width);
    lines(p, words_("about_owners"), {paper.x, y}, paper.w, Stage::plain(24, kBrown));
#ifdef __ANDROID__
    switch (buttons(paper, {{"about.report", words_("about_report")}, {"about.page", words_("about_page")}, {"about.thanks", words_("about_thanks"), Look::Metal}})) {
        case 0: saveReport(); break;
        case 1: openOutside("https://github.com/FridiNaTor1/ReRun"); break;
        case 2: go(Page::Thanks), stage_.focus("thanks.notices"); break;
        default: break;
    }
#else
    switch (buttons(paper, {{"about.report", words_("about_report")}, {"about.saves", words_("about_saves")}, {"about.page", words_("about_page")}, {"about.thanks", words_("about_thanks"), Look::Metal}})) {
        case 0: saveReport(); break;
        case 1: openOutside(textOf(userFolder())); break;
        case 2: openOutside("https://github.com/FridiNaTor1/ReRun"); break;
        case 3: go(Page::Thanks), stage_.focus("thanks.notices"); break;
        default: break;
    }
#endif
    stage_.hints({{Button::Accept, words_("hint_choose")}, {Button::Back, words_("hint_back")}});
    if (!question_ && stage_.backPressed()) go(Page::Main), stage_.focus("main.about");
}

void App::thanksPage() {
    const Rect paper = billboard(words_("about_thanks"));
    Paint& p = paint_;
    // Who, and what of theirs is in here
    constexpr const char* kThanks[][2] = {
        {"Pseudo Interactive", "thanks_game"}, {"Finish Line Games", "thanks_hd"}, {"Kenney", "thanks_buttons"},
        {"Astigmatic, Ek Type, artakana, Woowa Brothers", "thanks_letters"}, {"Sam Lantinga, SDL", "thanks_sdl"}, {"Sean Barrett", "thanks_stb"},
    };
    const float gap = 34, wide = (paper.w - gap) / 2, tall = (paper.h - 84) / 3;
    for (size_t i = 0; i < std::size(kThanks); i++) {
        const Vec corner = {paper.x + (i % 2 ? wide + gap : 0), paper.y + 6 + static_cast<float>(i / 2) * tall};
        p.text(kThanks[i][0], {corner.x, corner.y + 28}, p.fitted(kThanks[i][0], wide, Stage::plain(32)));
        lines(p, words_(kThanks[i][1]), {corner.x, corner.y + 38}, wide, Stage::plain(23, kBrown));
    }
    if (buttons(paper, {{"thanks.notices", words_("notices"), Look::Metal}}) == 0) go(Page::Notices), stage_.focus("notices.text");
    stage_.hints({{Button::Accept, words_("hint_choose")}, {Button::Back, words_("hint_back")}});
    if (!question_ && stage_.backPressed()) go(Page::About), stage_.focus("about.thanks");
}

void App::noticesPage() {
    const Rect paper = billboard(words_("notices"));
    if (notices_.empty()) {
        // Without the marks of its headings and links
        const auto file = asset("notices.md");
        for (size_t i = 0; i < file.size(); i++) {
            const char c = static_cast<char>(file[i]), then = i + 1 < file.size() ? static_cast<char>(file[i + 1]) : '\n';
            if (c == '\n' && then == ' ') notices_ += ' ', i += 2;  // the line goes on
            else if (c != '#' && c != '*' && c != '`') notices_ += c;
        }
    }
    stage_.reading("notices.text", notices_, paper, Stage::plain(23));
    stage_.hints({{Button::Move, words_("hint_move")}, {Button::Back, words_("hint_back")}});
    if (!question_ && stage_.backPressed()) go(Page::Thanks), stage_.focus("thanks.notices");
}

void App::startingPage() {
    Paint& p = paint_;
    const float W = stage_.width(), t = settings_.calm ? 0.3f : time_;
    const auto keep = p.with(Transform::move(W / 2, 380));
    art::burst(p, {0, 0}, 330 + 8 * std::sin(t * 13), 17, t * 11, 14, {art::kYellow, rgb(0xff8a00)}, 7);
    const Puff smoke[] = {{-260, 170, 44 + 6 * std::sin(t * 9)}, {-196, 196, 52 + 6 * std::sin(t * 11)}, {-318, 204, 34 + 5 * std::sin(t * 8)}};
    art::cloud(p, smoke, 5);
    {
        const auto turned = p.with(Transform::move(-120, 148 + 4 * std::sin(t * 31)) * Transform::scale(1.35f, 1.35f));
        art::wheel(p, t * 900);
    }
    Lettering l = Stage::loud(104, kWhite, 10, Align::Middle);
    l.crooked = 1, l.drop = {6, 8};
    l = p.fitted(words_("starting"), 720, l);
    const auto turned = p.with(Transform::turn(-5 + 1.5f * std::sin(t * 7)));
    p.text(words_("starting"), {0, 20}, l);
}

// ---------------------------------------------------------------- pictures of the pages

const std::vector<std::string>& App::pageNames() {
    static const std::vector<std::string> all{"main", "main-new", "main-at-once", "files", "version", "browse", "folder", "found", "not-found", "not-found-game", "not-found-cut", "not-found-packed", "installing", "done", "damaged", "settings", "update", "update-loading", "about", "thanks", "notices", "question", "message", "report", "report-share", "broke-off", "starting"};
    return all;
}

void App::pretend(const std::string& language, bool calm) {
    if (!language.empty()) words_.select(language);
    settings_.calm = calm;
}

void App::walk(const std::string& name) {
    const Page from = page_;
    const Spring camera = camera_;
    show(name);
    if (page_ != from) before_ = from, change_ = 0;
    camera_ = camera;
}

void App::show(const std::string& name) {
    using install::Version;
    change_ = 10, camera_ = {};
    installed_ = {{Version::XboxUsa, folderOf(settings_, Version::XboxUsa), true}, {Version::XboxEur, folderOf(settings_, Version::XboxEur), false}};
    playing_ = PlaySelection{installed_[0]}, version_ = Version::XboxUsa;
    steamThere_ = true;
    Work::State work;
    work.source = {install::Status::Ok, Version::XboxUsa, 453'262'786, ""}, work.room = 128'000'000'000;
    Updater::State update;
    update.phase = Updater::Phase::There, update.version = "0.2.0", update.canReplace = true, update.notes = "- The first thing that is new\n- Another one, which needs a few more words so that the line has to be broken somewhere\n- And one that repairs something";
    const auto on = [this](Page page, const char* focus) { page_ = before_ = page, stage_.focus(focus); };
    if (name == "main") on(Page::Main, "main.play");
    else if (name == "main-new") shownUpdate_ = update, on(Page::Main, "main.files");
    else if (name == "main-at-once") atOnce_ = 2.4f, on(Page::Main, "main.play");
    else if (name == "files") on(Page::Files, "files.xbox-usa");
    else if (name == "version") on(Page::Version, "version.verify");
    else if (name == "browse") beginBrowsing(false), on(Page::Browse, "browse.list");
    else if (name == "folder") beginBrowsing(true), on(Page::Browse, "browse.list");
    else if (name == "found") work.kind = Work::Kind::Identify, shownWork_ = work, on(Page::Found, "found.install");
    else if (name == "not-found") work.kind = Work::Kind::Identify, work.source.status = install::Status::Unsupported, shownWork_ = work, on(Page::Found, "found.other");
    else if (name == "not-found-game") work.kind = Work::Kind::Identify, work.source.status = install::Status::OtherGame, shownWork_ = work, on(Page::Found, "found.other");
    else if (name == "not-found-cut") work.kind = Work::Kind::Identify, work.source.status = install::Status::CutShort, shownWork_ = work, on(Page::Found, "found.other");
    else if (name == "not-found-packed") work.kind = Work::Kind::Identify, work.source.status = install::Status::Packed, shownWork_ = work, on(Page::Found, "found.other");
    else if (name == "installing") work.kind = Work::Kind::Install, work.runs = true, work.phase = install::Progress::Phase::Copying, work.done = 291'000'000, work.total = 453'262'786, work.file = "movies/intro.xmv", shownWork_ = work, on(Page::Working, "work.stop");
    else if (name == "done") work.kind = Work::Kind::Install, shownWork_ = work, on(Page::Working, "work.next");
    else if (name == "damaged") work.kind = Work::Kind::Verify, work.result.status = install::Status::BadData, work.result.damaged = {"a", "b", "c"}, shownWork_ = work, on(Page::Working, "work.next");
    else if (name == "settings") on(Page::Settings, "set.updates");
    else if (name == "update") shownUpdate_ = update, on(Page::Update, "update.now");
    else if (name == "update-loading") update.phase = Updater::Phase::Loading, update.done = 40'000'000, update.total = 97'000'000, shownUpdate_ = update, on(Page::Update, "update.stop");
    else if (name == "about") on(Page::About, "about.thanks");
    else if (name == "thanks") on(Page::Thanks, "thanks.notices");
    else if (name == "notices") on(Page::Notices, "notices.text");
    else if (name == "question") on(Page::Version, "version.remove"), ask(words_("remove_question", {nameOf(version_)}), [] {}, true);
    else if (name == "message") on(Page::Settings, "set.steam"), say(words_("steam_running"));
    else if (name == "report") on(Page::About, "about.report"), say(words_("report_done", {"~/.local/share/ReRun/reports/\nReRun-report-2026-12-31-181500.zip"}));
    else if (name == "report-share") on(Page::About, "about.report"), ask(words_("report_done", {"ReRun-report-2026-12-31-181500.zip"}) + "\n" + words_("report_share"), [] {});
    else if (name == "broke-off") on(Page::Main, "main.play"), ask(words_("game_broke_off", {"139"}) + "\n" + words_("report_ask"), [] {});
    else if (name == "starting") on(Page::Starting, "");
    if (question_) question_->age = 1;
}

}  // namespace rerun::launcher

#include "updater.h"

#include "failure.h"
#include "platform/log.h"

namespace rerun::launcher {

Updater::~Updater() {
    cancel();
    if (thread_.joinable()) thread_.join();
}

Updater::State Updater::state() const {
    const std::lock_guard hold(lock_);
    return state_;
}

void Updater::begin(Phase phase) {
    cancel();
    if (thread_.joinable()) thread_.join();
    cancelled_ = false;
    const std::lock_guard hold(lock_);
    state_.phase = phase, state_.done = state_.total = 0, state_.key.clear(), state_.detail.clear();
}

void Updater::look() {
    begin(Phase::Looking);
    thread_ = std::thread([this] {
        State out;
        std::optional<update::Release> found;
        try {
            found = update::fetchLatest(&cancelled_);
            const update::Install install = update::detectInstall();
            out.version = found->version, out.notes = found->notes, out.page = found->page;
            out.phase = update::compareVersions(found->version, update::currentVersion()) > 0 ? Phase::There : Phase::None;
            out.canReplace = update::packageFor(*found, install).has_value();
#ifdef __ANDROID__
            out.whyNot = "update_by_hand";  // the system installs an APK, not the launcher
#else
            if (!out.canReplace) out.whyNot = install.kind == update::Kind::Unsupported ? "update_not_package" : "update_no_package";
#endif
        } catch (const Failure& e) {
            out.phase = Phase::Failed, out.key = e.key, out.detail = e.detail;
            log::print("update: %s", e.what());
        } catch (const std::exception& e) {
            out.phase = Phase::Failed, out.key = "update_bad_answer";
            log::print("update: %s", e.what());
        }
        const std::lock_guard hold(lock_);
        state_ = std::move(out), release_ = std::move(found);
    });
}

void Updater::load() {
    if (!release_) return;
    begin(Phase::Loading);
    thread_ = std::thread([this, release = *release_] {
        try {
            update::Plan plan = update::stage(
                release, update::detectInstall(),
                [this](uint64_t done, uint64_t total) {
                    const std::lock_guard hold(lock_);
                    state_.done = done, state_.total = total;
                },
                &cancelled_, [](const std::string& line) { log::print("update: %s", line.c_str()); });
            const std::lock_guard hold(lock_);
            state_.plan = std::move(plan), state_.phase = Phase::Loaded;
        } catch (const Failure& e) {
            log::print("update: %s", e.what());
            const std::lock_guard hold(lock_);
            state_.phase = e.key == "cancelled" ? Phase::There : Phase::Failed, state_.key = e.key, state_.detail = e.detail;
        } catch (const std::exception& e) {
            log::print("update: %s", e.what());
            const std::lock_guard hold(lock_);
            state_.phase = Phase::Failed, state_.key = "update_cannot_write_folder", state_.detail = e.what();
        }
    });
}

}  // namespace rerun::launcher

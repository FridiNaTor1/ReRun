#include "shell/film_play.h"

#include <algorithm>

#include "pita/parts.h"
#include "sim_rate.h"
#include "world/world.h"

namespace rerun::shell {
namespace {

constexpr double kFade = 0.5;      // seconds until it is dark at the end
constexpr float kLouder = 1.75f;   // 0x14e90 has 0x2b49e4 that much higher while the level sends its messages

}  // namespace

FilmPlay::FilmPlay(FilmTools& tools, const std::string& name, Sounds& sounds)
    : tools_(tools), sounds_(sounds), film_(tools.disc, name), world_(std::make_unique<world::World>(film_.data())), around_(tools.around) {
    tools_.scene.use(film_.data());
    tools_.sprites.use(film_.data());
    world_->load(name);
    film_.at(0);
}

FilmPlay::~FilmPlay() = default;

void FilmPlay::listen() {
    for (const world::Heard& heard : world_->heard) {
        if (!heard.sound || heard.loop) continue;
        const std::string& name = pita::soundFile(*heard.sound);
        sounds_.film(film_.data(), name, heard.volume * (steps_ == 0 ? kLouder : 1.0f));
        if (const std::optional<Wave> wave = film_.data().sound(name); wave && wave->rate)
            soundEnds_ = std::max(soundEnds_, static_cast<double>(steps_) / kStepsPerSecond + static_cast<double>(wave->frames()) / wave->rate);
    }
    world_->heard.clear();
}

void FilmPlay::step(bool skip) {
    if (over_) return;
    if (steps_ == 0) {
        world_->startAlone();
        listen();
        world_->see(now_);
    } else {
        if (skip) {
            over_ = true;
            return sounds_.endEffects(0);
        }
        world_->step();
        listen();
    }
    std::swap(before_, now_);
    world_->see(now_);
    if (steps_ == 0) before_ = now_;
    steps_++;
    const auto last = static_cast<long>(film_.pictures());
    if (steps_ < last) return;
    if (!ended_ && world_->active.empty()) ended_ = steps_ - 1;
    const double now = static_cast<double>(steps_ - 1) / kStepsPerSecond;
    if (!ended_ || now < static_cast<double>(*ended_) / kStepsPerSecond + kFade || now < soundEnds_) return;
    over_ = true;
    sounds_.endEffects(0);
}

void FilmPlay::draw(const gpu::Rect& screen, float ahead, int samples, view::Drawing drawing, bool hdLighting) {
    const double time = static_cast<double>(std::max(steps_ - 1, 0L)) + static_cast<double>(ahead);
    const view::Film::Moment& moment = film_.at(time);
    gpu::Device& device = gpu::Get();
    device.SetViewport(screen);
    device.Clear(1, view::backgroundIn(drawing, around_.background, hdLighting), 1, 0, screen);
    around_.look.hdLighting = hdLighting;
    around_.look.light = moment.light, around_.look.samples = samples, around_.look.drawing = drawing, around_.look.pixel = static_cast<float>(screen.h) / 480;
    // Under HD a film has no light around it (measured, PICTURE.md)
    around_.look.surroundings = hdLighting ? Vec3{} : view::surroundingsIn(drawing, tools_.around.look.surroundings, false);
    around_.look.film = true;
    around_.look.signals = now_.signals;
    view::Camera camera = moment.camera;
    camera.farthest = around_.farthest;  // begin_view (0x10e140) takes the running level's, not the file's
    tools_.scene.draw(moment.things, camera, around_.look, screen.w, screen.h);
    // Between the last two steps, like all that moves
    world::Picture between = now_;
    for (world::SeenPack& pack : between.packs)
        for (const world::SeenPack& old : before_.packs) {
            if (old.number != pack.number) continue;
            const auto mix = [&](float& v, float was) { v = was + (v - was) * ahead; };
            for (size_t i = 0; i < pack.signals.size(); i++) mix(pack.signals[i], old.signals[i]);
            mix(pack.life, old.life);
        }
    tools_.sprites.onScreen(between, around_.look, screen.w, screen.h);
    if (!ended_) return;
    const double dark = std::clamp((time - static_cast<double>(*ended_)) / kStepsPerSecond / kFade, 0.0, 1.0);
    tools_.flat.fill({0, 0, static_cast<float>(screen.w), static_cast<float>(screen.h)}, {0, 0, 0, static_cast<float>(dark)}, screen.w, screen.h);
}

}  // namespace rerun::shell

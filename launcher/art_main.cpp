// Draws the pictures that are files of the project: the program's icon, and those that Steam shows. rerun_launcher_art FOLDER
#include <cmath>
#include <cstdio>
#include <functional>

#include "art.h"
#include "assets.h"
#include "platform/png.h"
#include "platform/vk_display.h"
#include "platform/vk_gpu.h"
#include "scene.h"
#include "stage.h"

namespace fs = std::filesystem;
using namespace rerun;
using namespace rerun::ui;
using namespace rerun::ui::art;

namespace {

Picture gLogo;

void logo(Paint& p, Vec middle, float width) {
    const float height = width * gLogo.height / gLogo.width;
    p.picture(gLogo, middle - Vec{width / 2, height / 2}, width, height);
}

void board(Paint& p, Vec middle, float width, float height, float turned, std::string_view words, float size) {
    const auto keep = p.with(Transform::move(middle.x, middle.y) * Transform::turn(turned));
    hardShadow(p, plankShape(-width / 2, -height / 2, width, height, 28, true), {7, 10}, 0.35f);
    plank(p, -width / 2, -height / 2, width, height, 28, kDarkWood, true);
    Lettering l = Stage::loud(size, kYellow, size * 0.1f, Align::Middle);
    l.drop = {4, 6};
    p.text(words, {-6, p.capHeight(l) / 2}, l);
}

// 100 x 100: a wheel that comes out of a bang. Small ones have less in them
void icon(Paint& p, bool small) {
    const Shape shape = roundBox(4, 4, 92, 92, 21);
    solid(p, shape, rgb(0xf0822a), 4);
    p.inside(shape, [&] {
        const Vec sun{56, 62};
        p.fill(ellipse(sun, 52, 52, 60), rgb(0xfbb84c));
        rays(p, sun, 120, 12, 6, rgb(0xfff0a0, 0.3f));
        const Vec land[] = {{-5, 78}, {30, 74}, {70, 77}, {105, 73}, {105, 110}, {-5, 110}};
        solid(p, land, rgb(0xc98638), 2.6f);
    });
    burst(p, {52, 47}, small ? 45.0f : 41.0f, 11, 4, 14, {kYellow, rgb(0xff6a00)}, small ? 4.0f : 3.0f);
    if (!small) {
        const Puff smoke[] = {{17, 75, 8}, {27, 80, 10}, {38, 82, 8.5f}};
        cloud(p, smoke, 2.6f);
    }
    const auto keep = p.with(Transform::move(small ? 53.0f : 55.0f, small ? 52.0f : 54.0f) * Transform::turn(12) * Transform::scale(small ? 0.6f : 0.58f, small ? 0.6f : 0.58f));
    wheel(p, 14);
}

struct Job {
    const char* file;
    int width, height;
    std::function<void(Paint&, float)> draw;  // in units with a height of 800 (icons: 100)
    bool alpha = false;
    float units = 800;
};

std::vector<uint8_t> drawn(Paint& paint, const Job& job, int width, int height, uint32_t behind) {
    gpu::Device& device = gpu::Get();
    gpu::TextureInfo info;
    info.width = width, info.height = height, info.target = info.scene = true;
    const gpu::Handle colour = device.CreateTexture(info, nullptr, "picture");
    info.format = gpu::Format::Depth;
    const gpu::Handle depth = device.CreateTexture(info, nullptr, "stencil");
    vk::resize(width, height);
    for (int i = 0; i < 2; i++) {  // the letters come into their texture with the first
        device.Begin();
        device.SetTarget(colour, depth);
        device.SetViewport({0, 0, width, height});
        device.Clear(7, behind, 1, 0);
        paint.begin(width, height);
        {
            const float unit = static_cast<float>(height) / job.units;
            const auto keep = paint.with(Transform::scale(unit, unit));
            job.draw(paint, static_cast<float>(width) / unit);
        }
        paint.end();
        device.End(colour);
        vk::frame();
    }
    std::vector<uint8_t> out;
    int w = 0, h = 0;
    vk::copyPicture(out, &w, &h);
    device.DestroyTexture(colour), device.DestroyTexture(depth);
    return out;
}

bool write(Paint& paint, const Job& job, const fs::path& folder) {
    // Four times as large, and then the middle of every sixteen
    constexpr int k = 4;
    const int width = job.width * k, height = job.height * k;
    std::vector<uint8_t> black = drawn(paint, job, width, height, 0xff000000), white;
    if (job.alpha) white = drawn(paint, job, width, height, 0xffffffff);
    std::vector<uint8_t> out(static_cast<size_t>(job.width * job.height * 4));
    for (int y = 0; y < job.height; y++)
        for (int x = 0; x < job.width; x++) {
            float sum[4]{};
            for (int i = 0; i < k * k; i++) {
                const size_t at = static_cast<size_t>(((y * k + i / k) * width + x * k + i % k) * 4);
                for (size_t c = 0; c < 3; c++) sum[c] += black[at + c];
                // What is behind it shows through as much as white and black still differ
                sum[3] += job.alpha ? 255.0f - static_cast<float>(white[at + 1] - black[at + 1]) : 255.0f;
            }
            const size_t to = static_cast<size_t>((y * job.width + x) * 4);
            const float alpha = sum[3] / (k * k);
            for (size_t c = 0; c < 3; c++) out[to + c] = static_cast<uint8_t>(std::lround(alpha > 0 ? std::min(255.0f, sum[c] / (k * k) * 255 / alpha) : 0));
            out[to + 3] = static_cast<uint8_t>(std::lround(alpha));
        }
    const fs::path file = folder / job.file;
    fs::create_directories(file.parent_path());
    return writePng(file, out.data(), job.width, job.height, true);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return std::fputs("rerun_launcher_art FOLDER\n", stderr), 2;
    if (!vk::init({}) || !vkgpu::init()) return 1;
    bool good = true;
    {
        Paint paint;
        const auto file = asset("logo.png");
        gLogo = paint.load(withCleanRim(readPng({file.data(), file.size()})), "logo");
        const auto scene = [](Paint& p, float width, float time, float camera = 0) { drawScene(p, {width, time, camera, false}); };
        std::vector<Job> all{
            {"steam/grid.png", 600, 900, [&](Paint& p, float W) {
                 scene(p, W, 30.5f);
                 logo(p, {W / 2, 270}, 500);
                 board(p, {W / 2 + 4, 700}, 380, 118, -4, "RERUN", 92);
             }},
            {"steam/wide.png", 920, 430, [&](Paint& p, float W) {
                 scene(p, W, 8.6f);
                 logo(p, {W * 0.36f, 372}, 780);
                 board(p, {W * 0.8f, 610}, 500, 150, -5, "RERUN", 116);
             }},
            {"steam/hero.png", 1920, 620, [&](Paint& p, float W) { scene(p, W, 9.2f); }},
        };
        for (const int size : {16, 24, 32, 48, 64, 128, 256, 512}) {
            static std::vector<std::string> names;
            names.reserve(8);
            names.push_back("icon/" + std::to_string(size) + ".png");
            all.push_back({names.back().c_str(), size, size, [size](Paint& p, float) { icon(p, size < 64); }, true, 100});
        }
        for (const Job& job : all) good &= write(paint, job, argv[1]);
    }
    vkgpu::shutdown(), vk::shutdown();
    return good ? 0 : 1;
}

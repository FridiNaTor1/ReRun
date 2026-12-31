#pragma once
// Optional CPU and wall times for the interactive game. No timing values enter a match.
#include <chrono>
#include <filesystem>
#include <fstream>

#include "platform/log.h"
#include "platform/vk_gpu.h"

namespace rerun {

class FrameTimes {
public:
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;

    explicit FrameTimes(const std::filesystem::path& folder) {
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        out_.open(folder / "frame-times.csv");
        if (!out_) {
            log::print("cannot write frame-times.csv in profiles");
            return;
        }
        out_ << "frame,playing,width,height,scale,steps,step_us,pictures,picture_us,submit_us,interval_us,passes,draws\n";
    }

    void step(double worked) {
        steps_++;
        simulation_ += std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(worked));
    }
    void picture(Time start) { pictures_++, drawing_ += Clock::now() - start; }

    void frame(Time submit, bool playing, int width, int height, int scale) {
        const Time now = Clock::now();
        const vkgpu::Stats stats = vkgpu::lastFrameStats();
        out_ << ++frames_ << ',' << playing << ',' << width << ',' << height << ',' << scale << ','
             << steps_ << ',' << micros(simulation_) << ',' << pictures_ << ',' << micros(drawing_) << ','
             << micros(now - submit) << ',' << micros(now - last_) << ',' << stats.passes << ',' << stats.draws << '\n';
        if (frames_ % 30 == 0) out_.flush();
        last_ = now;
        simulation_ = drawing_ = {};
        steps_ = pictures_ = 0;
    }

private:
    static auto micros(Clock::duration duration) -> int64_t {
        return std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
    }
    std::ofstream out_;
    Time last_ = Clock::now();
    Clock::duration simulation_{}, drawing_{};
    unsigned frames_ = 0, steps_ = 0, pictures_ = 0;
};

}  // namespace rerun

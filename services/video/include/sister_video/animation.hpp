#pragma once

#include "sister/animation.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace sister_video {

struct RgbaImage {
    int width{0};
    int height{0};
    std::vector<std::uint8_t> premul_rgba;
};

RgbaImage make_premultiplied_rgba(int width, int height, const std::vector<std::uint8_t>& straight_rgba);

void composite_frame(int target_width, int target_height, const sister::animation::ResolvedFrame& frame,
                     double coord_scale_x, double coord_scale_y,
                     const std::unordered_map<std::string, RgbaImage>& images,
                     std::vector<std::uint8_t>& out_rgba);

struct AnimationRenderCallbacks {
    std::function<void(int current_frame, int total_frames, const std::string& phase)> progress;
    std::function<bool()> cancelled;
};

nlohmann::json render_animation(const sister::animation::Manifest& manifest,
                                const sister::animation::Timeline& timeline,
                                const sister::animation::RenderPlan& plan,
                                const std::filesystem::path& assets_dir,
                                const std::filesystem::path& work_dir,
                                const std::filesystem::path& output_mp4,
                                const AnimationRenderCallbacks& callbacks = {});

} // namespace sister_video

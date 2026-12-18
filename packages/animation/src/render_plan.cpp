#include "sister/animation.hpp"

namespace sister::animation {

RenderPlan build_render_plan(const Manifest& m, const Timeline& t, RenderMode mode,
                             const nlohmann::json& policy_override) {
    RenderPlan plan;
    plan.mode = mode;
    plan.fps = t.fps;

    if (mode == RenderMode::Preview) {
        plan.target_width = 480;
        plan.target_height = 270;
        plan.coord_scale_x = static_cast<double>(plan.target_width) / static_cast<double>(m.width);
        plan.coord_scale_y = static_cast<double>(plan.target_height) / static_cast<double>(m.height);
        plan.media_policy = {{"container", "mp4"},
                             {"codec", "auto"},
                             {"acceleration", "auto"},
                             {"quality", "speed"},
                             {"purpose", "preview"}};
    } else {
        plan.target_width = m.width;
        plan.target_height = m.height;
        plan.coord_scale_x = 1.0;
        plan.coord_scale_y = 1.0;
        plan.media_policy = {{"container", "mp4"},
                             {"codec", "auto"},
                             {"acceleration", "auto"},
                             {"quality", m.schema == "sister.animation/2.0" ? "quality" : "balanced"},
                             {"purpose", "distribution"}};
    }

    if (policy_override.is_object()) {
        for (const auto& key : {"codec", "acceleration", "quality", "encoder", "device", "compatibility"}) {
            if (policy_override.contains(key) && policy_override.at(key).is_string() &&
                !policy_override.at(key).get<std::string>().empty()) {
                plan.media_policy[key] = policy_override.at(key);
            }
        }
    }
    return plan;
}

} // namespace sister::animation

#pragma once
#include <filesystem>
#include <nlohmann/json.hpp>
#include <functional>
#include <string>
#include <vector>
namespace sister_video {
struct PodcastClip {
    std::filesystem::path source;
    double begin, duration, pause, overlap;
    bool video;
};
using RenderCommand = std::function<void(const std::vector<std::string>&, double, const std::string&)>;
// Controlled local FFmpeg adapter; caller owns validation, queue and cancellation.
nlohmann::json render_podcast(const std::vector<PodcastClip>& clips, const std::filesystem::path& work,
                    const std::filesystem::path& audio, double duration, const RenderCommand& run,
                    const std::function<bool(const std::vector<std::string>&)>& usable,
                    const nlohmann::json& policy = {{"container","mp4"},{"codec","auto"}},
                    const std::function<bool()>& cancelled = [] { return false; });
}

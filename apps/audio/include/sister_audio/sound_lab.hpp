#pragma once
#include "sister_audio/podcast.hpp"
#include <nlohmann/json.hpp>

namespace sister_audio::sound_lab {
nlohmann::json validate(nlohmann::json score);
std::string render(const nlohmann::json& score);
PodcastResponse handle(const PodcastRequest& request, const std::filesystem::path& root,
                       const std::string& owner);
}

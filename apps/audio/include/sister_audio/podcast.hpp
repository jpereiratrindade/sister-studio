#pragma once
#include <filesystem>
#include <map>
#include <memory>
#include <string>

namespace sister_audio {
struct PodcastRequest {
    std::string method, path, body;
    std::map<std::string, std::string> headers;
};
struct PodcastResponse {
    int status{200};
    std::string body, headers;
    std::filesystem::path media;
    std::string media_type, filename;
};
class PodcastStudio {
  public:
    PodcastStudio(std::filesystem::path root, std::filesystem::path workspace, std::string owner);
    ~PodcastStudio();
    PodcastStudio(const PodcastStudio&) = delete;
    PodcastStudio& operator=(const PodcastStudio&) = delete;
    PodcastResponse handle(const PodcastRequest& request);
  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace sister_audio

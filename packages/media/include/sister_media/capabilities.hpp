#pragma once
#include <nlohmann/json.hpp>
#include <string>
#include <vector>
namespace sister_media {
using Json = nlohmann::json;
struct Selection { std::string encoder, codec, container, device; std::vector<std::string> options; Json evidence; };
class MediaCapabilityManager {
public:
    MediaCapabilityManager();
    static std::string executable(const std::string& name);
    Json inventory(bool test = false);
    Selection select(const Json& request);
    Json sample(const Selection& selection, const std::string& destination = "");
    Json validate(const std::string& path, const std::string& container, const std::string& codec);
    Json provenance(const Selection& selection) const;
    static std::vector<std::string> apply(std::vector<std::string> args, const Selection& selection);
private:
    std::string ffmpeg_, ffprobe_; Json identity_;
};
}

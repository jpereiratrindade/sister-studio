#pragma once

#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace sister::animation {

inline constexpr std::uintmax_t kMaxCompressedBytes = 150ULL * 1024ULL * 1024ULL;
inline constexpr std::uintmax_t kMaxExtractedBytes = 500ULL * 1024ULL * 1024ULL;
inline constexpr std::size_t kMaxEntries = 1000;
inline constexpr std::size_t kMaxTakes = 60;
inline constexpr std::size_t kMaxLayersPerTake = 16;
inline constexpr double kMaxDurationSeconds = 180.0;
inline constexpr std::uint64_t kMaxImagePixels = 33554432ULL;
inline constexpr std::uint64_t kMaxTotalImagePixels = 67108864ULL;
inline constexpr std::size_t kMaxTitleChars = 160;
inline constexpr std::size_t kMaxProjectsPerOwner = 200;

struct AnimationError : std::runtime_error {
    int status;
    std::string code;
    nlohmann::json extra;

    AnimationError(int status_code, std::string error_code, const std::string& message,
                   nlohmann::json extra_fields = nlohmann::json::object())
        : std::runtime_error(message), status(status_code), code(std::move(error_code)),
          extra(std::move(extra_fields)) {}
};

struct Keyframe {
    int frame{0};
    double x{0.0};
    double y{0.0};
    double scale{1.0};
    double opacity{1.0};
    double rotation{0.0}; // degrees, clockwise in canvas coordinates
};

struct SpriteCycle {
    std::vector<std::string> assets;
    int hold_frames{1};
    int phase_frames{0};
    bool loop{true};
};

struct Wind {
    double amplitude{0.0}; // canvas pixels at the top of the image
    double frequency{1.0}; // cycles per second
    double phase{0.0}; // cycles
};

struct ContactShadow {
    double opacity{0.0};
    double x{0.0};
    double y{0.0};
    double radius_x{40.0};
    double radius_y{10.0};
};

struct LayerMotion {
    std::string parent;
    std::string fit{"cover"};
    std::string easing{"linear"};
    double pivot_x{0.5};
    double pivot_y{0.5};
    double depth{1.0};
    double light{1.0};
    double blur{0.0};
    SpriteCycle cycle;
    Wind wind;
    ContactShadow shadow{};
};

struct CameraKeyframe {
    int frame{0};
    double x{0.0};
    double y{0.0};
    double zoom{1.0};
};

struct CinematicLook {
    double exposure{0.0}; // stops
    double contrast{1.0};
    double saturation{1.0};
    double warmth{0.0};
    double vignette{0.0};
};

struct Layer {
    std::string id;
    std::string asset;
    int z{0};
    std::vector<Keyframe> keyframes;
    LayerMotion motion;
};

struct Take {
    std::string id;
    std::string title;
    int frames{0};
    std::string transition_out{"cut"};
    std::vector<Layer> layers;
    std::vector<CameraKeyframe> camera;
    CinematicLook look;
};

struct Asset {
    std::string id;
    std::string path;
    std::string kind; // "image" or "audio"
};

struct AudioTrack {
    std::string asset;
    int start_frame{0};
    double gain{1.0};
    int duration_frames{0}; // zero: play to source end (or project end if looping)
    int source_frame{0};
    int fade_in_frames{0};
    int fade_out_frames{0};
    double pan{0.0};
    bool loop{false};
};

struct ProvenanceDecl {
    std::string source;
    std::string artist;
    std::string license;
    std::string notes;
    bool present{false};
};

struct Manifest {
    std::string schema{"sister.animation/1.0"};
    std::string title;
    int width{960};
    int height{540};
    int fps{24};
    std::vector<Asset> assets;
    std::vector<Take> takes;
    std::vector<AudioTrack> audio;
    ProvenanceDecl provenance;

    const Asset* find_asset(const std::string& id) const;
};

struct ResolvedLayer {
    std::string id;
    std::string asset;
    std::string asset_path;
    int z{0};
    double x{0.0};
    double y{0.0};
    double scale{1.0};
    double opacity{1.0};
    double rotation{0.0};
    double pivot_x{0.5};
    double pivot_y{0.5};
    bool native_fit{false};
    double wind_offset{0.0};
    double light{1.0};
    double blur{0.0};
    ContactShadow shadow{};
};

struct ResolvedFrame {
    int global_frame{0};
    int take_index{0};
    int take_frame{0};
    double time_seconds{0.0};
    std::vector<ResolvedLayer> layers; // Sorted ascending by z
    bool cinematic{false};
    CinematicLook look;
};

struct TakeSpan {
    int take_index{0};
    std::string id;
    std::string title;
    int start_frame{0};
    int frames{0};
};

struct Timeline {
    int width{960};
    int height{540};
    int fps{24};
    int total_frames{0};
    double duration_seconds{0.0};
    std::vector<TakeSpan> spans;
    std::vector<ResolvedFrame> frames;

    const ResolvedFrame& resolve_frame(int global_frame) const;
};

enum class RenderMode { Preview, Final };

struct RenderPlan {
    RenderMode mode{RenderMode::Final};
    int target_width{960};
    int target_height{540};
    int fps{24};
    double coord_scale_x{1.0};
    double coord_scale_y{1.0};
    nlohmann::json media_policy;
};

struct AssetProbeInfo {
    std::string id;
    std::string path;
    std::string kind;
    std::string codec;
    std::string format;
    std::string sha256;
    std::uintmax_t size_bytes{0};
    int width{0};
    int height{0};
    int channels{0};
    int sample_rate{0};
    double duration_seconds{0.0};
};

struct PackageValidation {
    std::string package_sha256;
    std::string canonical_manifest_sha256;
    std::uintmax_t compressed_bytes{0};
    std::uintmax_t extracted_bytes{0};
    std::size_t entry_count{0};
    Manifest manifest;
    Timeline timeline;
    std::vector<AssetProbeInfo> probed_assets;
};

std::filesystem::path runtime_data_dir();

std::string sha256_bytes(std::string_view data);
std::string sha256_file(const std::filesystem::path& path);
std::string validate_title(const std::string& title);

Manifest parse_and_validate_manifest(const nlohmann::json& j);
nlohmann::json serialize_manifest(const Manifest& m);
Timeline compile_timeline(const Manifest& m);

RenderPlan build_render_plan(const Manifest& m, const Timeline& t, RenderMode mode,
                             const nlohmann::json& policy_override = nlohmann::json::object());

nlohmann::json run_subprocess(const std::vector<std::string>& args, int timeout_seconds = 60);

PackageValidation validate_sisvideo_archive(const std::filesystem::path& archive_path,
                                            const std::filesystem::path& extract_dir,
                                            bool verify_media = true);

nlohmann::json import_sisvideo_package(const std::filesystem::path& users_root,
                                       const std::string& owner_uuid,
                                       const std::filesystem::path& package_path,
                                       const std::string& title_override = "",
                                       bool allow_duplicate = false);

nlohmann::json inspect_animation_project(const std::filesystem::path& users_root,
                                         const std::string& owner_uuid,
                                         const std::string& project_id);

nlohmann::json update_animation_project(const std::filesystem::path& users_root,
                                        const std::string& owner_uuid,
                                        const std::string& project_id,
                                        const nlohmann::json& payload);

std::filesystem::path resolve_animation_asset_path(const std::filesystem::path& users_root,
                                                   const std::string& owner_uuid,
                                                   const std::string& project_id,
                                                   const std::string& asset_id);

nlohmann::json animation_jobs(const std::filesystem::path& users_root, const std::string& owner);
nlohmann::json create_animation_job(const std::filesystem::path& users_root, const std::string& owner,
                                    const std::string& project_id, const std::string& mode);
nlohmann::json cancel_animation_job(const std::filesystem::path& users_root, const std::string& owner,
                                    const std::string& job_id);

} // namespace sister::animation

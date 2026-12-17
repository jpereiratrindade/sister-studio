#include "sister/animation.hpp"
#include "sister_video/animation.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

using json = nlohmann::json;
using namespace sister::animation;
using namespace sister_video;

namespace {

void require(bool condition, const std::string& msg) {
    if (!condition) {
        throw std::runtime_error("AnimationTests assertion failed: " + msg);
    }
}

template <typename Fn>
void expect_animation_error(Fn&& fn, const std::string& expected_code, const std::string& label) {
    bool threw = false;
    try {
        fn();
    } catch (const AnimationError& err) {
        threw = true;
        if (!expected_code.empty() && err.code != expected_code) {
            throw std::runtime_error(label + ": expected code '" + expected_code + "', got '" + err.code +
                                     "' (" + err.what() + ")");
        }
    }
    require(threw, label + ": expected AnimationError");
}

json valid_manifest_fixture() {
    return {
        {"schema", "sister.animation/1.0"},
        {"title", "Amanhecer Sintético"},
        {"format", {{"width", 960}, {"height", 540}, {"fps", 24}}},
        {"assets",
         {{{"id", "sky"}, {"path", "assets/sky.png"}, {"kind", "image"}},
          {{"id", "clouds"}, {"path", "assets/clouds.png"}, {"kind", "image"}},
          {{"id", "ambience"}, {"path", "assets/ambience.wav"}, {"kind", "audio"}}}},
        {"takes",
         {{{"id", "take-001"},
           {"title", "Abertura"},
           {"frames", 96},
           {"transition_out", {{"type", "cut"}}},
           {"layers",
            {{{"id", "clouds-layer"},
              {"asset", "clouds"},
              {"z", 1},
              {"keyframes",
               {{{"frame", 0}, {"x", 0}, {"y", 0}, {"scale", 1}, {"opacity", 0.5}},
                {{"frame", 95}, {"x", 95}, {"y", -19}, {"scale", 1.1}, {"opacity", 1.0}}}}},
             {{"id", "sky-layer"},
              {"asset", "sky"},
              {"z", 0},
              {"keyframes", {{{"frame", 0}, {"x", 0}, {"y", 0}, {"scale", 1}, {"opacity", 1}}}}}}}},
          {{"id", "take-002"},
           {"title", "Meio"},
           {"frames", 120},
           {"layers",
            {{{"id", "sky-2"},
              {"asset", "sky"},
              {"z", 0},
              {"keyframes", {{{"frame", 0}, {"x", 0}, {"y", 0}, {"scale", 1}, {"opacity", 1}}}}}}}},
          {{"id", "take-003"},
           {"title", "Final"},
           {"frames", 72},
           {"layers",
            {{{"id", "sky-3"},
              {"asset", "sky"},
              {"z", 0},
              {"keyframes", {{{"frame", 0}, {"x", 0}, {"y", 0}, {"scale", 1}, {"opacity", 1}}}}}}}}}},
        {"audio", {{{"asset", "ambience"}, {"start_frame", 0}, {"gain", 0.5}}}},
        {"provenance", {{"artist", "Teste"}, {"license", "CC0"}}},
    };
}

void test_manifest_validation() {
    const auto base = valid_manifest_fixture();
    const auto parsed = parse_and_validate_manifest(base);
    require(parsed.width == 960 && parsed.height == 540 && parsed.fps == 24, "base format");
    require(parsed.takes.size() == 3, "3 takes");

    {
        auto bad = base;
        bad["schema"] = "sister.animation/2.0";
        expect_animation_error([&]() { parse_and_validate_manifest(bad); }, "unsupported_schema", "bad schema");
    }
    {
        auto bad = base;
        bad["unexpected"] = 123;
        expect_animation_error([&]() { parse_and_validate_manifest(bad); }, "unsupported_field", "unknown root key");
    }
    {
        auto bad = base;
        bad["format"] = {{"width", 1280}, {"height", 720}, {"fps", 24}};
        expect_animation_error([&]() { parse_and_validate_manifest(bad); }, "unsupported_resolution", "bad res");
    }
    {
        auto bad = base;
        bad["format"]["fps"] = 60;
        expect_animation_error([&]() { parse_and_validate_manifest(bad); }, "unsupported_fps", "bad fps");
    }
    {
        auto bad = base;
        bad["assets"][0]["path"] = "../escape.png";
        expect_animation_error([&]() { parse_and_validate_manifest(bad); }, "invalid_asset_path", "traversal path");
    }
    {
        auto bad = base;
        bad["takes"][0]["transition_out"]["type"] = "dissolve";
        expect_animation_error([&]() { parse_and_validate_manifest(bad); }, "unsupported_transition", "dissolve v1");
    }
    {
        auto bad = base;
        bad["takes"][0]["layers"][0]["z"] = 0; // collides with sky-layer z=0
        expect_animation_error([&]() { parse_and_validate_manifest(bad); }, "duplicate_z", "duplicate z");
    }
    {
        auto bad = base;
        bad["takes"][0]["layers"][0]["keyframes"][0]["frame"] = 1;
        expect_animation_error([&]() { parse_and_validate_manifest(bad); }, "missing_frame_zero", "no frame 0");
    }
    {
        auto bad = base;
        bad["takes"][0]["layers"][0]["keyframes"][1]["frame"] = 96; // >= frames
        expect_animation_error([&]() { parse_and_validate_manifest(bad); }, "invalid_keyframe_frame",
                               "frame out of take");
    }
    {
        auto bad = base;
        bad["takes"][0]["layers"][0]["keyframes"][0]["scale"] = 0.0;
        expect_animation_error([&]() { parse_and_validate_manifest(bad); }, "invalid_scale", "zero scale");
    }
    {
        auto bad = base;
        bad["takes"][0]["layers"][0]["keyframes"][0]["opacity"] = 1.5;
        expect_animation_error([&]() { parse_and_validate_manifest(bad); }, "invalid_opacity", "opacity > 1");
    }
    {
        auto bad = base;
        bad["audio"][0]["gain"] = -0.1;
        expect_animation_error([&]() { parse_and_validate_manifest(bad); }, "invalid_audio_gain", "negative gain");
    }
    {
        auto bad = base;
        bad["takes"] = json::array();
        for (int i = 0; i < 61; ++i) {
            bad["takes"].push_back({{"id", "t-" + std::to_string(i)},
                                    {"title", "T"},
                                    {"frames", 24},
                                    {"layers",
                                     {{{"id", "l"},
                                       {"asset", "sky"},
                                       {"z", 0},
                                       {"keyframes", {{{"frame", 0}, {"x", 0}, {"y", 0}, {"scale", 1}, {"opacity", 1}}}}}}}});
        }
        expect_animation_error([&]() { parse_and_validate_manifest(bad); }, "too_many_takes", "over 60 takes");
    }
}

void test_timeline_interpolation_and_boundaries() {
    const auto m = parse_and_validate_manifest(valid_manifest_fixture());
    const auto tl = compile_timeline(m);
    require(tl.total_frames == 288, "96 + 120 + 72 = 288 frames");
    require(std::abs(tl.duration_seconds - 12.0) < 1e-9, "12s duration");

    const auto& f0 = tl.resolve_frame(0);
    require(f0.take_index == 0 && f0.take_frame == 0, "frame 0 take 0");
    require(f0.layers.size() == 2, "2 layers in take 0");
    // Sorted ascending by z: sky-layer (z=0), clouds-layer (z=1)
    require(f0.layers[0].id == "sky-layer" && f0.layers[1].id == "clouds-layer", "z order");

    const auto& f47 = tl.resolve_frame(47);
    const double expected_t = 47.0 / 95.0;
    require(std::abs(f47.layers[1].x - 95.0 * expected_t) < 1e-9, "linear x interp");
    require(std::abs(f47.layers[1].y - (-19.0 * expected_t)) < 1e-9, "linear y interp");
    require(std::abs(f47.layers[1].scale - (1.0 + 0.1 * expected_t)) < 1e-9, "linear scale interp");
    require(std::abs(f47.layers[1].opacity - (0.5 + 0.5 * expected_t)) < 1e-9, "linear opacity interp");

    const auto& f96 = tl.resolve_frame(96);
    require(f96.take_index == 1 && f96.take_frame == 0, "boundary frame 96 -> take 1 frame 0");
    const auto& f216 = tl.resolve_frame(216);
    require(f216.take_index == 2 && f216.take_frame == 0, "boundary frame 216 -> take 2 frame 0");
    const auto& f287 = tl.resolve_frame(287);
    require(f287.take_index == 2 && f287.take_frame == 71, "last frame 287");

    expect_animation_error([&]() { tl.resolve_frame(288); }, "frame_out_of_range", "frame 288 out of range");

    const auto preview_plan = build_render_plan(m, tl, RenderMode::Preview);
    require(preview_plan.target_width == 480 && preview_plan.target_height == 270 && preview_plan.fps == 24,
            "preview dimensions and fps");
    require(std::abs(preview_plan.coord_scale_x - 0.5) < 1e-9, "preview coord scale");
}

void test_compositor_parallax_alpha_and_determinism() {
    // 16x16 canvas, background blue (10, 20, 200), foreground 4x4 bright green marker at center moved by +3 px X
    std::vector<std::uint8_t> bg_raw(16 * 16 * 4, 0);
    for (std::size_t i = 0; i < 16 * 16; ++i) {
        bg_raw[i * 4 + 0] = 10;
        bg_raw[i * 4 + 1] = 20;
        bg_raw[i * 4 + 2] = 200;
        bg_raw[i * 4 + 3] = 255;
    }

    // 16x16 transparent image with 2x2 semi-transparent red square at center (pixels 7..8, 7..8)
    std::vector<std::uint8_t> fg_raw(16 * 16 * 4, 0);
    for (int y = 7; y <= 8; ++y) {
        for (int x = 7; x <= 8; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * 16 + static_cast<std::size_t>(x)) * 4;
            fg_raw[idx + 0] = 255;
            fg_raw[idx + 1] = 0;
            fg_raw[idx + 2] = 0;
            fg_raw[idx + 3] = 128; // ~50% alpha
        }
    }

    std::unordered_map<std::string, RgbaImage> imgs;
    imgs.emplace("bg", make_premultiplied_rgba(16, 16, bg_raw));
    imgs.emplace("fg", make_premultiplied_rgba(16, 16, fg_raw));

    ResolvedFrame rf;
    rf.global_frame = 0;
    rf.layers = {
        ResolvedLayer{"l_bg", "bg", "assets/bg.png", 0, 0.0, 0.0, 1.0, 1.0},
        ResolvedLayer{"l_fg", "fg", "assets/fg.png", 1, 3.0, 0.0, 1.0, 1.0},
    };

    std::vector<std::uint8_t> out1;
    std::vector<std::uint8_t> out2;
    composite_frame(16, 16, rf, 1.0, 1.0, imgs, out1);
    composite_frame(16, 16, rf, 1.0, 1.0, imgs, out2);
    require(out1 == out2, "deterministic compositor bytes");
    require(sha256_bytes(std::string_view(reinterpret_cast<const char*>(out1.data()), out1.size())) ==
                sha256_bytes(std::string_view(reinterpret_cast<const char*>(out2.data()), out2.size())),
            "deterministic sha256");

    // Original center (7, 7) shifted by +3 X -> pixel (10, 7) should have red blended over blue
    const std::size_t shifted_idx = (7 * 16 + 10) * 4;
    require(out1[shifted_idx + 0] > 120 && out1[shifted_idx + 2] < 110 && out1[shifted_idx + 3] == 255,
            "shifted alpha blend");
    // Unshifted pixel (7, 7) must remain pure background blue (10, 20, 200)
    const std::size_t bg_idx = (7 * 16 + 7) * 4;
    require(out1[bg_idx + 0] == 10 && out1[bg_idx + 1] == 20 && out1[bg_idx + 2] == 200, "background preserved");
}

} // namespace

int main() {
    try {
        test_manifest_validation();
        test_timeline_interpolation_and_boundaries();
        test_compositor_parallax_alpha_and_determinism();
        std::cout << "AnimationTests passed.\n";
        return 0;
    } catch (const std::exception& exc) {
        std::cerr << exc.what() << '\n';
        return 1;
    }
}

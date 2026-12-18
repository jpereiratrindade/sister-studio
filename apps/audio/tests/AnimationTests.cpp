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
        bad["schema"] = "sister.animation/3.0";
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


void test_cinema_schema_motion_and_roundtrip() {
    auto j = valid_manifest_fixture();
    j["schema"] = "sister.animation/2.0";
    auto& take = j["takes"][0];
    auto& child = take["layers"][0];
    auto& parent = take["layers"][1];
    parent["keyframes"][0]["rotation"] = 90;
    parent["motion"] = {{"depth", 0.5}};
    child["keyframes"][0]["x"] = 10;
    child["keyframes"][0]["y"] = 0;
    child["motion"] = {{"parent", "sky-layer"}, {"fit", "native"}, {"easing", "hold"},
        {"pivot_x", 0.25}, {"pivot_y", 1}, {"wind", {{"amplitude", 12}, {"frequency", 1}, {"phase", 0.25}}},
        {"cycle", {{"assets", {"clouds", "sky"}}, {"hold_frames", 3}, {"phase_frames", 1}, {"loop", true}}}};
    take["camera"] = {{{"frame", 0}, {"x", 20}, {"y", 0}, {"zoom", 1}}};
    take["look"] = {{"warmth", 0.2}, {"saturation", 1.2}};
    j["audio"][0].update(json{{"pan", -0.5}, {"source_frame", 3}, {"loop", true},
                                {"duration_frames", 48}, {"fade_in_frames", 2}, {"fade_out_frames", 3}});
    const auto m = parse_and_validate_manifest(j);
    const auto canonical = serialize_manifest(m);
    require(serialize_manifest(parse_and_validate_manifest(canonical)) == canonical, "v2 canonical roundtrip");
    const auto tl = compile_timeline(m);
    const auto& f = tl.resolve_frame(0);
    require(f.cinematic && std::abs(f.look.warmth - 0.2) < 1e-9, "cinematic look");
    require(std::abs(f.layers[0].x + 10) < 1e-8, "camera depth");
    require(std::abs(f.layers[1].x + 10) < 1e-8 && std::abs(f.layers[1].y - 10) < 1e-8,
            "hierarchy pivot rotation and inherited depth");
    require(f.layers[1].native_fit && f.layers[1].pivot_y == 1, "native actor anchor");
    require(std::abs(f.layers[1].wind_offset - 12) < 1e-8, "wind phase");
    require(f.layers[1].asset == "clouds" && tl.resolve_frame(2).layers[1].asset == "sky" &&
            tl.resolve_frame(5).layers[1].asset == "clouds", "sprite cycle and phase");
    require(m.audio[0].loop && m.audio[0].duration_frames == 48 && m.audio[0].pan == -0.5, "audio parameters");

    auto bad = j;
    bad["schema"] = "sister.animation/1.0";
    expect_animation_error([&] { parse_and_validate_manifest(bad); }, "unsupported_field", "v1 rejects v2 keys");
    bad = j;
    bad["takes"][0]["layers"][1]["motion"]["parent"] = "clouds-layer";
    expect_animation_error([&] { parse_and_validate_manifest(bad); }, "invalid_parent", "parent cycle");
    bad = j;
    bad["takes"][0]["layers"][0]["motion"]["cycle"]["assets"][0] = "ambience";
    expect_animation_error([&] { parse_and_validate_manifest(bad); }, "invalid_sprite_cycle", "audio as pose");
    bad = j;
    bad["takes"][0]["layers"][0]["motion"]["wind"]["amplitude"] = 10000;
    expect_animation_error([&] { parse_and_validate_manifest(bad); }, "invalid_cinematic_field", "wind bounds");
    bad = j;
    bad["takes"][0]["layers"][1]["keyframes"][0]["scale"] = 64;
    bad["takes"][0]["layers"][0]["keyframes"][0]["scale"] = 64;
    expect_animation_error([&] { compile_timeline(parse_and_validate_manifest(bad)); }, "invalid_world_transform", "scale bounds");
}

void test_cinema_pixels() {
    std::vector<std::uint8_t> bg(32*32*4, 255), fg(4*8*4, 0);
    for (int i = 0; i < 4*8; ++i) {
        fg[4*i] = 220; fg[4*i+1] = 20; fg[4*i+2] = 20; fg[4*i+3] = 255;
    }
    std::unordered_map<std::string,RgbaImage> images{{"bg",make_premultiplied_rgba(32,32,bg)},
                                                     {"actor",make_premultiplied_rgba(4,8,fg)}};
    ResolvedFrame f;
    f.cinematic = true;
    f.layers = {ResolvedLayer{"bg","bg","",0,0,0,1,1}, ResolvedLayer{"a","actor","",1,0,4,1,1}};
    auto& actor = f.layers.back();
    actor.native_fit = true; actor.pivot_y = 1;
    std::vector<std::uint8_t> before, bent, graded, again;
    composite_frame(32,32,f,1,1,images,before);
    auto pixel = [](const std::vector<std::uint8_t>& im, int x, int y, int c) { return im[(y*32+x)*4+c]; };
    require(pixel(before,15,13,1) == 20 && pixel(before,15,21,1) == 255, "native fit and bottom anchor");
    actor.wind_offset = 8;
    composite_frame(32,32,f,1,1,images,bent);
    require(pixel(bent,15,13,1) == 255 && pixel(bent,21,13,1) < 100, "wind moves tips");
    require(pixel(bent,15,19,1) == pixel(before,15,19,1), "roots fixed");
    actor.shadow = {0.8,0,1,6,2};
    f.look.saturation = 0;
    composite_frame(32,32,f,1,1,images,graded);
    composite_frame(32,32,f,1,1,images,again);
    require(graded == again, "v2 deterministic raw pixels");
    require(pixel(graded,15,21,0) < 150, "shadow darkens ground");
    require(pixel(graded,21,13,0) == pixel(graded,21,13,1), "desaturation");
    actor.wind_offset = 0; actor.rotation = 90; f.look = {}; actor.shadow = {};
    composite_frame(32,32,f,1,1,images,again);
    require(pixel(again,21,19,1) == 20 && pixel(again,15,13,1) == 255, "rotation around bottom pivot");
}
} // namespace

int main() {
    try {
        test_manifest_validation();
        test_timeline_interpolation_and_boundaries();
        test_compositor_parallax_alpha_and_determinism();
        test_cinema_schema_motion_and_roundtrip();
        test_cinema_pixels();
        std::cout << "AnimationTests passed.\n";
        return 0;
    } catch (const std::exception& exc) {
        std::cerr << exc.what() << '\n';
        return 1;
    }
}

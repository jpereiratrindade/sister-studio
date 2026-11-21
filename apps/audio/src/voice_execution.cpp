// Compose and retain local Qwen execution evidence beside its generated media.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <regex>
#include <stdexcept>
#include <string>
#include <fcntl.h>
#include <unistd.h>
#include <nlohmann/json.hpp>

namespace fs = std::filesystem;
using nlohmann::json;

int main(int argc, char** argv) {
    fs::path temporary;
    try {
        static const std::regex uuid("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}");
        if (argc != 4 || !std::regex_match(argv[2], uuid) || !std::regex_match(argv[3], uuid)) {
            throw std::runtime_error("Expected output root, owner UUID and generation UUID");
        }
        const auto root = fs::canonical(argv[1]);
        const auto directory = fs::canonical(root / argv[2]);
        if (directory.parent_path() != root || directory.filename() != argv[2]) {
            throw std::runtime_error("Invalid owner directory");
        }
        std::string input;
        char buffer[4096];
        while (std::cin.read(buffer, sizeof(buffer)) || std::cin.gcount()) {
            input.append(buffer, static_cast<std::size_t>(std::cin.gcount()));
            if (input.size() > 1048576) {
                throw std::runtime_error("Execution evidence too large");
            }
        }
        const auto evidence = json::parse(input);
        const auto engine = evidence.at("engine").get<std::string>();
        if (engine != "qwen3-tts-1.7b-base" && engine != "qwen3-tts-0.6b-base") {
            throw std::runtime_error("Unsupported evidence engine");
        }
        const auto& worker = evidence.at("worker");
        const auto& segments = evidence.at("segments");
        if (!worker.is_object() || !segments.is_array() || segments.empty()) {
            throw std::runtime_error("Missing runtime evidence or segments");
        }
        for (const auto& segment : segments) {
            if (!segment.at("text").is_string() || segment.at("duration_seconds").get<double>() < 0 ||
                segment.at("pause_after_seconds").get<double>() < 0) {
                throw std::runtime_error("Invalid segment");
            }
        }
        const json report = {
            {"schema", "sister.voice-execution/1.0"}, {"generation_id", argv[3]},
            {"recorded_at_unix", std::chrono::duration_cast<std::chrono::seconds>(
                 std::chrono::system_clock::now().time_since_epoch()).count()},
            {"engine", engine}, {"inference", worker}, {"segments", segments},
            {"segmentation", "independent_generation_per_paragraph_or_pause_marker"},
            {"telemetry", {{"unit", "talker_forward_calls"}, {"linguistic_fidelity_measure", false}}},
            {"subtitle", {{"source", "requested_script"}, {"timing", "proportional_to_text_length"}}},
            {"evaluation", {{"textual_fidelity", "not_evaluated"},
                            {"pronunciation", "not_evaluated"}, {"human_listening_required", true}}}
        };
        const auto target = directory / (std::string(argv[3]) + ".execution.json");
        const fs::path candidate = target.string() + ".tmp";
        if (fs::exists(target) || fs::is_symlink(target)) {
            throw std::runtime_error("Execution evidence already exists");
        }
        const int descriptor = open(candidate.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
        if (descriptor < 0) {
            throw std::runtime_error("Cannot create execution evidence");
        }
        temporary = candidate;
        const auto content = report.dump(2) + '\n';
        std::size_t offset = 0;
        while (offset < content.size()) {
            const auto count = write(descriptor, content.data() + offset, content.size() - offset);
            if (count <= 0) {
                close(descriptor);
                throw std::runtime_error("Cannot write execution evidence");
            }
            offset += static_cast<std::size_t>(count);
        }
        if (close(descriptor) != 0) {
            throw std::runtime_error("Cannot close execution evidence");
        }
        fs::rename(temporary, target);
        temporary.clear();
        std::cout << "{\"schema\":\"sister.voice-execution/1.0\"}\n";
        return 0;
    } catch (const std::exception&) {
        if (!temporary.empty() && fs::is_regular_file(temporary) && !fs::is_symlink(temporary)) {
            fs::remove(temporary);
        }
        // Do not expose input text or filesystem paths through subprocess errors.
        std::cerr << "Cannot record execution evidence\n";
        return 1;
    }
}

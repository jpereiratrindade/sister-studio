// Read-only Linux GPU telemetry. Never initializes an inference runtime.
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <nlohmann/json.hpp>

namespace fs = std::filesystem;
using nlohmann::json;

std::optional<std::uint64_t> number(const fs::path& path) {
    std::ifstream input(path);
    std::string value;
    if (!(input >> value)) return {};
    std::string extra;
    if (input >> extra) return {};
    std::uint64_t result{};
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) return {};
    return result;
}

json nullable(std::optional<std::uint64_t> value) {
    return value ? json(*value) : json(nullptr);
}

int argument(const std::string& value, int minimum, int maximum) {
    int result{};
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
        result < minimum || result > maximum) throw std::runtime_error("Argument outside allowed range");
    return result;
}

int main(int argc, char** argv) {
    try {
        fs::path root = "/sys/class/drm";
        int samples = 1, interval = 1000;
        for (int i = 1; i < argc; ++i) {
            const std::string option = argv[i];
            if (option == "--help") {
                std::cout << "sister_gpu_observe [--samples 1..60] [--interval-ms 100..5000] [--sysfs-root PATH]\n"
                             "Read-only telemetry; no GPU kernels, signals or service changes.\n";
                return 0;
            }
            if (i + 1 == argc) throw std::runtime_error("Missing option value");
            const std::string value = argv[++i];
            if (option == "--samples") samples = argument(value, 1, 60);
            else if (option == "--interval-ms") interval = argument(value, 100, 5000);
            else if (option == "--sysfs-root") root = value;
            else throw std::runtime_error("Unknown option");
        }
        std::vector<fs::path> cards;
        if (fs::is_directory(root)) {
            for (const auto& item : fs::directory_iterator(root)) {
                const auto name = item.path().filename().string();
                if (name.starts_with("card") && name.size() > 4 &&
                    name.find_first_not_of("0123456789", 4) == std::string::npos &&
                    fs::is_directory(item.path() / "device")) cards.push_back(item.path());
            }
        }
        std::sort(cards.begin(), cards.end());
        json devices = json::array();
        for (const auto& card : cards) {
            devices.push_back({{"card", card.filename().string()}, {"samples", json::array()}});
        }
        const auto started = std::chrono::steady_clock::now();
        const auto started_unix_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        for (int sample = 0; sample < samples; ++sample) {
            if (sample) std::this_thread::sleep_for(std::chrono::milliseconds(interval));
            for (std::size_t i = 0; i < cards.size(); ++i) {
                const auto device = cards[i] / "device";
                auto busy = number(device / "gpu_busy_percent");
                if (busy && *busy > 100) busy.reset();
                const auto total = number(device / "mem_info_vram_total");
                auto used = number(device / "mem_info_vram_used");
                if (used && total && *used > *total) used.reset();
                const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started).count();
                devices[i]["samples"].push_back({{"elapsed_ms", elapsed_ms}, {"busy_percent", nullable(busy)},
                    {"vram_total_bytes", nullable(total)}, {"vram_used_bytes", nullable(used)}});
            }
        }
        for (auto& device : devices) {
            double sum = 0;
            unsigned valid = 0;
            std::uint64_t peak = 0;
            for (const auto& sample : device["samples"]) {
                if (!sample["busy_percent"].is_null()) {
                    const auto value = sample["busy_percent"].get<std::uint64_t>();
                    sum += static_cast<double>(value);
                    peak = std::max(peak, value);
                    ++valid;
                }
            }
            device["valid_busy_samples"] = valid;
            device["mean_busy_percent"] = valid ? json(sum / valid) : json(nullptr);
            device["peak_busy_percent"] = valid ? json(peak) : json(nullptr);
        }
        std::cout << json({{"schema_version", 1}, {"mode", "observe_only"},
            {"started_unix_ms", started_unix_ms},
            {"scope", "whole_device_not_studio_attribution"}, {"interval_ms", interval},
            {"requested_samples", samples}, {"devices", devices}}).dump(2) << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "GPU observation failed: " << error.what() << '\n';
        return 1;
    }
}

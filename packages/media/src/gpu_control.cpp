#include "sister_media/gpu_control.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
thread_local std::string error_message;
thread_local std::string inventory_result;

std::optional<std::uint64_t> number(const fs::path& path) {
    std::ifstream input(path);
    std::string value, extra;
    if (!(input >> value) || input >> extra) return {};
    std::uint64_t result{};
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) return {};
    return result;
}
int setting(const char* name, int fallback, int minimum, int maximum) {
    const char* raw = std::getenv(name);
    if (!raw) return fallback;
    std::string value(raw);
    int result{};
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
        result < minimum || result > maximum) throw std::runtime_error("invalid_policy");
    return result;
}
std::string nullable(std::optional<std::uint64_t> value) {
    return value ? std::to_string(*value) : "null";
}
bool card_name(const std::string& value) {
    return value.starts_with("card") && value.size() > 4 &&
        value.find_first_not_of("0123456789", 4) == std::string::npos;
}
struct Reading {
    std::optional<std::uint64_t> busy, total, used, temperature, power;
};
Reading read_device(const fs::path& path) {
    Reading result;
    result.busy = number(path / "gpu_busy_percent");
    if (result.busy && *result.busy > 100) result.busy.reset();
    result.total = number(path / "mem_info_vram_total");
    result.used = number(path / "mem_info_vram_used");
    if (result.used && result.total && *result.used > *result.total) result.used.reset();
    if (fs::is_directory(path / "hwmon")) {
        for (const auto& entry : fs::directory_iterator(path / "hwmon")) {
            if (!entry.path().filename().string().starts_with("hwmon")) continue;
            result.temperature = number(entry.path() / "temp1_input");
            result.power = number(entry.path() / "power1_average");
            if (!result.power) result.power = number(entry.path() / "power1_input");
            break;
        }
    }
    return result;
}
std::string reading_json(const Reading& value) {
    return "{\"busy_percent\":" + nullable(value.busy) +
        ",\"vram_total_bytes\":" + nullable(value.total) +
        ",\"vram_used_bytes\":" + nullable(value.used) +
        ",\"temperature_millicelsius\":" + nullable(value.temperature) +
        ",\"power_microwatts\":" + nullable(value.power) + "}";
}
long long unix_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}
void atomic_write(const fs::path& target, const std::string& content) {
    const auto temporary = target.string() + "." + std::to_string(getpid()) + ".tmp";
    const int descriptor = open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (descriptor < 0) throw std::runtime_error("state_unavailable");
    std::size_t offset = 0;
    while (offset < content.size()) {
        const auto count = write(descriptor, content.data() + offset, content.size() - offset);
        if (count <= 0) { close(descriptor); fs::remove(temporary); throw std::runtime_error("state_unavailable"); }
        offset += static_cast<std::size_t>(count);
    }
    const int synced = fsync(descriptor);
    const int closed = close(descriptor);
    if (synced != 0 || closed != 0) { fs::remove(temporary); throw std::runtime_error("state_unavailable"); }
    fs::rename(temporary, target);
}
struct Lease {
    int descriptor = -1;
    int target = 80;
    fs::path device, state;
    std::string card;
    Clock::time_point step, paused;
    bool stepping = false, pausing = false;
    long long active_us = 0, paused_us = 0, steps = 0;
    Clock::time_point last_report{};
    ~Lease() { if (descriptor >= 0) close(descriptor); }
    void report(const char* phase, bool force = false) {
        const auto now = Clock::now();
        if (!force && now - last_report < std::chrono::seconds(1)) return;
        atomic_write(state / "control.json", "{\"schema\":\"sister.gpu-control/1.0\",\"phase\":\"" +
            std::string(phase) + "\",\"updated_at_unix_ms\":" + std::to_string(unix_ms()) +
            ",\"pid\":" + std::to_string(getpid()) + ",\"card\":\"" + card +
            "\",\"target_duty_percent\":" + std::to_string(target) +
            ",\"active_microseconds\":" + std::to_string(active_us) +
            ",\"paused_microseconds\":" + std::to_string(paused_us) +
            ",\"completed_steps\":" + std::to_string(steps) +
            ",\"metrics\":" + reading_json(read_device(device)) + "}");
        last_report = now;
    }
};
} // namespace

extern "C" const char* sister_gpu_last_error() { return error_message.c_str(); }

extern "C" void* sister_gpu_acquire(const char* drm_root, const char* state_directory) {
    error_message.clear();
    auto lease = std::make_unique<Lease>();
    try {
        if (!drm_root || !state_directory) throw std::runtime_error("invalid_paths");
        const char* selected = std::getenv("SISTER_GPU_DRM_CARD");
        if (!selected || !card_name(selected)) throw std::runtime_error("device_not_configured");
        lease->card = selected;
        lease->device = fs::path(drm_root) / selected / "device";
        lease->target = setting("SISTER_GPU_DUTY_PERCENT", 80, 10, 100);
        const auto reserve = static_cast<std::uint64_t>(setting("SISTER_GPU_RESERVE_MIB", 2048, 256, 65536)) * 1048576;
        const auto maximum_busy = setting("SISTER_GPU_ADMIT_BELOW_PERCENT", 90, 1, 100);
        lease->state = state_directory;
        if (fs::is_symlink(lease->state)) throw std::runtime_error("invalid_state_directory");
        fs::create_directories(lease->state);
        fs::permissions(lease->state, fs::perms::owner_all);
        lease->descriptor = open((lease->state / "admission.lock").c_str(), O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (lease->descriptor < 0) throw std::runtime_error("lock_unavailable");
        if (flock(lease->descriptor, LOCK_EX | LOCK_NB) != 0) throw std::runtime_error("inference_busy");
        const auto reading = read_device(lease->device);
        if (!reading.busy || !reading.total || !reading.used) throw std::runtime_error("telemetry_unavailable");
        if (*reading.total - *reading.used < reserve) throw std::runtime_error("vram_pressure");
        if (*reading.busy >= static_cast<unsigned>(maximum_busy)) throw std::runtime_error("gpu_pressure");
        lease->report("admitted", true);
        return lease.release();
    } catch (const fs::filesystem_error&) {
        error_message = "state_or_telemetry_unavailable";
        return nullptr;
    } catch (const std::exception& error) { error_message = error.what(); return nullptr; }
}
extern "C" int sister_gpu_step_begin(void* handle) {
    if (!handle) return -1;
    try {
        auto& lease = *static_cast<Lease*>(handle);
        lease.step = Clock::now();
        lease.stepping = true;
        return 0;
    } catch (...) { return -1; }
}
extern "C" long long sister_gpu_step_end(void* handle) {
    if (!handle) return -1;
    try {
        auto& lease = *static_cast<Lease*>(handle);
        if (!lease.stepping) return -1;
        const auto now = Clock::now();
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - lease.step).count();
        lease.active_us += elapsed;
        ++lease.steps;
        lease.stepping = false;
        lease.paused = now;
        lease.pausing = true;
        lease.report("pacing");
        return elapsed * (100 - lease.target) / lease.target;
    } catch (...) { return -1; }
}
extern "C" int sister_gpu_resume(void* handle) {
    if (!handle) return -1;
    try {
        auto& lease = *static_cast<Lease*>(handle);
        if (!lease.pausing) return -1;
        lease.paused_us += std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - lease.paused).count();
        lease.pausing = false;
        lease.report("running");
        return 0;
    } catch (...) { return -1; }
}
extern "C" void sister_gpu_release(void* handle) {
    if (!handle) return;
    std::unique_ptr<Lease> lease(static_cast<Lease*>(handle));
    try { lease->report("released", true); } catch (...) { /* Keep the OS lease until cleanup. */ }
}
extern "C" const char* sister_gpu_inventory(const char* drm_root) {
    try {
        if (!drm_root) throw std::runtime_error("invalid_root");
        std::vector<fs::path> cards;
        if (fs::is_directory(drm_root)) {
            for (const auto& item : fs::directory_iterator(drm_root)) {
                if (card_name(item.path().filename().string()) && fs::is_directory(item.path() / "device")) cards.push_back(item.path());
            }
        }
        std::sort(cards.begin(), cards.end());
        std::ostringstream out;
        out << "{\"schema\":\"sister.gpu-usage/1.0\",\"sampled_at_unix_ms\":" << unix_ms()
            << ",\"scope\":\"whole_device_not_studio_attribution\",\"devices\":[";
        bool first = true;
        for (const auto& card : cards) {
            if (!first) out << ',';
            first = false;
            out << "{\"card\":\"" << card.filename().string() << "\",\"metrics\":" << reading_json(read_device(card / "device")) << '}';
        }
        out << "]}";
        inventory_result = out.str();
    } catch (...) { inventory_result = "{\"schema\":\"sister.gpu-usage/1.0\",\"error\":\"telemetry_unavailable\",\"devices\":[]}"; }
    return inventory_result.c_str();
}

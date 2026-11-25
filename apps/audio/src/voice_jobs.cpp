// Local voice execution state. No text, reference audio or credentials are stored here.
#include <chrono>
#include <cerrno>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <regex>
#include <stdexcept>
#include <string>
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {
std::string read(const fs::path& path) {
    std::ifstream stream(path);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
void write(const fs::path& path, const std::string& value) {
    const auto temporary = path.string() + "." + std::to_string(getpid()) + ".tmp";
    std::ofstream stream(temporary);
    stream << value;
    stream.close();
    if (!stream) {
        throw std::runtime_error("Cannot write execution state");
    }
    fs::rename(temporary, path);
}
bool uuid(const std::string& value) {
    static const std::regex pattern("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}");
    return std::regex_match(value, pattern);
}
long long now() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch()).count();
}
bool running(const std::string& state) {
    return state == "running" || state == "cancelling";
}
std::string status(const fs::path& directory, const std::string& id) {
    auto state = read(directory / "state");
    if (state.empty()) {
        return "null";
    }
    if (running(state)) {
        const auto pid = std::stoi(read(directory / "pid"));
        if (pid <= 1 || (kill(pid, 0) != 0 && errno == ESRCH)) {
            state = "failed";
            write(directory / "state", state);
            write(directory / "finished", std::to_string(now()));
        }
    }
    const auto progress = read(directory / "progress.json");
    const auto result = state == "completed" ? read(directory / "result.json") : "";
    return "{\"id\":\"" + id + "\",\"status\":\"" + state + "\",\"started_at\":" +
           read(directory / "started") + ",\"progress\":" + (progress.empty() ? "null" : progress) +
           ",\"result\":" + (result.empty() ? "null" : result) + "}";
}
class Lock {
    int descriptor_;
  public:
    explicit Lock(const fs::path& path) : descriptor_(open(path.c_str(), O_CREAT | O_RDWR, 0600)) {
        if (descriptor_ == -1 || flock(descriptor_, LOCK_EX) != 0) {
            throw std::runtime_error("Cannot lock execution state");
        }
    }
    ~Lock() {
        close(descriptor_);
    }
};
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 4) {
            throw std::runtime_error("Expected root, owner and action");
        }
        const fs::path root(argv[1]);
        const std::string owner(argv[2]), action(argv[3]);
        if (!uuid(owner)) {
            throw std::runtime_error("Invalid owner");
        }
        const auto owner_root = root / owner;
        fs::create_directories(owner_root);
        fs::permissions(owner_root, fs::perms::owner_all);
        const Lock lock(owner_root / ".lock");
        // Terminal operational state expires after 24h; generated media has its own lifecycle.
        for (const auto& entry : fs::directory_iterator(owner_root)) {
            if (!entry.is_directory() || !uuid(entry.path().filename().string())) {
                continue;
            }
            const auto state = read(entry.path() / "state");
            const auto finished = read(entry.path() / "finished");
            if (!running(state) && !finished.empty() && now() - std::stoll(finished) > 86400) {
                fs::remove_all(entry.path());
            }
        }
        if (action == "active") {
            const auto id = read(owner_root / "active");
            std::cout << (uuid(id) ? status(owner_root / id, id) : "null") << '\n';
            return 0;
        }
        if (argc < 5 || !uuid(argv[4])) {
            throw std::runtime_error("Invalid execution id");
        }
        const std::string id(argv[4]);
        const auto directory = owner_root / id;
        if (action == "start") {
            if (argc != 6 || std::stoi(argv[5]) <= 1) {
                throw std::runtime_error("Invalid process");
            }
            const auto active_id = read(owner_root / "active");
            if (uuid(active_id)) {
                status(owner_root / active_id, active_id);
                if (running(read(owner_root / active_id / "state"))) {
                    std::cout << status(owner_root / active_id, active_id) << '\n';
                    return 73;
                }
            }
            if (fs::exists(directory)) {
                return 73;
            }
            fs::create_directory(directory);
            fs::permissions(directory, fs::perms::owner_all);
            write(directory / "pid", argv[5]);
            write(directory / "started", std::to_string(now()));
            write(directory / "state", "running");
            write(owner_root / "active", id);
        } else if (action == "status") {
            // Read below, while holding the owner's lock.
        } else if (action == "cancel") {
            if (running(read(directory / "state"))) {
                write(directory / "cancel", "1");
                write(directory / "state", "cancelling");
            }
        } else if (action == "complete" || action == "fail") {
            if (!running(read(directory / "state"))) {
                throw std::runtime_error("Execution is not running");
            }
            if (action == "complete" && !fs::exists(directory / "cancel")) {
                const std::string result{std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>()};
                if (result.empty() || result.size() > (root.filename() == "transcription_jobs" ? 16 * 1048576 : 1048576)) {
                    throw std::runtime_error("Invalid result");
                }
                write(directory / "result.json", result);
                write(directory / "state", "completed");
            } else {
                write(directory / "state", fs::exists(directory / "cancel") ? "cancelled" : "failed");
            }
            write(directory / "finished", std::to_string(now()));
        } else {
            throw std::runtime_error("Unknown action");
        }
        std::cout << status(directory, id) << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

// Local execution state and owner-scoped transcription results/listening audio.
#include "sister_audio/voice_speakers.hpp"
#include "voice_review.hpp"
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
#include <algorithm>
#include <vector>

namespace fs = std::filesystem;

namespace {
std::string read(const fs::path& path) {
    std::ifstream stream(path);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
void write(const fs::path& path, const std::string& value) {
    const auto temporary = path.string() + "." + std::to_string(getpid()) + ".tmp";
    const auto fd=open(temporary.c_str(),O_CREAT|O_EXCL|O_WRONLY,0600);
    if(fd<0)throw std::runtime_error("Cannot create private state");
    close(fd);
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
std::string status(const fs::path& directory, const std::string& id, bool include_result = true) {
    if (fs::is_symlink(directory)) return "null";
    auto state = read(directory / "state");
    if (state.empty()) {
        return "null";
    }
    if (running(state)) {
        const auto pid = std::stoi(read(directory / "pid"));
        if (pid <= 1 || (kill(pid, 0) != 0 && errno == ESRCH)) {
            state = "failed";
            fs::remove(directory / "audio.wav");
            write(directory / "state", state);
            write(directory / "finished", std::to_string(now()));
        }
    }
    const auto progress = read(directory / "progress.json");
    auto result = include_result && state == "completed" ? read(directory / "result.json") : "";
    if(!result.empty()) {
        auto data=nlohmann::json::parse(result);
        if(!fs::is_symlink(directory/"review.json") && fs::is_regular_file(directory/"review.json"))
            sister_audio::apply_review(data,nlohmann::json::parse(read(directory/"review.json")));
        if(data.contains("speaker_analysis")) {
            sister_audio::suggest_speaker_context(data["speaker_analysis"]);
            data["srt"]=sister_audio::speaker_srt(data["speaker_analysis"]);
        }
        result=data.dump();
    }
    return "{\"id\":\"" + id + "\",\"status\":\"" + state + "\",\"started_at\":" +
           read(directory / "started") + ",\"progress\":" + (progress.empty() ? "null" : progress) +
           ",\"audio_available\":" + (state == "completed" && !fs::is_symlink(directory / "audio.wav") && fs::is_regular_file(directory / "audio.wav") ? "true" : "false") +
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
        if (fs::is_symlink(owner_root)) throw std::runtime_error("Invalid owner directory");
        fs::create_directories(owner_root);
        fs::permissions(owner_root, fs::perms::owner_all);
        const Lock lock(owner_root / ".lock");
        // Terminal operational state expires after 24h; generated media has its own lifecycle.
        for (const auto& entry : fs::directory_iterator(owner_root)) {
            if (entry.is_symlink() || !entry.is_directory() || !uuid(entry.path().filename().string())) {
                continue;
            }
            const auto state = read(entry.path() / "state");
            const auto finished = read(entry.path() / "finished");
            if (!(root.filename() == "transcription_jobs" && state == "completed") &&
                !running(state) && !finished.empty() && now() - std::stoll(finished) > 86400) {
                fs::remove_all(entry.path());
            }
        }
        if (action == "list" && root.filename() == "transcription_jobs") {
            std::vector<std::pair<long long, std::string>> jobs;
            for (const auto& entry : fs::directory_iterator(owner_root)) {
                if (entry.is_symlink() || !entry.is_directory() || !uuid(entry.path().filename().string())) continue;
                const auto started = read(entry.path() / "started");
                if (!started.empty()) jobs.emplace_back(std::stoll(started), entry.path().filename().string());
            }
            std::sort(jobs.rbegin(), jobs.rend());
            std::cout << '[';
            bool first = true;
            for (const auto& job : jobs) {
                if (!first) std::cout << ',';
                first = false;
                std::cout << status(owner_root / job.second, job.second, false);
            }
            std::cout << "]\n";
            return 0;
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
        if (fs::is_symlink(directory)) throw std::runtime_error("Invalid execution directory");
        if(action=="save-review" && root.filename()=="transcription_jobs") {
            if(read(directory/"state")!="completed" || fs::is_symlink(directory/"result.json") || fs::is_symlink(directory/"review.json"))return 76;
            std::string body;char buffer[4096];
            while(std::cin.read(buffer,sizeof(buffer))||std::cin.gcount()) {body.append(buffer,static_cast<std::size_t>(std::cin.gcount()));if(body.size()>2*1048576)return 74;}
            try {
                const auto input=nlohmann::json::parse(body);
                const auto previous=fs::exists(directory/"review.json")?nlohmann::json::parse(read(directory/"review.json")).at("version").get<unsigned>():0u;
                if(input.at("version").get<unsigned>()!=previous)return 75;
                auto review=sister_audio::validate_review(input,nlohmann::json::parse(read(directory/"result.json")));
                review["version"]=previous+1;
                write(directory/"review.json",review.dump());
                fs::permissions(directory/"review.json",fs::perms::owner_read|fs::perms::owner_write);
                std::cout<<"{\"version\":"<<previous+1<<"}\n";
                return 0;
            } catch(const std::exception&) {return 74;}
        }
        if (action == "attach-audio" && root.filename() == "transcription_jobs") {
            if (argc != 7) throw std::runtime_error("Expected normalized audio and voice root");
            const auto state = read(directory / "state");
            if (state != "running" && state != "completed") throw std::runtime_error("Execution cannot retain audio");
            const auto source = fs::canonical(argv[5]);
            const auto allowed = fs::canonical(fs::path(argv[6]) / owner);
            const auto source_job=source.parent_path();
            const bool retained_source=source.filename()=="audio.wav" && uuid(source_job.filename().string()) &&
                source_job.parent_path()==fs::canonical(owner_root) && read(source_job/"state")=="completed";
            if ((source.parent_path() != allowed && !retained_source) || !fs::is_regular_file(source) || fs::file_size(source) > 512 * 1048576ULL)
                throw std::runtime_error("Invalid audio scope");
            std::ifstream audio(source, std::ios::binary);
            char header[12]{}; audio.read(header, sizeof(header));
            if (audio.gcount() != 12 || std::string(header,4) != "RIFF" || std::string(header+8,4) != "WAVE")
                throw std::runtime_error("Expected normalized WAV");
            if (fs::exists(directory / "audio.wav")) throw std::runtime_error("Audio already retained");
            const auto temporary = directory / "audio.pending.wav";
            bool copied = false;
            try {
                fs::copy_file(source, temporary);
                copied = true;
                fs::permissions(temporary, fs::perms::owner_read | fs::perms::owner_write);
                fs::rename(temporary, directory / "audio.wav");
            } catch (...) { if (copied) fs::remove(temporary); throw; }
            std::cout << status(directory, id) << '\n';
            return 0;
        }
        if (action == "delete" && root.filename() == "transcription_jobs") {
            status(directory, id, false);
            if (running(read(directory / "state"))) return 73;
            fs::remove_all(directory);
            if (read(owner_root / "active") == id) fs::remove(owner_root / "active");
            std::cout << "null\n";
            return 0;
        }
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
                fs::remove(directory / "audio.wav");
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

#pragma once
// EXP01-B: one private, on-demand model worker, no new listener.
#include <chrono>
#include <cerrno>
#include <iterator>
#include <utility>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <stdexcept>
#include <string>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
namespace sister_audio::intelligence {
namespace fs = std::filesystem;
struct Reply { int status; std::string body; };
inline Reply error(int status, const char* code) {
    return {status, std::string("{\"error\":\"") + code + "\"}"};
}
inline bool local_request(bool loopback, const std::map<std::string, std::string>& headers) {
    auto host = headers.find("host");
    auto origin = headers.find("origin");
    auto marker = headers.find("x-sis-audio");
    return loopback && host != headers.end() &&
        std::regex_match(host->second, std::regex("(127\\.0\\.0\\.1|localhost)(:[0-9]{1,5})?")) &&
        headers.count("x-forwarded-proto") == 0 &&
        marker != headers.end() && marker->second == "exp01-b" &&
        (origin == headers.end() || origin->second == "http://" + host->second);
}
inline void put(const fs::path& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.close();
    if (!out) throw std::runtime_error("write");
}
class Coordinator {
    fs::path root_, dir_;
    pid_t child_ = -1;
    std::string token_;
    bool pending_ = false;
    void cleanup() noexcept {
        std::error_code ec;
        if (!dir_.empty()) fs::remove_all(dir_, ec);
        dir_.clear(); token_.clear(); pending_ = false;
    }
    void reap() {
        if (child_ <= 0) return;
        int status = 0;
        const auto result = waitpid(child_, &status, WNOHANG);
        if (result == child_ || (result < 0 && errno == ECHILD)) { child_ = -1; cleanup(); }
    }
    bool active() {
        return pending_ && !fs::is_regular_file(dir_ / "result.json");
    }
    void start() {
        auto runtime = root_ / "var/audio/intelligence";
        auto pattern = (runtime / "session-XXXXXX").string();
        if (!mkdtemp(pattern.data())) throw std::runtime_error("session");
        dir_ = pattern;
        auto python = (runtime / ".venv-rocm/bin/python").string();
        auto script = (root_ / "services/audio/intelligence_worker.py").string();
        auto parent = std::to_string(getpid());
        auto directory = dir_.string();
        char* argv[] = {python.data(), script.data(), directory.data(), parent.data(), nullptr};
        // Worker owns model/lease. The parent never imports Python or waits for inference.
        int rc = posix_spawn(&child_, python.c_str(), nullptr, nullptr, argv, environ);
        if (rc != 0) { child_ = -1; cleanup(); throw std::runtime_error("spawn"); }
    }
public:
    explicit Coordinator(fs::path root) : root_(std::move(root)) {}
    ~Coordinator() { stop(); }
    Coordinator(const Coordinator&) = delete;
    Coordinator& operator=(const Coordinator&) = delete;
    void stop() noexcept {
        reap();
        if (child_ > 0) {
            kill(child_, SIGTERM);
            for (int i = 0; i < 20; ++i) {
                int status = 0;
                const auto result = waitpid(child_, &status, WNOHANG);
                if (result == child_ || (result < 0 && errno == ECHILD)) { child_ = -1; break; }
                usleep(10000);
            }
            if (child_ > 0) {
                kill(child_, SIGKILL);
                while (waitpid(child_, nullptr, 0) < 0 && errno == EINTR) {}
                child_ = -1;
            }
        }
        cleanup();
    }
    Reply handle(const std::string& method, const std::string& path,
                 const std::string& body, const std::map<std::string,std::string>& headers) {
        reap();
        const bool configured = fs::is_regular_file(root_ / "services/audio/intelligence_worker.py") &&
            fs::is_regular_file(root_ / "var/audio/intelligence/.venv-rocm/bin/python");
        const auto token = headers.find("x-sis-job");
        if (method == "GET" && path == "/api/sound-lab/intelligence/status") {
            return {200, std::string("{\"available\":") + (configured ? "true" : "false") +
                         ",\"resident_process\":" + (child_ > 0 ? "true" : "false") +
                         ",\"busy\":" + (active() ? "true" : "false") + "}"};
        }
        if (token == headers.end() || !std::regex_match(token->second, std::regex("[a-f0-9]{32}")))
            return error(400, "INVALID_JOB");
        if (method == "GET" && path == "/api/sound-lab/intelligence/result") {
            if (!pending_ || token->second != token_) return error(404, "JOB_NOT_FOUND");
            if (active()) return {202, "{\"state\":\"running\"}"};
            const auto result = dir_ / "result.json";
            if (fs::file_size(result) > 1048576) return error(503, "INVALID_RESULT");
            std::ifstream in(result, std::ios::binary);
            std::string data((std::istreambuf_iterator<char>(in)), {});
            if (!in || data.empty()) return error(503, "INVALID_RESULT");
            return {200, data};
        }
        if (method == "POST" && path == "/api/sound-lab/intelligence/unload") {
            if (active()) return error(409, "BUSY");
            stop();
            return {200, "{\"state\":\"stopped\"}"};
        }
        if (method != "POST" || path != "/api/sound-lab/intelligence/analyze")
            return error(404, "NOT_FOUND");
        if (!configured) return error(503, "RUNTIME_MISSING");
        if (active()) return error(409, "BUSY");
        auto prompt = headers.find("x-sis-prompt");
        auto mode = headers.find("x-sis-mode");
        if (body.size() < 44 || body.size() > 8U*1024*1024 ||
            body.substr(0,4) != "RIFF" || body.substr(8,4) != "WAVE" ||
            prompt == headers.end() || prompt->second.size() > 4096 ||
            mode == headers.end() || (mode->second != "dsp" && mode->second != "semantic"))
            return error(400, "INVALID_WAV_OR_REQUEST");
        try {
            if (child_ <= 0) start();
            fs::remove(dir_ / "result.json");
            put(dir_ / "audio.wav", body);
            put(dir_ / "prompt", prompt->second);
            put(dir_ / "request.tmp", mode->second);
            fs::rename(dir_ / "request.tmp", dir_ / "request");
            token_ = token->second;
            pending_ = true;
            return {202, "{\"state\":\"running\"}"};
        } catch (...) {
            stop();
            return error(503, "WORKER_UNAVAILABLE");
        }
    }
};
}

#include "sister_media/capabilities.hpp"
#include "sister_audio/voice_fidelity.hpp"
#include "sister_audio/voice_quality.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <regex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>
#include <openssl/evp.h>

namespace fs = std::filesystem;
using nlohmann::json;
namespace {
long long now() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
std::string read(const fs::path& path) {
    if (fs::file_size(path) > 8 * 1024 * 1024) { throw std::runtime_error("Input too large"); }
    std::ifstream stream(path);
    if (!stream) { throw std::runtime_error("Cannot read evidence"); }
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
void save(const fs::path& target, const json& value) {
    const fs::path temporary = target.string() + "." + std::to_string(getpid()) + ".tmp";
    const auto content = value.dump(2) + '\n';
    const int fd = open(temporary.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW, 0600);
    if (fd < 0) { throw std::runtime_error("Cannot create report"); }
    std::size_t offset = 0;
    while (offset < content.size()) {
        const auto count = write(fd, content.data() + offset, content.size() - offset);
        if (count < 0 && errno == EINTR) { continue; }
        if (count <= 0) { close(fd); fs::remove(temporary); throw std::runtime_error("Cannot write report"); }
        offset += static_cast<std::size_t>(count);
    }
    if (close(fd) != 0) { fs::remove(temporary); throw std::runtime_error("Cannot close report"); }
    fs::rename(temporary, target);
}
std::string sha256(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) { throw std::runtime_error("Cannot hash audio"); }
    auto* context = EVP_MD_CTX_new();
    if (!context) { throw std::runtime_error("Cannot hash audio"); }
    EVP_DigestInit_ex(context, EVP_sha256(), nullptr);
    char buffer[65536];
    while (input.read(buffer, sizeof(buffer)) || input.gcount()) {
        EVP_DigestUpdate(context, buffer, static_cast<std::size_t>(input.gcount()));
    }
    unsigned char digest[EVP_MAX_MD_SIZE]; unsigned size = 0;
    EVP_DigestFinal_ex(context, digest, &size); EVP_MD_CTX_free(context);
    if (!input.eof()) { throw std::runtime_error("Cannot hash audio"); }
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (unsigned i = 0; i < size; ++i) { result += hex[digest[i] >> 4]; result += hex[digest[i] & 15]; }
    return result;
}
int process(const std::vector<std::string>& arguments, const fs::path& output, int limit) {
    const int out = open(output.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
    if (out < 0) { throw std::runtime_error("Cannot start analysis"); }
    auto resolved = arguments;
    if (!resolved.empty() && (resolved[0] == "ffmpeg" || resolved[0] == "ffprobe")) resolved[0] = sister_media::MediaCapabilityManager::executable(resolved[0]);
    std::vector<char*> argv;
    for (const auto& argument : resolved) { argv.push_back(const_cast<char*>(argument.c_str())); }
    argv.push_back(nullptr);
    const auto pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
        dup2(out, STDOUT_FILENO);
        const int null = open("/dev/null", O_WRONLY);
        dup2(null, STDERR_FILENO); close(out); close(null);
        execvp(argv[0], argv.data()); _exit(127);
    }
    close(out);
    if (pid < 0) { throw std::runtime_error("Cannot start analysis"); }
    setpgid(pid, pid);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(limit);
    int status = 0;
    while (true) {
        const auto result = waitpid(pid, &status, WNOHANG);
        if (result == pid) { return WIFEXITED(status) ? WEXITSTATUS(status) : 1; }
        if (result < 0 && errno != EINTR) { throw std::runtime_error("Analysis process lost"); }
        if (std::chrono::steady_clock::now() > deadline) {
            kill(-pid, SIGKILL); waitpid(pid, &status, 0); return 124;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}
struct Lock {
    int fd;
    explicit Lock(const fs::path& path) : fd(open(path.c_str(), O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600)) {
        if (fd < 0 || flock(fd, LOCK_EX | LOCK_NB) != 0) {
            if (fd >= 0) { close(fd); }
            fd = -1;
        }
    }
    ~Lock() { if (fd >= 0) { close(fd); } }
};
struct Work {
    fs::path path;
    explicit Work(const fs::path& root, const std::string& id) {
        const auto prefix = "." + id + ".fidelity-";
        for (const auto& entry : fs::directory_iterator(root)) {
            if (entry.path().filename().string().starts_with(prefix)) { fs::remove_all(entry.path()); }
        }
        auto pattern = (root / (prefix + "XXXXXX")).string();
        std::vector<char> name(pattern.begin(), pattern.end()); name.push_back('\0');
        if (!mkdtemp(name.data())) { throw std::runtime_error("Cannot create analysis workspace"); }
        path = name.data();
    }
    ~Work() { std::error_code error; fs::remove_all(path, error); }
};
void progress(const fs::path& cancel, std::size_t complete, std::size_t total) {
    if (cancel.empty()) { return; }
    auto value = json::parse(read(cancel.parent_path() / "progress.json"));
    value["phase"] = "analyzing_output"; value["analyzed_segments"] = complete;
    value["analysis_total_segments"] = total; value["percent"] = nullptr;
    value["updated_at"] = now();
    save(cancel.parent_path() / "progress.json", value);
}
}

// root owner generation analyze|review socket [cancel-file]
int main(int argc, char** argv) {
    try {
        static const std::regex uuid("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}");
        if (argc < 6 || !std::regex_match(argv[2], uuid) || !std::regex_match(argv[3], uuid)) {
            throw std::runtime_error("Invalid analysis arguments");
        }
        const auto root = fs::canonical(argv[1]);
        const auto owner = fs::canonical(root / argv[2]);
        if (owner.parent_path() != root || owner.filename() != argv[2]) { throw std::runtime_error("Invalid owner"); }
        const std::string id = argv[3], action = argv[4];
        const auto wav = owner / (id + ".wav"), target = owner / (id + ".fidelity.json");
        const auto execution_path = owner / (id + ".execution.json");
        if (fs::is_symlink(wav) || fs::is_symlink(target) || fs::is_symlink(execution_path)) {
            throw std::runtime_error("Invalid artifact");
        }
        const Lock lock(owner / (id + ".fidelity.lock"));
        if (lock.fd < 0) { std::cerr << "Analysis busy\n"; return 73; }
        if (action == "approve") {
            auto report = json::parse(read(target));
            if (sha256(wav) != report.at("audio_sha256").get<std::string>()) { throw std::runtime_error("Audio changed"); }
            if (report.at("segments").empty()) { return 65; }
            for (const auto& segment : report.at("segments")) {
                const auto state = segment.at("human_review").value("status", "pending");
                if (state != "no_issue_heard" && state != "asr_error") {
                    std::cout << "{\"error\":\"listening_review_required\"}\n"; return 65;
                }
            }
            report["human_approval"] = {{"status", "approved_by_operator"}, {"updated_at_unix", now()}};
            save(target, report);
            std::cout << "{\"status\":\"approved_by_operator\"}\n"; return 0;
        }
        if (action == "review") {
            std::string input;
            char buffer[1024];
            while (std::cin.read(buffer, sizeof(buffer)) || std::cin.gcount()) {
                input.append(buffer, static_cast<std::size_t>(std::cin.gcount()));
                if (input.size() > 16384) { throw std::runtime_error("Review too large"); }
            }
            const auto request = json::parse(input);
            auto report = json::parse(read(target));
            if (sha256(wav) != report.at("audio_sha256").get<std::string>()) { throw std::runtime_error("Audio changed"); }
            const auto index = request.at("segment_index").get<std::size_t>();
            const auto status = request.at("status").get<std::string>();
            const auto notes = request.value("notes", std::string());
            if (index >= report.at("segments").size() || notes.size() > 8000 ||
                (status != "pending" && status != "speech_error" && status != "asr_error" &&
                 status != "no_issue_heard" && status != "uncertain")) { throw std::runtime_error("Invalid review"); }
            report["segments"][index]["human_review"] = {{"status", status}, {"notes", notes}, {"updated_at_unix", now()}};
            report["human_approval"] = {{"status", "pending"}};
            save(target, report);
            std::cout << "{\"status\":\"saved\"}\n"; return 0;
        }
        if (action != "analyze") { throw std::runtime_error("Invalid action"); }
        const auto socket = fs::absolute(argv[5]);
        json prior = nullptr;
        fs::path cancel;
        if (argc > 6 && std::string(argv[6]).size()) {
            cancel = fs::absolute(argv[6]);
            const auto job = fs::canonical(cancel.parent_path());
            if (cancel.filename() != "cancel" || !std::regex_match(job.filename().string(), uuid) ||
                job.parent_path() != fs::canonical(socket.parent_path() / "voice_jobs" / argv[2])) {
                throw std::runtime_error("Invalid cancellation control");
            }
        }
        const auto audio = sister_audio::measure_voice_audio(wav);
        const auto digest = sha256(wav);
        const auto execution_digest = sha256(execution_path);
        if (fs::exists(target)) {
            prior = json::parse(read(target));
            if (prior.at("audio_sha256") != digest || prior.at("execution_sha256") != execution_digest) { throw std::runtime_error("Audio changed"); }
            // Preserve existing ASR evidence and human reviews. No silent reruns.
            if (prior.at("status") == "complete") {
                std::cout << "{\"status\":\"complete\"}\n"; return 0;
            }
        }
        const auto execution = json::parse(read(execution_path));
        if (execution.at("generation_id") != id || execution.at("schema") != "sister.voice-execution/1.0") {
            throw std::runtime_error("Mismatched execution evidence");
        }
        const auto& sources = execution.at("segments");
        if (!sources.is_array() || sources.empty() || sources.size() > 1000) { throw std::runtime_error("Invalid segments"); }
        double end = 0;
        for (const auto& source : sources) {
            const double duration = source.at("duration_seconds").get<double>();
            const double pause = source.at("pause_after_seconds").get<double>();
            if (!std::isfinite(duration) || !std::isfinite(pause) || duration <= 0 || pause < 0) {
                throw std::runtime_error("Invalid segment timeline");
            }
            end += duration + pause;
        }
        if (std::abs(end - audio.duration) > .02) { throw std::runtime_error("Audio timeline mismatch"); }
        Work work(owner, id);
        json segments = json::array();
        std::size_t evaluated = 0;
        double offset = 0;
        for (const auto& source : sources) {
            const double duration = source.at("duration_seconds");
            const auto text = source.at("text").get<std::string>();
            json segment = {{"expected_text", text}, {"start_seconds", offset}, {"end_seconds", offset + duration},
                            {"status", "unavailable"}, {"reason", "asr_unavailable"},
                            {"pronunciation", "unresolved_requires_listening"},
                            {"human_review", {{"status", "pending"}, {"notes", ""}}}};
            try {
                progress(cancel, segments.size(), sources.size());
                if (!prior.is_null() && segments.size() < prior.at("segments").size() &&
                    prior["segments"][segments.size()].value("status", "unavailable") != "unavailable" &&
                    prior["segments"][segments.size()].value("status", "unavailable") != "asr_empty") {
                    segment = prior["segments"][segments.size()];
                    ++evaluated;
                }
                else if (!cancel.empty() && fs::exists(cancel)) { segment["reason"] = "analysis_cancelled"; }
                else {
                    const auto clip = work.path / "segment.wav";
                    if (process({"ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-y", "-i", wav.string(),
                                 "-ss", std::to_string(offset), "-t", std::to_string(duration),
                                 "-ac", "1", "-ar", "24000", "-c:a", "pcm_s16le", clip.string()}, work.path / "ffmpeg.out", 60) != 0) {
                        throw std::runtime_error("Cannot extract segment");
                    }
                    // No script, names or initial prompt is supplied to the recognizer.
                    save(work.path / "request.json", {{"audio_path", clip.string()}, {"language", "portuguese"}, {"word_timestamps", true}});
                    const auto response = work.path / "asr.json";
                    const int code = process({"curl", "--silent", "--fail", "--noproxy", "*", "--max-time", "1800",
                        "--unix-socket", socket.string(), "-H", "Content-Type: application/json", "--data-binary",
                        "@" + (work.path / "request.json").string(), "http://worker/transcribe"}, response, 1810);
                    if (code == 0) {
                        segment = sister_audio::analyze_voice_segment(text, json::parse(read(response)), offset, duration);
                        if (segment["status"] != "asr_empty") { ++evaluated; }
                    }
                }
            } catch (const std::exception&) { segment["reason"] = "analysis_failed"; }
            if (!prior.is_null() && segments.size() < prior.at("segments").size()) {
                segment["human_review"] = prior["segments"][segments.size()]["human_review"];
            }
            segment["segment_index"] = segments.size();
            segments.push_back(segment);
            offset += duration + source.at("pause_after_seconds").get<double>();
        }
        const std::string status = evaluated == sources.size() ? "complete" : evaluated ? "partial" : "unavailable";
        const json report = {{"schema", "sister.voice-fidelity/1.0"}, {"generation_id", id}, {"status", status},
            {"human_approval", {{"status", "pending"}}},
            {"created_at_unix", now()}, {"audio_sha256", digest}, {"audio_duration_seconds", audio.duration},
            {"execution_sha256", execution_digest}, {"segments", segments},
            {"pronunciation", "unresolved_requires_listening"}, {"linguistic_approval", nullptr},
            {"limitations", {"ASR is fallible and may hide pronunciation errors or introduce substitutions",
                             "Word intervals are ASR estimates, not validated acoustic alignment",
                             "Deletions have no exact timestamp; neighbor windows or entire segments are provided",
                             "Zero WER does not establish correct pronunciation"}}};
        if (sha256(wav) != digest || sha256(execution_path) != execution_digest) { throw std::runtime_error("Evidence changed during analysis"); }
        save(target, report);
        progress(cancel, sources.size(), sources.size());
        std::cout << "{\"status\":\"" << status << "\"}\n";
        return 0;
    } catch (const std::exception&) {
        std::cerr << "Cannot analyze generated audio\n"; return 1;
    }
}

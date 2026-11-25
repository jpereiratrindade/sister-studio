#include "sister_audio/voice_speakers.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <stdexcept>
#include <vector>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;
using nlohmann::json;
namespace {
std::string read(std::istream& stream, std::size_t limit) {
    std::string result;
    char buffer[4096];
    while (stream.read(buffer, sizeof(buffer)) || stream.gcount()) {
        result.append(buffer, static_cast<std::size_t>(stream.gcount()));
        if (result.size() > limit) { throw std::runtime_error("Input too large"); }
    }
    return result;
}
struct Work {
    fs::path path;
    explicit Work(const fs::path& owner) {
        auto pattern = (owner / ".speakers-XXXXXX").string();
        std::vector<char> name(pattern.begin(), pattern.end()); name.push_back('\0');
        if (!mkdtemp(name.data())) { throw std::runtime_error("Cannot create workspace"); }
        path = name.data();
    }
    ~Work() { std::error_code error; fs::remove_all(path, error); }
};
json infer(const Work& work, const std::string& socket, const std::string& endpoint, const json& request) {
    const auto input = work.path / "request.json";
    {
        std::ofstream file(input);
        file << request.dump();
        if (!file) { throw std::runtime_error("Cannot write request"); }
    }
    fs::permissions(input, fs::perms::owner_read | fs::perms::owner_write);
    int response_pipe[2];
    if (pipe2(response_pipe, O_CLOEXEC) != 0) { throw std::runtime_error("Cannot create inference pipe"); }
    const auto pid = fork();
    if (pid == 0) {
        const auto null = open("/dev/null", O_WRONLY);
        if (null < 0) { _exit(127); }
        dup2(response_pipe[1], STDOUT_FILENO); dup2(null, STDERR_FILENO);
        close(response_pipe[0]); close(response_pipe[1]); close(null);
        const auto data = "@" + input.string(), url = "http://worker/" + endpoint;
        execlp("curl", "curl", "--silent", "--fail", "--noproxy", "*", "--max-time", "1800",
               "--unix-socket", socket.c_str(), "-H", "Content-Type: application/json",
               "--data-binary", data.c_str(), url.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    close(response_pipe[1]);
    if (pid < 0) { close(response_pipe[0]); throw std::runtime_error("Cannot start inference"); }
    std::string response;
    char buffer[4096];
    bool valid = true;
    while (true) {
        const auto count = ::read(response_pipe[0], buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR) { continue; }
        if (count <= 0) { valid = count == 0; break; }
        response.append(buffer, static_cast<std::size_t>(count));
        if (response.size() > 64 * 1024 * 1024) { valid = false; kill(pid, SIGKILL); break; }
    }
    close(response_pipe[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) { if (errno != EINTR) { throw std::runtime_error("Inference lost"); } }
    if (!valid || !WIFEXITED(status) || WEXITSTATUS(status) != 0) { throw std::runtime_error("Inference unavailable"); }
    return json::parse(response);
}
}
int main(int argc, char** argv) {
    try {
        const std::regex uuid("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}");
        if (argc != 5 || !std::regex_match(argv[2], uuid)) { throw std::runtime_error("Invalid arguments"); }
        const auto root = fs::canonical(argv[1]), owner = fs::canonical(root / argv[2]);
        if (owner.parent_path() != root) { throw std::runtime_error("Invalid owner"); }
        const auto request = json::parse(read(std::cin, 32768));
        const auto audio = fs::canonical(request.at("audio_path").get<std::string>());
        if (audio.parent_path() != owner) { throw std::runtime_error("Invalid audio scope"); }
        const auto& profiles = request.at("profiles");
        if (!profiles.is_array() || (profiles.empty() && !request.value("diarize", false)) || profiles.size() > 12) { throw std::runtime_error("Invalid profiles"); }
        json references = json::array();
        for (const auto& profile : profiles) {
            if (!std::regex_match(profile.at("profile_id").get<std::string>(), uuid)) { throw std::runtime_error("Invalid profile"); }
            const auto reference = fs::canonical(profile.at("audio_path").get<std::string>());
            bool scoped = reference.parent_path() == owner || reference.parent_path() == root;
            if (!scoped && fs::is_directory(argv[4])) {
                const auto legacy = fs::canonical(argv[4]);
                scoped = reference.parent_path() == legacy || reference.parent_path() == legacy / argv[2];
            }
            if (!scoped) { throw std::runtime_error("Invalid reference scope"); }
            references.push_back(reference.string());
        }
        Work work(owner);
        auto asr = infer(work, argv[3], "transcribe", {{"audio_path", audio.string()},
            {"language", request.value("language", "portuguese")}, {"word_timestamps", true}, {"cancel_file", request.value("cancel_file", std::string{})}});
        const auto windows = sister_audio::speaker_windows(asr);
        const auto cancel = request.value("cancel_file", std::string{});
        if (!cancel.empty() && fs::exists(cancel)) { throw std::runtime_error("Cancelled"); }
        json feature_request = {{"audio_path", audio.string()}, {"references", references}, {"cancel_file", cancel}, {"windows", json::array()}};
        for (const auto& window : windows) {
            feature_request["windows"].push_back({{"start_seconds", window["start_seconds"]}, {"end_seconds", window["end_seconds"]}});
        }
        json features;
        try { features = infer(work, argv[3], "speaker-features", feature_request); }
        catch (const std::exception&) {
            features = {{"references", json::array()}, {"windows", json::array()}};
            for (std::size_t i = 0; i < profiles.size(); ++i) { features["references"].push_back({{"available", false}}); }
            for (std::size_t i = 0; i < windows.size(); ++i) { features["windows"].push_back({{"available", false}}); }
            features["unavailable"] = true;
        }
        asr["speaker_analysis"] = sister_audio::match_speakers(windows, features, profiles);
        if (request.value("diarize", false)) {
            const auto separated = sister_audio::diarize_speakers(asr["speaker_analysis"]["segments"], features);
            asr["speaker_analysis"]["segments"] = separated["segments"];
            asr["speaker_analysis"]["diarization"] = separated["diarization"];
        }
        asr["srt"] = sister_audio::speaker_srt(asr["speaker_analysis"]);
        std::cout << asr.dump() << '\n';
        return 0;
    } catch (const std::exception&) {
        std::cerr << "Cannot transcribe with speaker suggestions\n";
        return 1;
    }
}

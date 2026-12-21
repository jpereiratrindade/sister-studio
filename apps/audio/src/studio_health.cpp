// Read-only product readiness. Never request media, load models, or log response bodies.
#include <nlohmann/json.hpp>

#include <array>
#include <cerrno>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
using nlohmann::json;

namespace {
std::string fetch(const std::string& url, const std::string& socket = "") {
    int descriptors[2];
    if (pipe(descriptors) != 0)
        throw std::runtime_error("pipe");
    std::vector<std::string> arguments = {"curl", "--noproxy", "*", "--silent", "--fail", "--insecure",
                                          "--connect-timeout", "1", "--max-time", "3", "--max-filesize", "1048576"};
    if (!socket.empty()) {
        arguments.push_back("--unix-socket");
        arguments.push_back(socket);
    }
    arguments.push_back(url);
    std::vector<char*> argv;
    for (auto& argument : arguments)
        argv.push_back(argument.data());
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, descriptors[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&actions, descriptors[0]);
    posix_spawn_file_actions_addclose(&actions, descriptors[1]);
    pid_t child = -1;
    const int error = posix_spawnp(&child, "curl", &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(descriptors[1]);
    if (error != 0) {
        close(descriptors[0]);
        throw std::runtime_error("curl");
    }
    std::string body;
    std::array<char, 8192> buffer{};
    bool oversized = false;
    while (true) {
        const auto count = read(descriptors[0], buffer.data(), buffer.size());
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            break;
        if (body.size() + static_cast<std::size_t>(count) <= 1048576)
            body.append(buffer.data(), static_cast<std::size_t>(count));
        else
            oversized = true;
    }
    close(descriptors[0]);
    int status = 0;
    pid_t waited;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    if (waited < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0 || oversized || body.empty())
        throw std::runtime_error("unavailable");
    return body;
}

bool check(const std::filesystem::path& root) {
    bool ready = true;
    auto probe = [&](const char* name, auto operation) {
        try {
            if (!operation())
                throw std::runtime_error("contract");
            std::cout << name << ": disponível\n";
        } catch (const std::exception&) {
            std::cout << name << ": indisponível\n";
            ready = false;
        }
    };
    probe("Composição", [] {
        const auto value = json::parse(fetch("http://127.0.0.1:18013/api/health"));
        return value.value("status", "") == "ok" && value.value("service", "") == "sister-studio";
    });
    probe("Podcast", [] {
        return fetch("http://127.0.0.1:18013/podcast.html").find("<html") != std::string::npos;
    });
    probe("Sound Lab", [] {
        const auto value = json::parse(fetch("http://127.0.0.1:18013/api/sound-lab/capabilities"));
        return !value.at("engine").get<std::string>().empty() && !value.at("instruments").empty();
    });
    probe("Sound Lab camadas", [] {
        return fetch("http://127.0.0.1:18013/sound-lab-layers.html").find("<html") != std::string::npos;
    });
    probe("Voz", [] {
        const auto value = json::parse(fetch("https://127.0.0.1:18043/api/health"));
        return value.value("status", "") == "ok" && value.value("service", "") == "pocket-tts";
    });
    probe("Vídeo e Animação", [] {
        const auto value = json::parse(fetch("http://127.0.0.1:18014/api/health"));
        return value.value("status", "") == "ok" && value.value("service", "") == "sister-video" &&
               value.at("animation").value("available", false);
    });
    probe("Editor de Animação", [] {
        return fetch("http://127.0.0.1:18014/animation").find("<html") != std::string::npos;
    });
    probe("Learning", [] {
        const auto value = json::parse(fetch("http://127.0.0.1:18015/api/health"));
        return value.value("status", "") == "ready" && value.value("module", "") == "learning";
    });
    probe("Inference Worker", [&] {
        const auto value = json::parse(fetch("http://worker/health", (root / "var/run/voice_worker.sock").string()));
        return value.value("status", "") == "ok" && value.value("service", "") == "voice-inference-worker";
    });
    return ready;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3 || (argc == 3 && std::string(argv[2]) != "--retry")) {
        std::cerr << "Usage: sister_studio_health WORKSPACE [--retry]\n";
        return 2;
    }
    if (check(argv[1]))
        return 0;
    if (argc == 3) {
        // Do not restart the product for a single transient timeout.
        std::this_thread::sleep_for(std::chrono::seconds(10));
        return check(argv[1]) ? 0 : 1;
    }
    return 1;
}

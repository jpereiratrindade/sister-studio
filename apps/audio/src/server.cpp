#include "sister_media/capabilities.hpp"
#include "sister_media/gpu_control.h"
#include <sys/file.h>
#include "sister_audio/server.hpp"

#include "sister_audio/audio.hpp"
#include "sister_audio/midi.hpp"
#include "sister_audio/music.hpp"
#include "sister_audio/podcast.hpp"
#include "sister_audio/sound_lab.hpp"
#include "audio_intelligence.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>

namespace sister_audio {
namespace {

std::atomic_bool keep_running{true};

struct Generation {
    std::string owner_id;
    GenerationRequest request;
    Song song;
    std::filesystem::path midi_path;
    std::filesystem::path wav_path;
    std::filesystem::path ogg_path;
};

struct HttpRequest {
    std::string method;
    std::string path;
    std::string body;
    std::map<std::string, std::string> headers;
};

void handle_signal(int) {
    keep_running = false;
}

std::string read_file(const std::filesystem::path& path, bool binary = false) {
    std::ifstream stream(path, binary ? std::ios::binary : std::ios::in);
    if (!stream) {
        return {};
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    return buffer.str();
}

std::string content_type(const std::filesystem::path& path) {
    const auto extension = path.extension().string();
    if (extension == ".html") {
        return "text/html; charset=utf-8";
    }
    if (extension == ".css") {
        return "text/css; charset=utf-8";
    }
    if (extension == ".js") {
        return "application/javascript; charset=utf-8";
    }
    if (extension == ".json") {
        return "application/json; charset=utf-8";
    }
    if (extension == ".svg") {
        return "image/svg+xml";
    }
    if (extension == ".webp") {
        return "image/webp";
    }
    if (extension == ".png") {
        return "image/png";
    }
    if (extension == ".wav") {
        return "audio/wav";
    }
    if (extension == ".ogg") {
        return "audio/ogg";
    }
    return "application/octet-stream";
}

std::string response(int status, const std::string& reason, const std::string& body, const std::string& type,
                     const std::string& extra_headers = {}) {
    std::ostringstream out;
    out << "HTTP/1.1 " << status << ' ' << reason << "\r\n"
        << "Content-Type: " << type << "\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Connection: close\r\n"
        << "X-Content-Type-Options: nosniff\r\n"
        << "Cache-Control: no-store\r\n"
        << extra_headers << "\r\n"
        << body;
    return out.str();
}

std::string media_response(const HttpRequest& request, const std::string& body, const std::string& type,
                           const std::string& filename) {
    const auto range_header = request.headers.find("range");
    if (range_header == request.headers.end()) {
        return response(200, "OK", body, type,
                        "Accept-Ranges: bytes\r\nContent-Disposition: inline; filename=\"" + filename + "\"\r\n");
    }

    const std::regex pattern(R"(^bytes=([0-9]+)-([0-9]*)$)", std::regex::icase);
    std::smatch match;
    if (!std::regex_match(range_header->second, match, pattern) || body.empty()) {
        return response(416, "Range Not Satisfiable", {}, type,
                        "Content-Range: bytes */" + std::to_string(body.size()) + "\r\n");
    }
    const auto start = static_cast<std::size_t>(std::stoull(match[1].str()));
    auto end = match[2].str().empty()
        ? body.size() - 1
        : static_cast<std::size_t>(std::stoull(match[2].str()));
    if (start >= body.size() || start > end) {
        return response(416, "Range Not Satisfiable", {}, type,
                        "Content-Range: bytes */" + std::to_string(body.size()) + "\r\n");
    }
    end = std::min(end, body.size() - 1);
    const auto partial = body.substr(start, end - start + 1);
    return response(
        206, "Partial Content", partial, type,
        "Accept-Ranges: bytes\r\nContent-Range: bytes " + std::to_string(start) + '-' +
            std::to_string(end) + '/' + std::to_string(body.size()) +
            "\r\nContent-Disposition: inline; filename=\"" + filename + "\"\r\n");
}

std::string json_error(int status, const std::string& code, const std::string& message, const std::string& field = {}) {
    std::ostringstream body;
    body << "{\"error\":{\"code\":\"" << code << "\",\"message\":\"" << message << '"';
    if (!field.empty()) {
        body << ",\"field\":\"" << field << '"';
    }
    body << "}}";
    const auto reason = status == 400 ? "Bad Request"
        : status == 401              ? "Unauthorized"
        : status == 503              ? "Service Unavailable"
                                     : "Not Found";
    return response(status, reason, body.str(), "application/json; charset=utf-8");
}

void send_all(int client, const std::string& data) {
    std::size_t sent_total = 0;
    while (sent_total < data.size()) {
        const auto sent = send(client, data.data() + sent_total, data.size() - sent_total, MSG_NOSIGNAL);
        if (sent <= 0) {
            return;
        }
        sent_total += static_cast<std::size_t>(sent);
    }
}

HttpRequest read_request(int client) {
    std::string raw;
    std::array<char, 8192> buffer{};
    std::size_t content_length = 0;
    std::size_t header_end = std::string::npos;
    while (raw.size() < 50 * 1024 * 1024 + 65536) {
        const auto received = recv(client, buffer.data(), buffer.size(), 0);
        if (received <= 0) {
            break;
        }
        raw.append(buffer.data(), static_cast<std::size_t>(received));
        header_end = raw.find("\r\n\r\n");
        if (header_end == std::string::npos && raw.size() > 16384) { throw std::runtime_error("Cabeçalho muito grande."); }
        if (header_end != std::string::npos) {
            const std::regex length_pattern("Content-Length:\\s*([0-9]+)", std::regex::icase);
            std::smatch match;
            const std::string headers = raw.substr(0, header_end);
            if (std::regex_search(headers, match, length_pattern)) {
                content_length = static_cast<std::size_t>(std::stoul(match[1].str()));
            }
            const bool upload = raw.rfind("POST /api/podcast/assets/upload ", 0) == 0;
            const bool intelligence_upload = raw.rfind("POST /api/sound-lab/intelligence/analyze ", 0) == 0;
            if (content_length > (upload ? 50U * 1024 * 1024 : intelligence_upload ? 8U * 1024 * 1024 : 1024U * 1024)) { throw std::runtime_error("Arquivo ou requisição excede o limite."); }
            if (raw.size() >= header_end + 4 + content_length) {
                break;
            }
        }
    }

    if (header_end == std::string::npos || raw.size() < header_end + 4 + content_length) { throw std::runtime_error("Requisição incompleta."); }
    HttpRequest request;
    std::istringstream first_line(raw.substr(0, raw.find("\r\n")));
    first_line >> request.method >> request.path;
    const auto query = request.path.find('?');
    if (query != std::string::npos) {
        request.path.erase(query);
    }
    if (header_end != std::string::npos) {
        std::istringstream header_stream(raw.substr(raw.find("\r\n") + 2, header_end));
        std::string line;
        while (std::getline(header_stream, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            const auto separator = line.find(':');
            if (separator == std::string::npos) {
                continue;
            }
            auto name = line.substr(0, separator);
            std::transform(name.begin(), name.end(), name.begin(),
                           [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
            auto value = line.substr(separator + 1);
            value.erase(0, value.find_first_not_of(" \t"));
            request.headers[name] = value;
        }
        request.body = raw.substr(header_end + 4, content_length);
    }
    return request;
}

std::string request_user(const HttpRequest& request) {
    static const std::string local_user = [] {
        const char* configured = std::getenv("SISTER_STUDIO_LOCAL_USER_ID");
        return configured == nullptr ? std::string{} : std::string{configured};
    }();
    if (!std::regex_match(local_user,
                          std::regex("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}"))) {
        return {};
    }
    (void)request;
    return local_user;
}

std::string request_summary(const GenerationRequest& request) {
    std::ostringstream out;
    out << "{\"bpm\":" << request.bpm << ",\"duration_seconds\":" << request.duration_seconds << ",\"style\":\""
        << request.style << "\",\"intensity\":" << request.intensity << ",\"complexity\":" << request.complexity
        << ",\"key\":\"" << request.key << "\",\"scale\":\"" << request.scale << "\",\"seed\":" << request.seed
        << ",\"progression\":\"" << request.progression << "\",\"register\":\"" << request.register_range
        << "\",\"voicing\":\"" << request.voicing << "\",\"harmonic_tension\":" << request.harmonic_tension
        << ",\"renderer\":\"" << request.renderer << "\",\"layers\":{\"drums\":"
        << (request.layers.drums ? "true" : "false") << ",\"percussion\":"
        << (request.layers.percussion ? "true" : "false") << ",\"bass\":"
        << (request.layers.bass ? "true" : "false") << ",\"harmony\":"
        << (request.layers.harmony ? "true" : "false") << ",\"melody\":"
        << (request.layers.melody ? "true" : "false") << ",\"texture\":"
        << (request.layers.texture ? "true" : "false") << "},\"volumes\":{\"drums\":"
        << request.volumes.drums << ",\"percussion\":" << request.volumes.percussion
        << ",\"bass\":" << request.volumes.bass
        << ",\"harmony\":" << request.volumes.harmony << ",\"melody\":" << request.volumes.melody
        << ",\"texture\":" << request.volumes.texture
        << "},\"ensemble\":\"" << request.ensemble << "\"}";
    return out.str();
}

std::string generation_json(const std::string& id, const Generation& generation) {
    std::ostringstream out;
    out << "{\"id\":\"" << id << "\",\"status\":\"completed\",\"seed\":" << generation.request.seed
        << ",\"duration_seconds\":" << generation.request.duration_seconds << ",\"midi_url\":\"/api/generations/"
        << id << "/midi\",\"wav_url\":\"/api/generations/" << id << "/wav\"";
    if (std::filesystem::is_regular_file(generation.ogg_path)) {
        out << ",\"ogg_url\":\"/api/generations/" << id << "/ogg\"";
    }
    out << ",\"renderer\":{\"id\":\"" << generation.request.renderer << "\",\"soundfont\":";
    if (generation.request.renderer == "soundfont") {
        out << '"' << configured_soundfont_name() << '"';
    } else {
        out << "null";
    }
    out << '}';
    out << ",\"metadata_url\":\"/api/generations/" << id
        << "\",\"formats\":[\"midi\",\"wav\"";
    if (std::filesystem::is_regular_file(generation.ogg_path)) {
        out << ",\"ogg\"";
    }
    out << "],\"request\":"
        << request_summary(generation.request) << ",\"song\":" << song_to_json(generation.song) << '}';
    return out.str();
}

std::string generation_id(std::uint64_t sequence, std::uint64_t seed) {
    std::ostringstream out;
    out << std::hex << seed << '-' << sequence;
    return out.str();
}

bool local_service_available(std::uint16_t port) {
    const int socket_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_fd < 0) {
        return false;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    const bool available =
        connect(socket_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
    close(socket_fd);
    return available;
}

std::string route_api(const HttpRequest& request, std::map<std::string, Generation>& generations,
                      const std::filesystem::path& generated_root, std::uint64_t& sequence) {
    if (request.method == "GET" && request.path == "/api/gpu/usage") {
        auto data = nlohmann::json::parse(sister_gpu_inventory("/sys/class/drm"));
        const auto directory = generated_root.parent_path().parent_path() / "run/gpu";
        data["control"] = nullptr;
        const auto contents = read_file(directory / "control.json");
        if (!contents.empty()) {
            auto control = nlohmann::json::parse(contents, nullptr, false);
            if (!control.is_discarded() && control.is_object() && control.contains("schema") && control["schema"] == "sister.gpu-control/1.0") {
                const int descriptor = open((directory / "admission.lock").c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
                if (descriptor >= 0) {
                    const int result = flock(descriptor, LOCK_EX | LOCK_NB);
                    if (result == 0) control["lease_held"] = false;
                    else if (errno == EWOULDBLOCK || errno == EAGAIN) control["lease_held"] = true;
                    else control["lease_held"] = nullptr;
                    close(descriptor);
                } else { control["lease_held"] = nullptr; }
                control.erase("pid");
                data["control"] = control;
            }
        }
        data["automatic_scheduling"] = false;
        return response(200, "OK", data.dump(), "application/json; charset=utf-8");
    }
    if (request.method == "GET" && request.path == "/api/health") {
        const std::string formats = ffmpeg_available() ? R"(["midi","wav","ogg"])" : R"(["midi","wav"])";
        const auto soundfont_available = soundfont_renderer_available();
        const auto soundfont_name = configured_soundfont_name();
        return response(200, "OK",
                        R"({"status":"ok","service":"sister-studio","version":"0.3.0-alpha.10","runtime":"C++20","formats":)" +
                            formats + R"(,"audio_renderers":[{"id":"classic","available":true},{"id":"soundfont","available":)" +
                            (soundfont_available ? "true" : "false") + R"(,"soundfont":)" +
                            (soundfont_name.empty() ? "null" : "\"" + soundfont_name + "\"") +
                            R"(}],"modules":["composition","voice","video"]})",
                        "application/json; charset=utf-8");
    }
    if (request.method == "GET" && request.path == "/api/modules/voice") {
        const auto status = local_service_available(18043) ? "available" : "offline";
        return response(
            200, "OK",
            std::string{R"({"id":"pocket_tts","name":"Estudio de Voz","status":")"} + status +
                R"(","shell_runtime":"C++20","engine_runtime":"Python/PyTorch","public_url":"https://127.0.0.1:18043/","accepted_inputs":["wav","ogg","flac","mp3","m4a","webm"],"canonical_input":"wav_pcm_s16le_mono_24000hz","max_recommended_seconds":30})",
            "application/json; charset=utf-8");
    }
    if (request.method == "GET" && request.path == "/api/modules/video") {
        const auto status = local_service_available(18014) ? "available" : "offline";
        return response(
            200, "OK",
            std::string{R"({"id":"video","name":"Estudio de Video","status":")"} + status +
                R"(","shell_runtime":"C++20","engine_runtime":"Python/FFmpeg","public_url":"http://127.0.0.1:18014/","accepted_inputs":["wav","ogg","flac","mp3","m4a","aac","srt","png","jpg","webp"],"output":"mp4"})",
            "application/json; charset=utf-8");
    }
    if (request.method == "GET" && request.path == "/api/presets") {
        return response(200, "OK", presets_to_json(), "application/json; charset=utf-8");
    }
    if (request.method == "GET" && request.path == "/api/ensembles") {
        return response(200, "OK", ensembles_to_json(), "application/json; charset=utf-8");
    }
    const auto owner_id = request_user(request);
    if (owner_id.empty()) {
        return json_error(503, "LOCAL_WORKSPACE_UNAVAILABLE", "Workspace local nao configurado.");
    }
    if (request.method == "GET" && request.path == "/api/generations") {
        std::ostringstream body;
        body << '[';
        bool first = true;
        const auto user_root = generated_root / owner_id;
        if (std::filesystem::is_directory(user_root)) {
          for (const auto& entry : std::filesystem::directory_iterator(user_root)) {
            if (entry.path().extension() != ".json") {
                continue;
            }
            const auto item = read_file(entry.path());
            if (item.empty()) {
                continue;
            }
            if (!first) {
                body << ',';
            }
            first = false;
            body << item;
          }
        }
        body << ']';
        return response(200, "OK", body.str(), "application/json; charset=utf-8");
    }
    if (request.method == "POST" && request.path == "/api/generations") {
        try {
            const auto started = std::chrono::steady_clock::now();
            const auto generation_request = request_from_json(request.body);
            if (const auto error = validate(generation_request)) {
                return json_error(400, "INVALID_GENERATION_REQUEST", *error);
            }
            if (generation_request.renderer == "soundfont" && !soundfont_renderer_available()) {
                return json_error(
                    400, "RENDERER_UNAVAILABLE",
                    "O modo SoundFont requer FluidSynth e SISTER_AUDIO_SOUNDFONT configurados.");
            }
            auto song = generate_song(generation_request);
            auto midi = export_midi(song);
            const auto id = generation_id(++sequence, generation_request.seed);
            const auto user_root = generated_root / owner_id;
            std::filesystem::create_directories(user_root);
            const auto midi_path = user_root / (id + ".mid");
            const auto wav_path = user_root / (id + ".wav");
            const auto ogg_path = user_root / (id + ".ogg");
            write_midi(midi_path, midi);
            if (generation_request.renderer == "soundfont") {
                std::string render_error;
                const double song_duration =
                    static_cast<double>(song.bars * song.beats_per_bar * 60) / song.bpm;
                if (!render_midi_soundfont(midi_path, wav_path, song_duration + 0.35, render_error)) {
                    std::error_code ignored;
                    std::filesystem::remove(midi_path, ignored);
                    throw std::runtime_error(render_error);
                }
            } else {
                write_wav(wav_path, render_audio(song));
            }
            std::string ogg_error;
            if (!encode_ogg(wav_path, ogg_path, ogg_error)) {
                std::cerr << "ogg_unavailable id=" << id << " error=" << ogg_error << '\n';
            }
            Generation generation{owner_id, generation_request, std::move(song), midi_path, wav_path, ogg_path};
            const auto generation_key = owner_id + ':' + id;
            generations[generation_key] = generation;
            const auto metadata = generation_json(id, generations.at(generation_key));
            std::ofstream(user_root / (id + ".json")) << metadata;
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now() - started)
                                     .count();
            std::cout << "generation_completed id=" << id << " seed=" << generation_request.seed
                      << " duration=" << generation_request.duration_seconds << " processing_ms=" << elapsed << '\n';
            return response(201, "Created", metadata, "application/json; charset=utf-8");
        } catch (const std::exception& error) {
            std::cerr << "generation_failed error=" << error.what() << '\n';
            return json_error(400, "GENERATION_FAILED", error.what());
        }
    }

    constexpr std::string_view prefix = "/api/generations/";
    if (request.path.rfind(prefix, 0) == 0) {
        auto suffix = request.path.substr(prefix.size());
        const bool midi_request = suffix.ends_with("/midi");
        const bool wav_request = suffix.ends_with("/wav");
        const bool ogg_request = suffix.ends_with("/ogg");
        const auto format_request = midi_request || wav_request || ogg_request;
        const auto id = format_request ? suffix.substr(0, suffix.size() - 4 - (midi_request ? 1 : 0)) : suffix;
        const auto found = generations.find(owner_id + ':' + id);
        const auto user_root = generated_root / owner_id;
        const auto midi_path = user_root / (id + ".mid");
        const auto wav_path = user_root / (id + ".wav");
        const auto ogg_path = user_root / (id + ".ogg");
        const auto metadata_path = user_root / (id + ".json");
        const bool stored = std::regex_match(id, std::regex("[0-9a-f]+-[0-9a-f]+")) &&
                            std::filesystem::is_regular_file(metadata_path);
        if (found == generations.end() && !stored) {
            return json_error(404, "GENERATION_NOT_FOUND", "A geracao solicitada nao existe.");
        }
        if (request.method == "GET" && midi_request) {
            const auto body = read_file(found == generations.end() ? midi_path : found->second.midi_path, true);
            return response(200, "OK", body, "audio/midi",
                            "Content-Disposition: attachment; filename=\"sister-audio-" + id + ".mid\"\r\n");
        }
        if (request.method == "GET" && wav_request) {
            const auto body = read_file(found == generations.end() ? wav_path : found->second.wav_path, true);
            return media_response(request, body, "audio/wav", "sister-audio-" + id + ".wav");
        }
        if (request.method == "GET" && ogg_request) {
            const auto selected_ogg = found == generations.end() ? ogg_path : found->second.ogg_path;
            if (!std::filesystem::is_regular_file(selected_ogg)) {
                return json_error(404, "FORMAT_UNAVAILABLE", "OGG nao esta disponivel nesta instalacao.");
            }
            const auto body = read_file(selected_ogg, true);
            return media_response(request, body, "audio/ogg", "sister-audio-" + id + ".ogg");
        }
        if (request.method == "GET" && !format_request) {
            const auto body = stored ? read_file(metadata_path) : generation_json(id, found->second);
            return response(200, "OK", body, "application/json; charset=utf-8");
        }
        if (request.method == "PATCH" && !format_request && stored) {
            const auto origin = request.headers.find("origin"), host = request.headers.find("host");
            if (origin != request.headers.end() && (host == request.headers.end() || origin->second != "http://" + host->second))
                return json_error(403, "ORIGIN", "Origem não permitida.");
            try {
                const auto input = nlohmann::json::parse(request.body);
                const auto title = input.at("title").get<std::string>();
                const auto characters = std::count_if(title.begin(), title.end(), [](unsigned char c) { return (c & 0xc0) != 0x80; });
                if (title.empty() || title.size() > 640 || characters > 160 || std::any_of(title.begin(), title.end(), [](unsigned char c) { return c < 32; }) ||
                    std::all_of(title.begin(), title.end(), [](unsigned char c) { return std::isspace(c); }))
                    return json_error(400, "TITLE", "Informe um título de até 160 caracteres.");
                auto metadata = nlohmann::json::parse(read_file(metadata_path));
                const auto version = metadata.value("record_version", 0u);
                if (input.at("version").get<unsigned>() != version)
                    return json_error(409, "VERSION", "O registro mudou. Atualize a biblioteca e tente novamente.");
                metadata["title"] = title;
                metadata["record_version"] = version + 1;
                const auto temporary = metadata_path.string() + ".title.tmp";
                const int descriptor = open(temporary.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW, 0600);
                if (descriptor < 0) return json_error(503, "WRITE", "Não foi possível salvar o título.");
                const auto bytes = metadata.dump();
                std::size_t offset = 0;
                while (offset < bytes.size()) {
                    const auto count = write(descriptor, bytes.data() + offset, bytes.size() - offset);
                    if (count <= 0) { close(descriptor); std::filesystem::remove(temporary); return json_error(503, "WRITE", "Não foi possível salvar o título."); }
                    offset += static_cast<std::size_t>(count);
                }
                const int synced = fsync(descriptor);
                close(descriptor);
                if (synced != 0) { std::filesystem::remove(temporary); return json_error(503, "WRITE", "Não foi possível salvar o título."); }
                std::filesystem::rename(temporary, metadata_path);
                return response(200, "OK", metadata.dump(), "application/json; charset=utf-8");
            } catch (const std::exception&) { return json_error(400, "TITLE", "Dados de título inválidos."); }
        }
        if (request.method == "DELETE" && !format_request) {
            std::error_code ignored;
            std::filesystem::remove(midi_path, ignored);
            std::filesystem::remove(wav_path, ignored);
            std::filesystem::remove(ogg_path, ignored);
            std::filesystem::remove(metadata_path, ignored);
            if (found != generations.end()) {
                generations.erase(found);
            }
            return response(204, "No Content", {}, "application/json; charset=utf-8");
        }
    }
    return json_error(404, "NOT_FOUND", "Endpoint nao encontrado.");
}

void send_podcast_media(int client, const HttpRequest& request, const PodcastResponse& reply) {
    const auto length = std::filesystem::file_size(reply.media);
    std::uintmax_t begin = 0, end = length - 1;
    int code = 200;
    const auto range = request.headers.find("range");
    if (range != request.headers.end()) {
        std::smatch match;
        if (!std::regex_match(range->second, match, std::regex("bytes=([0-9]*)-([0-9]*)")) ||
            (match[1].str().empty() && match[2].str().empty())) {
            send_all(client, response(416, "Range Not Satisfiable", {}, reply.media_type, "Content-Range: bytes */" + std::to_string(length) + "\r\n")); return;
        }
        try {
            if (match[1].str().empty()) { auto suffix = std::stoull(match[2].str()); begin = suffix >= length ? 0 : length - suffix; }
            else { begin = std::stoull(match[1].str()); if (!match[2].str().empty()) { end = std::min<std::uintmax_t>(end, std::stoull(match[2].str())); } }
        } catch (...) { begin = length; }
        if (begin > end || begin >= length) {
            send_all(client, response(416, "Range Not Satisfiable", {}, reply.media_type, "Content-Range: bytes */" + std::to_string(length) + "\r\n")); return;
        }
        code = 206;
    }
    std::ostringstream headers;
    headers << "HTTP/1.1 " << code << (code == 206 ? " Partial Content\r\n" : " OK\r\n")
            << "Content-Type: " << reply.media_type << "\r\nContent-Length: " << end - begin + 1
            << "\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nAccept-Ranges: bytes\r\n"
            << "Content-Disposition: inline; filename=\"" << reply.filename << "\"\r\n" << reply.headers;
    if (code == 206) { headers << "Content-Range: bytes " << begin << '-' << end << '/' << length << "\r\n"; }
    headers << "\r\n"; send_all(client, headers.str());
    if (request.method == "HEAD") { return; }
    std::ifstream file(reply.media, std::ios::binary); file.seekg(static_cast<std::streamoff>(begin));
    std::array<char, 65536> buffer{};
    auto remaining = end - begin + 1;
    while (remaining && file) {
        file.read(buffer.data(), static_cast<std::streamsize>(std::min<std::uintmax_t>(remaining, buffer.size())));
        const auto count = file.gcount(); if (count <= 0) { break; }
        send_all(client, std::string(buffer.data(), static_cast<std::size_t>(count))); remaining -= count;
    }
}

void handle_client(int client, const std::filesystem::path& web_root, const std::filesystem::path& generated_root,
                   std::map<std::string, Generation>& generations, std::uint64_t& sequence, PodcastStudio* podcasts, intelligence::Coordinator& audio_intelligence) {
    const auto request = read_request(client);
    if (request.method.empty()) {
        return;
    }
    if (request.path == "/api/media/capabilities" || request.path == "/api/media/diagnose") {
        const bool diagnose = request.path == "/api/media/diagnose";
        if ((!diagnose && request.method != "GET") || (diagnose && request.method != "POST")) { send_all(client, json_error(405,"METHOD","Método não permitido")); return; }
        const auto origin = request.headers.find("origin"), host = request.headers.find("host");
        if (diagnose && origin != request.headers.end() && (host == request.headers.end() || origin->second != "http://" + host->second)) { send_all(client,json_error(403,"ORIGIN","Origem não permitida"));return; }
        try {
            sister_media::MediaCapabilityManager manager;
            send_all(client,response(200,"OK",manager.inventory(diagnose).dump(),"application/json; charset=utf-8"));
        } catch(const std::exception& error) { send_all(client,json_error(503,"MEDIA_UNAVAILABLE",error.what())); }
        return;
    }
    if (request.path.rfind("/api/sound-lab/intelligence/", 0) == 0) {
        const char* enabled = std::getenv("SISTER_SOUND_LAB_ENABLED");
        if (enabled && std::string(enabled) == "0") {
            send_all(client, json_error(503, "SOUND_LAB_DISABLED", "Sound Lab desativado."));
            return;
        }
        sockaddr_in peer{};
        socklen_t length = sizeof(peer);
        const bool local = getpeername(client, reinterpret_cast<sockaddr*>(&peer), &length) == 0 &&
            peer.sin_family == AF_INET && ntohl(peer.sin_addr.s_addr) == INADDR_LOOPBACK;
        if (!intelligence::local_request(local, request.headers)) {
            send_all(client, json_error(403, "LOCAL_ONLY", "Use o Sound Lab diretamente em localhost."));
            return;
        }
        const auto reply = audio_intelligence.handle(request.method, request.path, request.body, request.headers);
        send_all(client, response(reply.status, reply.status < 400 ? "OK" : "Error", reply.body,
                                 "application/json; charset=utf-8"));
        return;
    }
    if (request.path.rfind("/api/sound-lab/", 0) == 0) {
        const auto reply = sound_lab::handle({request.method, request.path, request.body, request.headers},
                                             generated_root.parent_path() / "sound-lab", request_user(request));
        send_all(client, response(reply.status, reply.status < 400 ? "OK" : "Error", reply.body,
                                 reply.media_type.empty() ? "application/json; charset=utf-8" : reply.media_type,
                                 reply.headers));
        return;
    }
    if (request.path.rfind("/api/podcast/", 0) == 0) {
        if (!podcasts) { send_all(client, json_error(503, "NOT_CONFIGURED", "Proprietário local não configurado.")); return; }
        const auto reply = podcasts->handle({request.method, request.path, request.body, request.headers});
        if (!reply.media.empty()) { send_podcast_media(client, request, reply); }
        else { send_all(client, response(reply.status, reply.status < 400 ? "OK" : "Error", request.method == "HEAD" ? std::string{} : reply.body, "application/json; charset=utf-8", reply.headers)); }
        return;
    }
    if (request.path.rfind("/api/", 0) == 0) {
        send_all(client, route_api(request, generations, generated_root, sequence));
        return;
    }
    if (request.method != "GET" && request.method != "HEAD") {
        send_all(client, json_error(404, "METHOD_NOT_ALLOWED", "Metodo nao permitido."));
        return;
    }
    std::string path = request.path == "/" ? "/index.html" : request.path;
    if (path.find("..") != std::string::npos || path.find('\\') != std::string::npos) {
        send_all(client, json_error(404, "NOT_FOUND", "Arquivo nao encontrado."));
        return;
    }
    const auto file_path = web_root / path.substr(1);
    const auto body = read_file(file_path, true);
    if (body.empty() && !std::filesystem::is_regular_file(file_path)) {
        send_all(client, response(404, "Not Found", "not found", "text/plain; charset=utf-8"));
        return;
    }
    send_all(client, response(200, "OK", request.method == "HEAD" ? std::string{} : body, content_type(file_path)));
}

} // namespace

int run_server(const std::string& host, int port, const std::filesystem::path& web_root,
               const std::filesystem::path& generated_root) {
    if (host != "127.0.0.1" && host != "0.0.0.0") {
        std::cerr << "invalid_host host=" << host << '\n';
        return 1;
    }
    std::filesystem::create_directories(generated_root);
    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);
    std::signal(SIGPIPE, SIG_IGN);

    const int server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0) {
        std::cerr << "socket_failed\n";
        return 1;
    }
    fcntl(server, F_SETFD, FD_CLOEXEC);
    int reuse = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    if (inet_pton(AF_INET, host.c_str(), &address.sin_addr) != 1) {
        close(server);
        return 1;
    }
    address.sin_port = htons(static_cast<std::uint16_t>(port));
    if (bind(server, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0 || listen(server, 16) < 0) {
        std::cerr << "bind_or_listen_failed port=" << port << '\n';
        close(server);
        return 1;
    }

    const auto intelligence_root = std::getenv("SISTER_STUDIO_ROOT");
    intelligence::Coordinator audio_intelligence(intelligence_root ? std::filesystem::path(intelligence_root) :
        std::filesystem::weakly_canonical(web_root).parent_path().parent_path().parent_path());
    std::unique_ptr<PodcastStudio> podcasts;
    if (!request_user({}).empty()) {
        const auto configured_root = std::getenv("SISTER_STUDIO_ROOT");
        const auto workspace = configured_root ? std::filesystem::path(configured_root) : std::filesystem::weakly_canonical(web_root).parent_path().parent_path().parent_path();
        podcasts = std::make_unique<PodcastStudio>(generated_root.parent_path() / "podcasts", workspace, request_user({}));
    }
    std::map<std::string, Generation> generations;
    std::uint64_t sequence = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    std::cout << "sister_audio_listening url=http://" << host << ':' << port << '\n';
    while (keep_running) {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(server, &set);
        timeval timeout{1, 0};
        const int ready = select(server + 1, &set, nullptr, nullptr, &timeout);
        if (ready <= 0) {
            continue;
        }
        const int client = accept(server, nullptr, nullptr);
        if (client >= 0) {
            fcntl(client, F_SETFD, FD_CLOEXEC);
            timeval io_timeout{15, 0};
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &io_timeout, sizeof(io_timeout));
            setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &io_timeout, sizeof(io_timeout));
            try { handle_client(client, web_root, generated_root, generations, sequence, podcasts.get(), audio_intelligence); }
            catch (const std::exception&) { send_all(client, json_error(400, "INVALID_REQUEST", "Requisição inválida, incompleta ou excede o limite.")); }
            close(client);
        }
    }
    close(server);
    return 0;
}

} // namespace sister_audio

#include "sister_media/capabilities.hpp"
#include "sister_audio/podcast.hpp"
#include "sister_video/podcast.hpp"
#include <nlohmann/json.hpp>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cerrno>
#include <cmath>
#include <condition_variable>
#include <csignal>
#include <deque>
#include <fcntl.h>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif

namespace sister_audio {
namespace {
using json = nlohmann::json;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
struct ApiError : std::runtime_error {
    int status;
    ApiError(int code, const std::string& message) : std::runtime_error(message), status(code) {}
};
struct ProcessingError : std::runtime_error { using std::runtime_error::runtime_error; };
struct Interrupted : std::runtime_error { Interrupted() : std::runtime_error("Montagem interrompida.") {} };
long long epoch() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
std::string read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
json load(const fs::path& path) {
    return json::parse(read(path));
}
void directory(const fs::path& path) {
    fs::create_directories(path);
    fs::permissions(path, fs::perms::owner_all);
}
void write(const fs::path& path, const std::string& data) {
    const auto temporary = path.string() + ".tmp";
    { std::ofstream file(temporary, std::ios::binary); file.write(data.data(), static_cast<std::streamsize>(data.size()));
      if (!file) { throw ProcessingError("Falha ao salvar montagem."); } }
    fs::permissions(temporary, fs::perms::owner_read | fs::perms::owner_write);
    fs::rename(temporary, path);
}
std::string random_hex(std::size_t bytes) {
    std::vector<unsigned char> data(bytes);
    if (RAND_bytes(data.data(), static_cast<int>(bytes)) != 1) { throw ProcessingError("Falha ao iniciar sessão."); }
    std::ostringstream text;
    for (auto c : data) { text << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(c); }
    return text.str();
}
std::string sha(const std::string& data) {
    unsigned char result[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(data.data()), data.size(), result);
    std::ostringstream text;
    for (auto c : result) { text << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(c); }
    return text.str();
}
bool id(const std::string& value) {
    return std::regex_match(value, std::regex("[0-9a-f]{32}"));
}
bool uuid(const std::string& value) {
    return std::regex_match(value, std::regex("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}"));
}
std::string header(const PodcastRequest& request, const std::string& key) {
    const auto found = request.headers.find(key);
    return found == request.headers.end() ? "" : found->second;
}
std::string cookie(const PodcastRequest& request) {
    std::istringstream parts(header(request, "cookie"));
    std::string part;
    while (std::getline(parts, part, ';')) {
        part.erase(0, part.find_first_not_of(" \t"));
        if (part.rfind("sister_podcast_session=", 0) == 0) { return part.substr(23); }
    }
    return "";
}
double finite_number(const json& object, const std::string& name, double fallback, double minimum, double maximum) {
    if (!object.contains(name)) { return fallback; }
    if (!object.at(name).is_number()) { throw ApiError(400, "Parâmetro numérico inválido: " + name); }
    double value = object.at(name).get<double>();
    if (!std::isfinite(value) || value < minimum || value > maximum) { throw ApiError(400, "Valor fora dos limites: " + name); }
    return value;
}
std::string text_value(const json& object, const std::string& name, const std::string& fallback, std::size_t maximum) {
    if (!object.contains(name)) { return fallback; }
    if (!object.at(name).is_string()) { throw ApiError(400, "Texto inválido: " + name); }
    auto value = object.at(name).get<std::string>();
    if (value.size() > maximum || value.find('\0') != std::string::npos) { throw ApiError(400, "Texto muito longo: " + name); }
    return value;
}
std::string decimal(double value) { std::ostringstream out; out << std::fixed << std::setprecision(6) << value; return out.str(); }
std::vector<std::string> ffmpeg() {
    return {"ffmpeg", "-hide_banner", "-nostdin", "-nostats", "-y", "-threads", "1", "-filter_threads", "1", "-filter_complex_threads", "1"};
}
int process(const std::vector<std::string>& arguments, const fs::path& output, const fs::path& error,
            const std::function<bool()>& cancelled = [] { return false; }, double limit = 30,
            const std::function<void()>& tick = [] {}, const std::function<bool()>& pause = [] { return false; }) {
    int out = open(output.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    int err = open(error.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (out < 0 || err < 0) {
        if (out >= 0) { close(out); } if (err >= 0) { close(err); }
        throw ProcessingError("Falha ao iniciar processamento.");
    }
    auto resolved = arguments;
    if (!resolved.empty() && (resolved[0] == "ffmpeg" || resolved[0] == "ffprobe")) resolved[0] = sister_media::MediaCapabilityManager::executable(resolved[0]);
    std::vector<char*> argv;
    for (const auto& argument : resolved) { argv.push_back(const_cast<char*>(argument.c_str())); }
    argv.push_back(nullptr);
    const pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
#ifdef __linux__
        prctl(PR_SET_PDEATHSIG, SIGKILL);
#endif
        nice(10);
        dup2(out, STDOUT_FILENO); dup2(err, STDERR_FILENO); close(out); close(err);
        execvp(argv[0], argv.data()); _exit(127);
    }
    close(out); close(err);
    if (pid < 0) { throw ProcessingError("Falha ao iniciar processamento."); }
    setpgid(pid, pid);
    auto previous = Clock::now();
    double active_seconds = 0;
    int status = 0;
    bool paused = false;
    const auto stop = [&] {
        kill(-pid, SIGCONT); kill(-pid, SIGTERM);
        bool exited = false;
        for (int i = 0; i < 20; ++i) {
            const auto result = waitpid(pid, &status, WNOHANG);
            if (result == pid || (result < 0 && errno == ECHILD)) { exited = true; break; }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (!exited) { kill(-pid, SIGKILL); while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {} }
    };
    try {
        while (true) {
            const auto result = waitpid(pid, &status, WNOHANG);
            if (result == pid) { break; }
            if (result < 0) { if (errno == EINTR) { continue; } throw ProcessingError("Falha ao acompanhar processamento."); }
            const auto now = Clock::now();
            if (!paused) { active_seconds += std::chrono::duration<double>(now - previous).count(); }
            previous = now;
            tick();
            if (cancelled()) { throw Interrupted(); }
            if (active_seconds > limit) { throw ProcessingError("O processamento excedeu o tempo permitido."); }
            const bool suspend = pause();
            if (suspend != paused) { kill(-pid, suspend ? SIGSTOP : SIGCONT); paused = suspend; }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    } catch (...) { stop(); throw; }

    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}
json probe(const fs::path& input, const fs::path& work) {
    const auto out = work / "probe.json", err = work / "probe.log";
    if (process({"ffprobe", "-v", "error", "-protocol_whitelist", "file,pipe", "-format_whitelist", "wav,mp3,ogg,flac,mov,matroska,webm,aac", "-show_entries", "format=duration,format_name:stream=codec_type,sample_rate,channels,width,height", "-of", "json", input.string()}, out, err) != 0) {
        throw ApiError(400, "O arquivo não contém áudio válido.");
    }
    auto metadata = load(out);
    auto found = std::find_if(metadata["streams"].begin(), metadata["streams"].end(), [](const json& stream) { return stream.value("codec_type", "") == "audio"; });
    if (found == metadata["streams"].end()) { throw ApiError(400, "O arquivo não contém uma faixa de áudio."); }
    double duration = std::stod(metadata.at("format").at("duration").get<std::string>());
    if (!std::isfinite(duration) || duration < 0.05 || duration > 7200) { throw ApiError(400, "A contribuição deve ter entre 0,05 segundo e duas horas."); }
    const bool has_video = std::any_of(metadata["streams"].begin(), metadata["streams"].end(), [](const json& stream) { return stream.value("codec_type", "") == "video" && stream.value("width", 0) > 0; });
    return {{"has_video", has_video}, {"format", metadata.at("format").value("format_name", "")}, {"duration", duration}, {"channels", found->at("channels")}, {"sample_rate", std::stoi(found->at("sample_rate").get<std::string>())}};
}
json loudness(const fs::path& log) {
    const auto data = read(log);
    const auto begin = data.rfind('{');
    if (begin == std::string::npos) { throw ProcessingError("Não foi possível medir o volume percebido."); }
    auto value = json::parse(data.substr(begin, data.find('}', begin) - begin + 1));
    json result;
    for (const auto& key : {"input_i", "input_tp", "input_lra", "input_thresh", "target_offset"}) {
        double number = std::stod(value.at(key).get<std::string>());
        result[key] = std::isfinite(number) ? json(number) : json(nullptr);
    }
    return result;
}
std::string norm_filter(double target, double peak, const json* measured = nullptr) {
    std::string result = "loudnorm=I=" + decimal(target) + ":TP=" + decimal(peak) + ":LRA=50:print_format=json";
    if (measured && !measured->at("input_i").is_null() && !measured->at("input_tp").is_null()) {
        for (const auto& pair : {std::pair{"measured_I", "input_i"}, {"measured_TP", "input_tp"}, {"measured_LRA", "input_lra"}, {"measured_thresh", "input_thresh"}, {"offset", "target_offset"}}) {
            result += ":" + std::string(pair.first) + "=" + decimal(measured->at(pair.second).get<double>());
        }
        result += ":linear=true";
    }
    return result;
}
std::string decoded_name(const std::string& encoded) {
    std::string result;
    for (std::size_t i = 0; i < encoded.size(); ++i) {
        if (encoded[i] == '%' && i + 2 < encoded.size()) {
            try { result.push_back(static_cast<char>(std::stoi(encoded.substr(i + 1, 2), nullptr, 16))); i += 2; }
            catch (...) { throw ApiError(400, "Nome de arquivo inválido."); }
        } else { result.push_back(encoded[i]); }
    }
    if (result.empty() || result.size() > 250 || result.find('\0') != std::string::npos) { throw ApiError(400, "Nome de arquivo inválido."); }
    return fs::path(result).filename().string();
}
bool voice_busy(const fs::path& root) {
    if (!fs::is_directory(root)) { return false; }
    for (const auto& entry : fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied)) {
        if (entry.path().filename() != "state") { continue; }
        const auto state = read(entry.path());
        if (state != "running" && state != "cancelling") { continue; }
        try { auto pid = std::stoi(read(entry.path().parent_path() / "pid")); if (pid > 1 && kill(pid, 0) == 0) { return true; } }
        catch (...) { /* An incomplete state has no live owner. */ }
    }
    return false;
}
} // namespace

struct PodcastStudio::Impl {
    fs::path root, workspace;
    std::string owner;
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<fs::path> queue;
    std::atomic_bool stopping{false};
    std::thread worker;

    Impl(fs::path data, fs::path repo, std::string user) : root(std::move(data)), workspace(std::move(repo)), owner(std::move(user)) {
        if (!uuid(owner)) { throw ProcessingError("Proprietário local não configurado."); }
        directory(root / owner);
        // Recipes survive restart; unfinished work is either safely queued again or marked interrupted.
        for (const auto& session : fs::directory_iterator(root / owner)) {
            if (!session.is_directory()) { continue; }
            try { if (load(session.path() / "session.json").at("expires_at").get<long long>() <= epoch()) { fs::remove_all(session.path()); continue; } } catch (...) {}
            const auto previews=session.path()/"previews";
            if(fs::is_directory(previews))for(const auto& preview:fs::directory_iterator(previews)) {
                try {const auto state=load(preview.path()/"status.json");
                    if(state["status"]=="queued")queue.push_back(preview.path());
                    else if(state["status"]=="running") {status(preview.path(),"failed","Prévia interrompida pelo reinício",0);fs::remove_all(preview.path()/"work");}
                }catch(...){}
            }
            const auto jobs = session.path() / "jobs";
            if (!fs::is_directory(jobs)) { continue; }
            for (const auto& job : fs::directory_iterator(jobs)) {
                try {
                    const auto state = load(job.path() / "status.json");
                    if (state.at("status") == "queued") { queue.push_back(job.path()); }
                    else if (state.at("status") == "running" || state.at("status") == "cancelling") {
                        status(job.path(), "failed", "A execução foi interrompida pelo reinício do módulo.", 0);
                        for (const auto& name : {"work", "podcast.wav", "podcast.mp3", "podcast.ogg", "podcast.mp4", "report.json"}) { fs::remove_all(job.path() / name); }
                    }
                } catch (...) { /* Ignore unrelated/incomplete files. */ }
            }
        }
        worker = std::thread([this] { loop(); });
    }
    ~Impl() {
        stopping = true; wake.notify_all();
        if (worker.joinable()) { worker.join(); }
    }
    void status(const fs::path& job, const std::string& state, const std::string& phase, int percent) {
        write(job / "status.json", json{{"id", job.filename().string()}, {"status", state}, {"phase", phase},
              {"percent", percent}, {"updated_at", epoch()}}.dump());
    }
    bool cancelled(const fs::path& job) { return stopping || fs::exists(job / "cancel"); }
    fs::path session(const PodcastRequest& request, bool create, std::string& reply_headers) {
        const auto origin = header(request, "origin");
        const auto host = header(request, "host");
        if (request.method != "GET" && request.method != "HEAD" && !origin.empty() &&
            origin != "http://" + host && origin != "https://" + host) { throw ApiError(403, "Origem da requisição não autorizada."); }
        if (header(request, "sec-fetch-site") == "cross-site") { throw ApiError(403, "Origem da requisição não autorizada."); }
        auto token = cookie(request);
        bool valid = token.size() == 64 && std::all_of(token.begin(), token.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
        fs::path folder;
        if (valid) {
            folder = root / owner / sha(token);
            try { valid = load(folder / "session.json").at("expires_at").get<long long>() > epoch(); }
            catch (...) { valid = false; }
        }
        if (!valid) {
            if (!create) { throw ApiError(401, "Abra o estúdio de montagem para iniciar uma sessão."); }
            token = random_hex(32); folder = root / owner / sha(token); directory(folder);
            directory(folder / "assets"); directory(folder / "jobs"); directory(folder / "requests");
        }
        write(folder / "session.json", json{{"expires_at", epoch() + 30 * 86400}}.dump());
        reply_headers = "Set-Cookie: sister_podcast_session=" + token + "; Path=/; HttpOnly; SameSite=Strict; Max-Age=2592000\r\n";
        return folder;
    }
    json assets(const fs::path& folder) {
        json result = json::array();
        for (const auto& entry : fs::directory_iterator(folder / "assets")) {
            if (entry.path().extension() != ".json") { continue; }
            try { result.push_back(load(entry.path())); } catch (...) { /* A pending import is not listed. */ }
        }
        return result;
    }
    json add_asset(const fs::path& folder, const std::string& name, const std::string& data, const std::string& source = "upload") {
        if (data.empty() || data.size() > 50 * 1024 * 1024) { throw ApiError(400, "Cada contribuição deve ter no máximo 50 MB."); }
        const auto current = assets(folder);
        std::size_t bytes = 0; for (const auto& asset : current) { bytes += asset.at("bytes").get<std::size_t>(); }
        if (current.size() >= 40 || bytes + data.size() > 500ULL * 1024 * 1024) { throw ApiError(409, "Limite da sessão: 40 contribuições ou 500 MB. Exclua arquivos sem uso."); }
        const auto asset_id = random_hex(16);
        const auto path = folder / "assets" / (asset_id + ".audio");
        write(path, data);
        const auto temp = folder / ("import-" + asset_id); directory(temp);
        try {
            auto info = probe(path, temp);
            info["id"] = asset_id; info["name"] = name; info["source"] = source;
            info["sha256"] = sha(data); info["bytes"] = data.size(); info["created_at"] = epoch();
            write(folder / "assets" / (asset_id + ".json"), info.dump());
            fs::remove_all(temp); return info;
        } catch (...) { fs::remove(path); fs::remove_all(temp); throw; }
    }
    fs::path voice_ca() const {
        if (const auto configured = std::getenv("POCKET_TTS_DATA_DIR")) { return fs::path(configured) / "certs/ca.crt"; }
        // Match services/voice/app.py: without POCKET_TTS_DATA_DIR its default is services/voice/var.
        const auto local = workspace / "services/voice/var/certs/ca.crt";
        return fs::exists(local) ? local : workspace / "var/pocket-tts/certs/ca.crt";
    }
    json voice_catalog(const fs::path& folder) {
        const auto temp = folder / "catalog"; directory(temp);
        std::vector<std::string> args{"curl", "--silent", "--show-error", "--fail", "--max-time", "5", "--cacert",
            voice_ca().string(), "https://127.0.0.1:18043/api/files"};
        if (process(args, temp / "response.json", temp / "error.log", [] { return false; }, 7) != 0) {
            fs::remove_all(temp); throw ApiError(503, "A biblioteca de voz está indisponível. Você também pode importar um arquivo do computador.");
        }
        json result = load(temp / "response.json").at("generated");
        fs::remove_all(temp);
        return result;
    }
    json validate_recipe(const fs::path& folder, const json& input, bool draft = false) {
        json result;
        result["title"] = text_value(input, "title", "Meu podcast", 160);
        result["tab_id"] = text_value(input, "tab_id", "", 80);
        result["target_lufs"] = finite_number(input, "target_lufs", -16, -24, -12);
        result["true_peak"] = finite_number(input, "true_peak", -1.5, -6, -1);
        result["fade_ms"] = finite_number(input, "fade_ms", 5, 0, 50);
        const double channels = finite_number(input, "channels", 1, 1, 2);
        if (channels != 1 && channels != 2) { throw ApiError(400, "Escolha um ou dois canais."); }
        result["channels"] = static_cast<int>(channels);
        result["output"] = text_value(input, "output", "audio", 8);
        result["video_codec"] = text_value(input, "video_codec", "auto", 8);
        if (result["video_codec"] != "auto" && result["video_codec"] != "h264" && result["video_codec"] != "av1") throw ApiError(400, "Codec de vídeo inválido.");
        result["video_acceleration"] = text_value(input, "video_acceleration", "auto", 8);
        if (result["video_acceleration"] != "auto" && result["video_acceleration"] != "cpu" && result["video_acceleration"] != "gpu") throw ApiError(400, "Aceleração inválida.");
        if (result["output"] != "audio" && result["output"] != "video") { throw ApiError(400, "Escolha saída de áudio ou vídeo."); }
        const auto& clips = input.at("clips");
        if (!clips.is_array() || (!draft && clips.size() < 2) || clips.size() > 20) { throw ApiError(400, "Escolha entre duas e vinte contribuições."); }
        result["clips"] = json::array();
        double duration = 0;
        for (const auto& value : clips) {
            const auto asset_id = text_value(value, "asset_id", "", 32);
            if (!id(asset_id) || !fs::is_regular_file(folder / "assets" / (asset_id + ".json"))) { throw ApiError(404, "Contribuição não encontrada nesta sessão."); }
            auto asset = load(folder / "assets" / (asset_id + ".json"));
            const double length = asset.at("duration");
            json clip{{"asset_id", asset_id}, {"source_sha256", asset.at("sha256")},
                      {"name", asset.at("name")}, {"participant", text_value(value, "participant", "", 100)},
                      {"block", text_value(value, "block", "", 160)}};
            clip["in"] = finite_number(value, "in", 0, 0, length);
            clip["out"] = finite_number(value, "out", length, 0, length);
            const double selected = clip.at("out").get<double>() - clip.at("in").get<double>();
            if (selected < 0.05) { throw ApiError(400, "O fim do trecho precisa ser posterior ao início."); }
            clip["gain_db"] = finite_number(value, "gain_db", 0, -18, 18);
            clip["pause_ms"] = finite_number(value, "pause_ms", 200, 0, 5000);
            clip["transition"] = text_value(value, "transition", "pause", 16);
            if (clip["transition"] != "pause" && clip["transition"] != "crossfade") { throw ApiError(400, "Transição inválida."); }
            clip["crossfade_ms"] = finite_number(value, "crossfade_ms", 100, 5, 1500);
            duration += selected;
            result["clips"].push_back(clip);
        }
        for (std::size_t i = 0; i + 1 < result["clips"].size(); ++i) {
            const auto& current = result["clips"][i]; const auto& next = result["clips"][i + 1];
            if (current["transition"] == "crossfade") {
                double cross = current["crossfade_ms"].get<double>() / 1000;
                if (cross >= std::min(current["out"].get<double>() - current["in"].get<double>(), next["out"].get<double>() - next["in"].get<double>())) {
                    throw ApiError(400, "A sobreposição deve ser menor que os dois trechos envolvidos.");
                }
                duration -= cross;
            } else { duration += current["pause_ms"].get<double>() / 1000; }
        }
        if (duration > 1800) { throw ApiError(400, "Esta versão aceita podcasts de até 30 minutos."); }
        if (draft) {
            result["asset_ids"] = json::array();
            const auto references = input.value("asset_ids",json::array());
            if (!references.is_array() || references.size() > 40) throw ApiError(400,"Lista de mídias inválida.");
            for (const auto& reference : references) {
                if (!reference.is_string() || !id(reference.get<std::string>()) || !fs::is_regular_file(folder / "assets" / (reference.get<std::string>() + ".json"))) throw ApiError(404,"Mídia não encontrada nesta sessão.");
                if (std::find(result["asset_ids"].begin(),result["asset_ids"].end(),reference)==result["asset_ids"].end()) result["asset_ids"].push_back(reference);
            }
            for (const auto& clip:result["clips"]) if (std::find(result["asset_ids"].begin(),result["asset_ids"].end(),clip.at("asset_id"))==result["asset_ids"].end()) result["asset_ids"].push_back(clip.at("asset_id"));
        }
        if (!draft && input.contains("episode_id")) {
            const auto episode_id = text_value(input, "episode_id", "", 32);
            if (!id(episode_id) || !fs::is_regular_file(folder / "episodes" / (episode_id + ".json"))) throw ApiError(404, "Episódio não encontrado nesta sessão.");
            result["episode_id"] = episode_id;
        }
        result["expected_duration"] = duration;
        return result;
    }
    std::mutex records_mutex;
    json save_episode(const fs::path& folder, const json& input, const std::string& episode_id = "") {
        const auto episodes = folder / "episodes"; directory(episodes);
        json previous;
        if (!episode_id.empty()) {
            const auto path = episodes / (episode_id + ".json");
            if (!fs::is_regular_file(path)) throw ApiError(404, "Episódio não encontrado nesta sessão.");
            previous = load(path);
            if (!input.contains("version") || input.at("version") != previous.at("version")) throw ApiError(409, "Este episódio foi alterado em outra aba. Reabra a versão salva ou salve sua edição como novo episódio.");
        } else if (std::distance(fs::directory_iterator(episodes), fs::directory_iterator{}) >= 200) throw ApiError(409, "Limite de 200 episódios por sessão.");
        auto draft = validate_recipe(folder, input.at("recipe"), true);
        const auto now = epoch();
        json result{{"id", episode_id.empty() ? random_hex(16) : episode_id}, {"version", previous.is_null() ? 1 : previous.at("version").get<int>() + 1},
            {"created_at", previous.is_null() ? json(now) : previous.at("created_at")}, {"updated_at", now}, {"recipe", draft}};
        write(episodes / (result.at("id").get<std::string>() + ".json"), result.dump());
        return result;
    }
    json create(const fs::path& folder, const json& input) {
        const auto request_id = text_value(input, "request_id", "", 80);
        if (!uuid(request_id)) { throw ApiError(400, "Identificador da solicitação inválido."); }
        auto recipe = validate_recipe(folder, input);
        const auto request_path = folder / "requests" / request_id;
        if (fs::is_regular_file(request_path)) {
            const auto existing = read(request_path);
            auto previous_recipe = load(folder / "jobs" / existing / "recipe.json");
            if (!previous_recipe.contains("output")) previous_recipe["output"] = "audio";
            if (!previous_recipe.contains("video_codec")) previous_recipe["video_codec"] = "auto";
            if (!previous_recipe.contains("video_acceleration")) previous_recipe["video_acceleration"] = "auto";
            if (previous_recipe != recipe) { throw ApiError(409, "Essa solicitação já foi usada para outra montagem."); }
            return load(folder / "jobs" / existing / "status.json");
        }
        std::size_t pending = 0;
        for (const auto& item : fs::directory_iterator(folder / "jobs")) {
            const auto state = load(item.path() / "status.json").at("status");
            if (state == "queued" || state == "running" || state == "cancelling") { ++pending; }
        }
        if (pending >= 3) { throw ApiError(409, "Esta sessão já tem três montagens na fila."); }
        const auto job = folder / "jobs" / random_hex(16); directory(job);
        write(job / "recipe.json", recipe.dump());
        status(job, "queued", "Na fila de montagem", 0);
        write(request_path, job.filename().string());
        { std::lock_guard lock(mutex); queue.push_back(job); }
        wake.notify_one();
        return load(job / "status.json");
    }
    void command(const fs::path& job, std::vector<std::string> args, double duration,
                 const std::string& phase, int percent) {
        if (cancelled(job)) { throw Interrupted(); }
        while (voice_busy(workspace / "var/run/voice_jobs")) {
            if (cancelled(job)) { throw Interrupted(); }
            status(job, "queued", "Aguardando a geração de voz concluir", percent);
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
        status(job, "running", phase, percent);
        const auto work = job / "work";
        const auto output = work / "stdout.log", error = work / "stderr.log";
        if (process(args, output, error, [this, job] { return cancelled(job); }, std::max(30.0, duration * 8 + 30), [] {}, [this, job, phase, percent, last = Clock::time_point{}, suspended = false]() mutable {
                if (Clock::now() - last < std::chrono::seconds(1)) { return suspended; }
                last = Clock::now();
                const bool busy = voice_busy(workspace / "var/run/voice_jobs");
                if (busy != suspended) { status(job, "running", busy ? "Pausado para priorizar a geração de voz" : phase, percent); suspended = busy; }
                return suspended;
            }) != 0) {
            throw ProcessingError("O processamento de mídia falhou. Verifique o arquivo e os cortes selecionados.");
        }
    }
    json measure(const fs::path& job, const fs::path& source, double duration, double target, double peak,
                 int channels, const std::string& phase, int percent) {
        auto args = ffmpeg();
        args.insert(args.end(), {"-i", source.string(), "-vn", "-ac", std::to_string(channels), "-af", norm_filter(target, peak), "-f", "null", "-"});
        command(job, args, duration, phase, percent);
        return loudness(job / "work/stderr.log");
    }
    void render(const fs::path& job) {
        directory(job / "work");
        const auto recipe = load(job / "recipe.json");
        const auto folder = job.parent_path().parent_path();
        if (recipe.value("kind", "") == "video-preview") {
            const auto asset_id = recipe.at("asset_id").get<std::string>();
            const bool result_preview = recipe.contains("source_job_id");
            const auto source = result_preview ? folder / "jobs" / recipe.at("source_job_id").get<std::string>() / "podcast.mp4" : folder / "assets" / (asset_id + ".audio");
            const auto info = load(result_preview ? source.parent_path() / "report.json" : folder / "assets" / (asset_id + ".json"));
            const double duration = info.at(result_preview ? "duration_seconds" : "duration");
            if (duration > 1800) throw ProcessingError("Prévia compatível limitada a arquivos de até 30 minutos.");
            if (cancelled(job)) throw Interrupted();
            status(job,"running","Verificando codificador VP9 para prévia",5);
            sister_media::MediaCapabilityManager manager;
            const auto encoder = [&] {
                try {
                    return manager.select({{"container","webm"},{"codec","vp9"},{"acceleration","cpu"},{"quality","speed"},{"purpose","preview"}});
                } catch (const std::exception& error) {
                    std::cerr << "podcast_preview_encoder_failed: " << error.what() << '\n';
                    throw ProcessingError("Não foi possível validar um codificador VP9 para a prévia. Consulte o log do Sister-Audio.");
                }
            }();
            if (cancelled(job)) throw Interrupted();
            auto args = sister_media::MediaCapabilityManager::apply({"ffmpeg","-hide_banner","-nostdin","-y","-i",source.string(),"-map","0:v:0","-map","0:a:0","-vf","scale=640:640:force_original_aspect_ratio=decrease:force_divisible_by=2,setsar=1,fps=24","-c:a","libopus","-b:a","96k","-threads","2","-fs","104857600","-map_metadata","-1",(job / "work/preview.webm").string()},encoder);
            command(job,args,duration,"Preparando prévia compatível do vídeo",20);
            auto report=manager.provenance(encoder);
            report["validation"]=manager.validate((job / "work/preview.webm").string(),"webm","vp9");
            if (!report.at("validation").at("valid").get<bool>() || std::abs(std::stod(report.at("validation").value("duration","0"))-duration)>0.15) throw ProcessingError("A prévia de vídeo não passou na validação de duração ou excedeu 100 MB.");
            fs::rename(job / "work/preview.webm",job / "preview.webm");
            write(job / "report.json",report.dump());fs::remove_all(job / "work");status(job,"completed","Prévia compatível pronta",100);return;
        }
        const int channels = recipe.at("channels");
        const double target = recipe.at("target_lufs"), peak = recipe.at("true_peak");
        const double total = recipe.at("expected_duration");
        const auto& clips = recipe.at("clips");
        json report{{"schema", "sister.podcast-report/1.0"}, {"title", recipe.at("title")},
                    {"target_lufs", target}, {"true_peak_ceiling_dbfs", peak}, {"expected_duration", total},
                    {"sample_rate", 48000}, {"channels", channels}, {"contributions", json::array()}};
        std::vector<fs::path> normalized;
        double placement = 0;
        for (std::size_t i = 0; i < clips.size(); ++i) {
            const auto& clip = clips[i];
            const double begin = clip.at("in"), duration = clip.at("out").get<double>() - begin;
            const auto asset = folder / "assets" / (clip.at("asset_id").get<std::string>() + ".audio");
            auto args = ffmpeg();
            args.insert(args.end(), {"-ss", decimal(begin), "-t", decimal(duration), "-i", asset.string(), "-vn", "-ac", std::to_string(channels), "-af", norm_filter(target, peak), "-f", "null", "-"});
            const int progress = static_cast<int>(i * 70 / clips.size());
            command(job, args, duration, "Medindo contribuição " + std::to_string(i + 1) + " de " + std::to_string(clips.size()), progress);
            const auto measured = loudness(job / "work/stderr.log");
            std::string filter;
            if (!measured.at("input_i").is_null()) { filter = norm_filter(target, peak, &measured) + ','; }
            const double fade = std::min(recipe.at("fade_ms").get<double>() / 1000, duration / 4);
            filter += "aresample=48000:async=1:first_pts=0,apad=whole_dur=" + decimal(duration) + ",atrim=duration=" + decimal(duration) + ",asetpts=PTS-STARTPTS,volume=" + decimal(clip.at("gain_db").get<double>()) + "dB";
            if (fade > 0) { filter += ",afade=t=in:d=" + decimal(fade) + ",afade=t=out:st=" + decimal(duration - fade) + ":d=" + decimal(fade); }
            const auto path = job / "work" / ("clip-" + std::to_string(i) + ".wav");
            args = ffmpeg();
            args.insert(args.end(), {"-ss", decimal(begin), "-t", decimal(duration), "-i", asset.string(), "-vn", "-ac", std::to_string(channels), "-ar", "48000", "-af", filter, "-c:a", "pcm_f32le", path.string()});
            command(job, args, duration, "Equilibrando contribuição " + std::to_string(i + 1), progress + static_cast<int>(30 / clips.size()));
            normalized.push_back(path);
            json detail = clip;
            detail["position_seconds"] = placement; detail["selected_duration"] = duration;
            detail["before"] = {{"integrated_lufs", measured["input_i"]}, {"true_peak_dbfs", measured["input_tp"]}, {"lra_lu", measured["input_lra"]}};
            detail["normalization_skipped_silence"] = measured["input_i"].is_null();
            report["contributions"].push_back(detail);
            placement += duration;
            if (i + 1 < clips.size()) {
                placement += clip["transition"] == "crossfade" ? -clip.at("crossfade_ms").get<double>() / 1000 : clip.at("pause_ms").get<double>() / 1000;
            }
        }
        auto args = ffmpeg();
        for (const auto& source : normalized) { args.insert(args.end(), {"-i", source.string()}); }
        std::string graph = "[0:a]anull[s0];";
        for (std::size_t i = 1; i < clips.size(); ++i) {
            const auto previous = "s" + std::to_string(i - 1), next = "s" + std::to_string(i);
            const auto& transition = clips[i - 1];
            if (transition["transition"] == "crossfade") {
                graph += '[' + previous + "][" + std::to_string(i) + ":a]acrossfade=d=" + decimal(transition.at("crossfade_ms").get<double>() / 1000) + ":c1=tri:c2=tri[" + next + "];";
            } else {
                graph += '[' + previous + "]apad=pad_dur=" + decimal(transition.at("pause_ms").get<double>() / 1000) + "[p" + std::to_string(i) + "];";
                graph += "[p" + std::to_string(i) + "][" + std::to_string(i) + ":a]concat=n=2:v=0:a=1[" + next + "];";
            }
        }
        graph.pop_back();
        const auto sequence = job / "work/sequence.wav";
        args.insert(args.end(), {"-filter_complex", graph, "-map", "[s" + std::to_string(clips.size() - 1) + "]", "-ar", "48000", "-c:a", "pcm_f32le", sequence.string()});
        command(job, args, total, "Montando blocos e transições", 72);
        auto measured = measure(job, sequence, total, target, peak, channels, "Medindo o programa completo", 78);
        std::string filter = measured["input_i"].is_null() ? "anull" : norm_filter(target, peak, &measured);
        args = ffmpeg();
        args.insert(args.end(), {"-i", sequence.string(), "-af", filter + ",aresample=48000,apad=whole_dur=" + decimal(total) + ",atrim=duration=" + decimal(total) + ",asetpts=PTS-STARTPTS", "-ar", "48000", "-ac", std::to_string(channels), "-c:a", "pcm_s24le", (job / "work/master.wav").string()});
        command(job, args, total, "Finalizando volume do podcast", 82);
        measured = measure(job, job / "work/master.wav", total, target, peak, channels, "Validando o master WAV", 86);
        const auto output_info = probe(job / "work/master.wav", job / "work");
        if (std::abs(output_info.at("duration").get<double>() - total) > 0.08) { throw ProcessingError("A duração final não corresponde aos cortes e pausas."); }
        report["duration_seconds"] = output_info.at("duration");
        report["after"] = {{"integrated_lufs", measured["input_i"]}, {"true_peak_dbfs", measured["input_tp"]}, {"lra_lu", measured["input_lra"]}};
        report["loudness_target_met"] = measured["input_i"].is_null() ? json(nullptr) : json(std::abs(measured["input_i"].get<double>() - target) <= 1);
        report["true_peak_target_met"] = measured["input_tp"].is_null() ? true : measured["input_tp"].get<double>() <= peak + 0.1;
        if (!report.at("true_peak_target_met").get<bool>()) { throw ProcessingError("O arquivo final excedeu o teto de pico configurado."); }
        fs::rename(job / "work/master.wav", job / "podcast.wav");
        report["exports"] = json::array({"wav"});
        for (const auto& format : {std::string("mp3"), std::string("ogg")}) {
            args = ffmpeg();
            args.insert(args.end(), {"-i", (job / "podcast.wav").string(), "-map_metadata", "-1", "-c:a", format == "mp3" ? "libmp3lame" : "libvorbis", "-q:a", format == "mp3" ? "2" : "5", (job / "work" / ("podcast." + format)).string()});
            try {
                command(job, args, total, "Exportando " + format, format == "mp3" ? 90 : 95);
                const auto decoded = measure(job, job / "work" / ("podcast." + format), total, target, peak, channels, "Verificando exportação " + format, format == "mp3" ? 91 : 96);
                // Lossy encoding can create intersample overshoot. Lower only this export and encode from the WAV master again.
                if (!decoded["input_tp"].is_null() && decoded["input_tp"].get<double>() > -1) {
                    const auto margin = -1.2 - decoded["input_tp"].get<double>();
                    args.insert(args.end() - 1, {"-af", "volume=" + decimal(margin) + "dB"});
                    command(job, args, total, "Ajustando margem de pico em " + format, format == "mp3" ? 92 : 97);
                }
                const auto verified = measure(job, job / "work" / ("podcast." + format), total, target, peak, channels, "Validando " + format, format == "mp3" ? 93 : 98);
                if (!verified["input_tp"].is_null() && verified["input_tp"].get<double>() > -0.95) { throw ProcessingError("Pico excedido na exportação."); }
                fs::rename(job / "work" / ("podcast." + format), job / ("podcast." + format));
                report["exports"].push_back(format);
                report["encoded_metrics"][format] = {{"integrated_lufs", verified["input_i"]}, {"true_peak_dbfs", verified["input_tp"]}};
            } catch (const Interrupted&) { throw; }
            catch (const std::exception&) { report["export_unavailable"].push_back(format); }
        }
        if (recipe.value("output", "audio") == "video") {
            std::vector<sister_video::PodcastClip> video_clips;
            for (std::size_t i = 0; i < clips.size(); ++i) {
                const auto& clip = clips[i];
                const auto asset = folder / "assets" / clip.at("asset_id").get<std::string>();
                const auto metadata = load(asset.string() + ".json");
                const bool last = i + 1 == clips.size();
                video_clips.push_back({asset.string() + ".audio", clip.at("in"), clip.at("out").get<double>() - clip.at("in").get<double>(),
                    !last && clip["transition"] == "pause" ? clip.at("pause_ms").get<double>() / 1000 : 0,
                    !last && clip["transition"] == "crossfade" ? clip.at("crossfade_ms").get<double>() / 1000 : 0, metadata.value("has_video", false)});
            }
            const auto media_evidence = sister_video::render_podcast(video_clips, job / "work", job / "podcast.wav", total,
                [this, &job](const auto& arguments, double duration, const std::string& phase) { command(job, arguments, duration, phase, 99); },
                [this, &job](const auto& arguments) { return process(arguments, job / "work/encoder.out", job / "work/encoder.log", [this, job] { return cancelled(job); }, 30) == 0; }, {{"container","mp4"},{"codec",recipe.value("video_codec","auto")},{"acceleration",recipe.value("video_acceleration","auto")},{"quality","balanced"},{"purpose","distribution"}}, [this,&job] { return cancelled(job); });
            const auto video_info = probe(job / "work/podcast.mp4", job / "work");
            if (!video_info.value("has_video", false) || std::abs(video_info.at("duration").get<double>() - total) > 0.12)
                throw ProcessingError("O vídeo final não corresponde à duração da edição.");
            const auto metrics = measure(job, job / "work/podcast.mp4", total, target, peak, channels, "Validando áudio do MP4", 99);
            if (!metrics["input_tp"].is_null() && metrics["input_tp"].get<double>() > -0.95) throw ProcessingError("O áudio do MP4 excedeu o teto de pico. Reduza o teto WAV e tente novamente.");
            fs::rename(job / "work/podcast.mp4", job / "podcast.mp4");
            report["exports"].push_back("mp4");
            report["media_provenance"] = media_evidence;
            report["video"] = {{"width", 1280}, {"height", 720}, {"fps", 30}, {"duration_seconds", video_info.at("duration")}};
            report["encoded_metrics"]["mp4"] = {{"integrated_lufs", metrics["input_i"]}, {"true_peak_dbfs", metrics["input_tp"]}};
        }
        if (cancelled(job)) { throw Interrupted(); }
        report["originals_preserved"] = true;
        report["speaker_identity_score"] = nullptr;
        report["created_at"] = epoch();
        write(job / "report.json", report.dump(2));
        fs::remove_all(job / "work");
        status(job, "completed", "Podcast pronto", 100);
    }
    void loop() {
        while (!stopping) {
            fs::path job;
            {
                std::unique_lock lock(mutex);
                wake.wait_for(lock, std::chrono::seconds(1), [this] { return stopping || !queue.empty(); });
                if (stopping) { break; }
                if (queue.empty()) { continue; }
                job = queue.front(); queue.pop_front();
            }
            try {
                while (voice_busy(workspace / "var/run/voice_jobs")) {
                    if (cancelled(job)) { throw Interrupted(); }
                    status(job, "queued", "Aguardando a geração de voz concluir", 0);
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                }
                if (cancelled(job)) { throw Interrupted(); }
                render(job);
            } catch (const Interrupted&) {
                for (const auto& name : {"work", "podcast.wav", "podcast.mp3", "podcast.ogg", "podcast.mp4", "report.json"}) { fs::remove_all(job / name); }
                status(job, "cancelled", "Montagem interrompida", 0);
            } catch (const std::exception& error) {
                for (const auto& name : {"work", "podcast.wav", "podcast.mp3", "podcast.ogg", "podcast.mp4", "report.json"}) { fs::remove_all(job / name); }
                status(job, "failed", dynamic_cast<const ProcessingError*>(&error) || dynamic_cast<const ApiError*>(&error) ? error.what() : "Não foi possível montar o podcast. Verifique as contribuições e os cortes.", 0);
            }
        }
    }
};

PodcastStudio::PodcastStudio(fs::path root, fs::path workspace, std::string owner)
    : impl_(std::make_unique<Impl>(std::move(root), std::move(workspace), std::move(owner))) {}
PodcastStudio::~PodcastStudio() = default;
PodcastResponse PodcastStudio::handle(const PodcastRequest& request) {
    PodcastResponse reply;
    try {
        std::lock_guard record_lock(impl_->records_mutex);
        const auto folder = impl_->session(request, request.method == "GET" && request.path == "/api/podcast/session", reply.headers);
        directory(folder / "episodes"); directory(folder / "previews");
        json value;
        const bool get = request.method == "GET" || request.method == "HEAD";
        const auto job_status = [](const fs::path& job) {
            auto state = load(job / "status.json");
            const auto recipe = load(job / "recipe.json");
            state["title"] = recipe.at("title");
            state["episode_id"] = recipe.value("episode_id", "");
            if (fs::exists(job / "cancel") && (state["status"] == "running" || state["status"] == "queued")) {
                state["status"] = "cancelling"; state["phase"] = "Interrompendo montagem";
            }
            return state;
        };
        if (get && request.path == "/api/podcast/session") {
            value = {{"retention_days", 30}, {"assets", impl_->assets(folder)}};
        } else if (get && request.path == "/api/podcast/episodes") {
            value = json::array();
            for (const auto& entry : fs::directory_iterator(folder / "episodes")) {
                if (entry.path().extension() != ".json") continue;
                const auto record = load(entry.path());
                value.push_back({{"id", record.at("id")}, {"version", record.at("version")}, {"title", record.at("recipe").at("title")},
                    {"updated_at", record.at("updated_at")}, {"clips", record.at("recipe").at("clips").size()}, {"output", record.at("recipe").value("output", "audio")}});
            }
        } else if (request.method == "POST" && request.path == "/api/podcast/episodes") {
            value = impl_->save_episode(folder, json::parse(request.body)); reply.status = 201;
        } else if (get && request.path == "/api/podcast/assets") {
            value = impl_->assets(folder);
        } else if (request.method == "POST" && request.path == "/api/podcast/assets/upload") {
            value = impl_->add_asset(folder, decoded_name(header(request, "x-audio-name")), request.body); reply.status = 201;
        } else if (get && request.path == "/api/podcast/voice-library") {
            value = impl_->voice_catalog(folder);
        } else if (request.method == "POST" && request.path == "/api/podcast/assets/from-voice") {
            const auto input = json::parse(request.body);
            const auto source_id = text_value(input, "id", "", 36);
            if (!uuid(source_id)) { throw ApiError(400, "Locução inválida."); }
            const auto catalog = impl_->voice_catalog(folder);
            auto item = std::find_if(catalog.begin(), catalog.end(), [&](const json& candidate) { return candidate.value("id", "") == source_id; });
            if (item == catalog.end()) { throw ApiError(404, "Locução concluída não encontrada."); }
            const auto temp = folder / "import-voice"; directory(temp);
            const int result = process({"curl", "--silent", "--fail", "--max-time", "30", "--max-filesize", "52428800", "--cacert",
                impl_->voice_ca().string(), "https://127.0.0.1:18043/outputs/" + source_id + ".wav"},
                temp / "audio.wav", temp / "error.log", [] { return false; }, 32);
            try {
                if (result != 0) { throw ApiError(503, "Não foi possível copiar a locução concluída. Tente enviar o arquivo."); }
                value = impl_->add_asset(folder, item->value("name", "Locução") + ".wav", read(temp / "audio.wav"), "voice-library");
                fs::remove_all(temp); reply.status = 201;
            } catch (...) { fs::remove_all(temp); throw; }
        } else if (request.path == "/api/podcast/jobs" && request.method == "POST") {
            value = impl_->create(folder, json::parse(request.body)); reply.status = 202;
        } else if (request.path == "/api/podcast/jobs" && get) {
            value = json::array();
            for (const auto& item : fs::directory_iterator(folder / "jobs")) { value.push_back(job_status(item.path())); }
        } else {
            std::smatch match;
            if (std::regex_match(request.path, match, std::regex("/api/podcast/episodes/([0-9a-f]{32})"))) {
                const auto path = folder / "episodes" / (match[1].str() + ".json");
                if (!fs::is_regular_file(path)) throw ApiError(404, "Episódio não encontrado nesta sessão.");
                if (get) value = load(path);
                else if (request.method == "PUT") value = impl_->save_episode(folder, json::parse(request.body), match[1].str());
                else if (request.method == "DELETE") {
                    const auto input = json::parse(request.body);
                    if (!input.contains("version") || input.at("version") != load(path).at("version")) throw ApiError(409, "O episódio foi alterado. Atualize a lista antes de excluir.");
                    fs::remove(path); value = {{"deleted", true}};
                } else throw ApiError(405, "Método não permitido.");
            } else if (std::regex_match(request.path, match, std::regex("/api/podcast/assets/([0-9a-f]{32})(/audio|/preview|/preview-status)?")) ||
                       std::regex_match(request.path, match, std::regex("/api/podcast/jobs/([0-9a-f]{32})(/preview|/preview-status)"))) {
                const bool result_preview = request.path.starts_with("/api/podcast/jobs/");
                const auto source_job = folder / "jobs" / match[1].str();
                const auto asset = folder / "assets" / match[1].str();
                if (result_preview && (!fs::is_regular_file(source_job / "status.json") || !fs::is_regular_file(source_job / "podcast.mp4"))) throw ApiError(404,"Vídeo da montagem não encontrado.");
                if (result_preview && job_status(source_job)["status"] != "completed") throw ApiError(409,"A montagem ainda não foi concluída.");
                if (!result_preview && !fs::is_regular_file(asset.string() + ".json")) { throw ApiError(404, "Contribuição não encontrada."); }
                const auto suffix=match[2].str();
                if (suffix=="/preview" || suffix=="/preview-status") {
                    const auto preview=folder / "previews" / ((result_preview ? "result-" : "") + match[1].str());
                    if (request.method=="POST" && suffix=="/preview") {
                        if (!result_preview && !load(asset.string()+".json").value("has_video",false)) throw ApiError(400,"Este arquivo não contém vídeo.");
                        if (fs::is_regular_file(preview / "status.json")) {
                            const auto state=load(preview / "status.json");
                            if (state["status"]=="queued" || state["status"]=="running" || state["status"]=="completed") {value=state;reply.body=value.dump();return reply;}
                        }
                        std::size_t pending=0;
                        for (const auto& item:fs::directory_iterator(folder / "previews")) if(fs::is_regular_file(item.path()/"status.json")) {
                            const auto state=load(item.path()/"status.json");if(state["status"]=="queued"||state["status"]=="running")++pending;
                        }
                        if(pending>=3)throw ApiError(409,"Aguarde a preparação das prévias em andamento.");
                        json preview_recipe{{"kind","video-preview"},{"asset_id",match[1].str()}};
                        if (result_preview) preview_recipe["source_job_id"] = match[1].str();
                        directory(preview);write(preview / "recipe.json",preview_recipe.dump());
                        impl_->status(preview,"queued","Na fila de prévias compatíveis",0);
                        {std::lock_guard lock(impl_->mutex);impl_->queue.push_back(preview);}impl_->wake.notify_one();
                        value=load(preview / "status.json");reply.status=202;
                    } else if(get) {
                        if(!fs::is_regular_file(preview/"status.json"))throw ApiError(404,"Prévia ainda não solicitada.");
                        value=load(preview / "status.json");
                        if(suffix=="/preview") {
                            if(value["status"]!="completed")throw ApiError(409,"Prévia ainda não disponível.");
                            reply.media=preview/"preview.webm";reply.media_type="video/webm";reply.filename="preview-"+match[1].str()+".webm";return reply;
                        }
                    } else throw ApiError(405,"Método não permitido.");
                } else if (get && suffix=="/audio") {
                    reply.media = asset.string() + ".audio";
                    const auto metadata = load(asset.string() + ".json");
                    const auto format = metadata.value("format", "");
                    reply.media_type = metadata.value("has_video", false) ? (format == "ogg" ? "video/ogg" : format.find("matroska") != std::string::npos ? "video/webm" : "video/mp4") : format == "wav" ? "audio/wav" : format == "mp3" ? "audio/mpeg" : format == "ogg" ? "audio/ogg" : format == "flac" ? "audio/flac" : format.find("matroska") != std::string::npos ? "audio/webm" : "audio/mp4";
                    reply.filename = "contribuicao-" + match[1].str();
                    return reply;
                } else if (request.method == "DELETE" && !match[2].matched) {
                    for (const auto& item : fs::directory_iterator(folder / "episodes")) {
                        if (item.path().extension() != ".json") continue;
                        const auto saved_episode = load(item.path());
                        const auto references = saved_episode.at("recipe").value("asset_ids",json::array());
                        if (std::find(references.begin(),references.end(),match[1].str())!=references.end()) throw ApiError(409,"Arquivo associado a episódio salvo. Remova a associação antes de excluir.");
                        for (const auto& clip : saved_episode.at("recipe").at("clips")) {
                            if (clip.at("asset_id") == match[1].str()) throw ApiError(409, "Arquivo usado em episódio salvo. Remova a referência ou exclua o episódio primeiro.");
                        }
                    }
                    for (const auto& item : fs::directory_iterator(folder / "jobs")) {
                        const auto recipe = load(item.path() / "recipe.json");
                        for (const auto& clip : recipe.at("clips")) {
                            if (clip.at("asset_id") == match[1].str()) { throw ApiError(409, "Exclua primeiro as montagens que usam essa contribuição."); }
                        }
                    }
                    const auto preview=folder / "previews" / match[1].str();
                    if(fs::is_regular_file(preview/"status.json")) {
                        const auto state=load(preview/"status.json");
                        if(state["status"]=="queued"||state["status"]=="running")throw ApiError(409,"Aguarde a preparação da prévia antes de excluir o arquivo.");
                    }
                    fs::remove_all(preview);
                    fs::remove(asset.string() + ".audio"); fs::remove(asset.string() + ".json"); value = {{"deleted", true}};
                } else { throw ApiError(405, "Método não permitido."); }
            } else if (std::regex_match(request.path, match, std::regex("/api/podcast/jobs/([0-9a-f]{32})(/(cancel|recipe|report|wav|mp3|ogg|mp4))?"))) {
                const auto job = folder / "jobs" / match[1].str();
                if (!fs::is_regular_file(job / "status.json")) { throw ApiError(404, "Montagem não encontrada nesta sessão."); }
                auto state = job_status(job);
                const auto action = match[3].str();
                const bool active = state["status"] == "queued" || state["status"] == "running" || state["status"] == "cancelling";
                if (get && action.empty()) { value = state; }
                else if (request.method == "POST" && action == "cancel") {
                    if (active) { write(job / "cancel", "requested"); }
                    value = job_status(job); impl_->wake.notify_one();
                } else if (get && action == "recipe") { value = load(job / "recipe.json"); }
                else if (get && (action == "report" || action == "wav" || action == "mp3" || action == "ogg" || action == "mp4")) {
                    if (state["status"] != "completed") { throw ApiError(409, "A montagem ainda não foi concluída."); }
                    if (action == "report") { value = load(job / "report.json"); }
                    else {
                        reply.media = job / ("podcast." + action);
                        if (!fs::is_regular_file(reply.media)) { throw ApiError(404, "Formato indisponível nesta instalação."); }
                        reply.media_type = action == "wav" ? "audio/wav" : action == "mp3" ? "audio/mpeg" : action == "mp4" ? "video/mp4" : "audio/ogg";
                        reply.filename = "podcast-" + match[1].str() + '.' + action; return reply;
                    }
                } else if (request.method == "DELETE" && action.empty()) {
                    if (active) { throw ApiError(409, "Interrompa e aguarde a montagem antes de excluir."); }
                    const auto result_preview = folder / "previews" / ("result-" + match[1].str());
                    if (fs::is_regular_file(result_preview / "status.json")) {
                        const auto preview_state = load(result_preview / "status.json");
                        if (preview_state["status"] == "queued" || preview_state["status"] == "running") throw ApiError(409,"Aguarde a preparação da prévia antes de excluir.");
                    }
                    for (const auto& entry : fs::directory_iterator(folder / "requests")) {
                        if (read(entry.path()) == match[1].str()) { fs::remove(entry.path()); }
                    }
                    fs::remove_all(result_preview);
                    fs::remove_all(job); value = {{"deleted", true}};
                } else { throw ApiError(405, "Método não permitido."); }
            } else { throw ApiError(404, "Recurso não encontrado."); }
        }
        reply.body = value.dump();
    } catch (const ApiError& error) {
        reply.status = error.status; reply.body = json{{"error", error.what()}}.dump();
    } catch (const json::exception&) {
        reply.status = 400; reply.body = json{{"error", "Dados da montagem inválidos."}}.dump();
    } catch (const std::exception&) {
        reply.status = 500; reply.body = json{{"error", "Não foi possível concluir a operação de montagem."}}.dump();
    }
    return reply;
}
} // namespace sister_audio

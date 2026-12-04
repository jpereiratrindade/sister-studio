#include "sister_audio/sound_lab.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <regex>
#include <stdexcept>
#include <sys/file.h>
#include <unistd.h>
#include <openssl/rand.h>

namespace sister_audio::sound_lab {
using Json = nlohmann::json;
namespace {
constexpr int rate = 44100;
constexpr double pi = 3.14159265358979323846;
const std::array<std::string, 8> instruments = {
    "kick", "snare", "hat_closed", "hat_open", "tom", "floor_tom", "crash", "rim"};
void require(bool valid, const char* message) {
    if (!valid) throw std::invalid_argument(message);
}
int integer(const Json& value, int low, int high) {
    require(value.is_number_integer(), "Esperado número inteiro.");
    const auto number = value.get<std::int64_t>();
    require(number >= low && number <= high, "Número fora do limite.");
    return static_cast<int>(number);
}
void text(const Json& value, std::size_t limit) {
    require(value.is_string(), "Esperado texto.");
    const auto string = value.get<std::string>();
    require(!string.empty() && string.size() <= limit, "Texto vazio ou muito longo.");
    require(std::none_of(string.begin(), string.end(), [](unsigned char c) { return c < 32 || c == 127; }),
            "Texto contém caracteres de controle.");
}
double duration(const Json& score) {
    return score.at("bars").size() * score.at("timing").at("beats_per_bar").get<int>() *
           60.0 / score.at("timing").at("bpm").get<int>();
}
Json read(const std::filesystem::path& path) {
    require(!std::filesystem::is_symlink(path), "Referência inválida.");
    std::ifstream input(path);
    if (!input) throw std::runtime_error("Registro indisponível.");
    return Json::parse(input);
}
void save(const std::filesystem::path& path, const Json& value) {
    const auto temporary = path.string() + ".tmp";
    int fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) throw std::runtime_error("Não foi possível salvar.");
    const auto data = value.dump(2);
    std::size_t offset = 0;
    while (offset < data.size()) {
        const auto written = write(fd, data.data() + offset, data.size() - offset);
        if (written <= 0) { close(fd); unlink(temporary.c_str()); throw std::runtime_error("Falha de escrita."); }
        offset += static_cast<std::size_t>(written);
    }
    const auto synced = fsync(fd);
    close(fd);
    if (synced != 0) { unlink(temporary.c_str()); throw std::runtime_error("Falha de sincronização."); }
    std::filesystem::rename(temporary, path);
    const int directory = open(path.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory >= 0) { fsync(directory); close(directory); }
}
struct Lock {
    int fd;
    explicit Lock(const std::filesystem::path& path) {
        fd = open(path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0) throw std::runtime_error("Trava indisponível.");
        if (flock(fd, LOCK_EX) != 0) { close(fd); throw std::runtime_error("Trava indisponível."); }
    }
    ~Lock() { close(fd); }
};
PodcastResponse reply(int status, const Json& body) {
    PodcastResponse result;
    result.status = status;
    result.body = body.dump();
    return result;
}
std::string opaque_id() {
    std::array<unsigned char, 16> bytes{};
    if (RAND_bytes(bytes.data(), bytes.size()) != 1) throw std::runtime_error("ID indisponível.");
    std::string result;
    for (auto byte : bytes) { result += "0123456789abcdef"[byte >> 4]; result += "0123456789abcdef"[byte & 15]; }
    return result;
}
}

Json validate(Json score) {
    require(score.is_object(), "Partitura deve ser um objeto.");
    require(score.value("format", std::string{}) == "SIS-SOUND-SCORE" &&
            score.value("version", std::string{}) == "0.1.0", "Formato ou versão incompatível.");
    text(score.at("title"), 240);
    require(score.value("engine", std::string{"procedural-0.1.0"}) == "procedural-0.1.0", "Motor incompatível.");
    score["engine"] = "procedural-0.1.0";
    if (!score.contains("seed")) score["seed"] = 1;
    integer(score["seed"], 0, 2147483647);
    const auto& timing = score.at("timing");
    integer(timing.at("bpm"), 40, 240);
    const int beats = integer(timing.at("beats_per_bar"), 1, 7);
    integer(timing.at("beat_unit"), 4, 4);
    const int steps = integer(timing.at("steps_per_bar"), 4, 32);
    require(steps % beats == 0, "Passos devem ser divisíveis pelo número de tempos.");
    auto& bars = score.at("bars");
    require(bars.is_array() && !bars.empty() && bars.size() <= 32, "Use de 1 a 32 compassos.");
    require(duration(score) <= 120, "Duração máxima: 120 segundos.");
    std::size_t events = 0;
    double voice_seconds = 0;
    for (std::size_t index = 0; index < bars.size(); ++index) {
        auto& bar = bars[index];
        require(bar.is_object(), "Compasso inválido.");
        integer(bar.at("bar"), static_cast<int>(index + 1), static_cast<int>(index + 1));
        if (bar.contains("label")) text(bar["label"], 160);
        if (bar.contains("silence")) require(bar["silence"].is_boolean(), "Silêncio deve ser booleano.");
        auto& tracks = bar.at("tracks");
        require(tracks.is_object(), "Faixas inválidas.");
        for (const auto& [instrument, notes] : tracks.items()) {
            require(std::find(instruments.begin(), instruments.end(), instrument) != instruments.end(), "Instrumento desconhecido.");
            require(notes.is_array() && notes.size() <= static_cast<std::size_t>(steps), "Eventos inválidos.");
            std::array<bool, 32> occupied{};
            for (const auto& note : notes) {
                require(note.is_array() && note.size() == 2, "Evento deve conter [passo, intensidade].");
                const auto step = integer(note[0], 0, steps - 1);
                integer(note[1], 1, 127);
                require(!occupied[step], "Passo duplicado na faixa.");
                occupied[step] = true;
                ++events;
                const std::array<double, 8> lengths = {0.7, 0.3, 0.09, 0.5, 0.5, 0.8, 1.5, 0.12};
                voice_seconds += lengths[static_cast<std::size_t>(std::find(instruments.begin(), instruments.end(), instrument) - instruments.begin())];
            }
            require(!bar.value("silence", false) || notes.empty(), "Compasso silencioso não admite eventos.");
        }
    }
    require(events <= 2048 && voice_seconds <= 256 && score.dump().size() <= 262144, "Partitura excede o limite.");
    return score;
}

std::string render(const Json& input) {
    const auto score = validate(input);
    const auto count = static_cast<std::size_t>(std::llround(duration(score) * rate));
    std::vector<std::array<double, 2>> samples(count, {0, 0});
    const auto& timing = score["timing"];
    const double bar_seconds = timing["beats_per_bar"].get<int>() * 60.0 / timing["bpm"].get<int>();
    const double step_seconds = bar_seconds / timing["steps_per_bar"].get<int>();
    const auto& bars = score["bars"];
    for (std::size_t b = 0; b < bars.size(); ++b) {
        if (bars[b].value("silence", false)) continue;
        std::size_t stop = count;
        for (std::size_t next = b + 1; next < bars.size(); ++next) {
            if (bars[next].value("silence", false)) { stop = static_cast<std::size_t>(std::llround(next * bar_seconds * rate)); break; }
        }
        for (std::size_t instrument = 0; instrument < instruments.size(); ++instrument) {
            const auto& tracks = bars[b]["tracks"];
            if (!tracks.contains(instruments[instrument])) continue;
            for (const auto& note : tracks[instruments[instrument]]) {
                const int step = note[0].get<int>();
                const double gain = note[1].get<int>() / 127.0 * 0.42;
                const auto start = static_cast<std::size_t>(std::llround((b * bar_seconds + step * step_seconds) * rate));
                const std::array<double, 8> lengths = {0.7, 0.3, 0.09, 0.5, 0.5, 0.8, 1.5, 0.12};
                const auto end = std::min(stop, start + static_cast<std::size_t>(lengths[instrument] * rate));
                std::uint32_t random = score["seed"].get<std::uint32_t>() ^
                    (static_cast<std::uint32_t>(b + 1) * 73856093u) ^
                    (static_cast<std::uint32_t>(instrument + 1) * 19349663u) ^
                    (static_cast<std::uint32_t>(step + 1) * 83492791u);
                double previous = 0;
                double phase = 0;
                const double pan = (static_cast<int>(instrument % 3) - 1) * 0.22;
                for (auto frame = start; frame < end; ++frame) {
                    const double t = (frame - start) / static_cast<double>(rate);
                    random ^= random << 13; random ^= random >> 17; random ^= random << 5;
                    const double noise = random / 2147483647.5 - 1.0;
                    const double high = (noise - previous) * 0.5;
                    previous = noise;
                    double sound = 0;
                    switch (instrument) {
                    case 0: phase += 2 * pi * (46 + 105 * std::exp(-35 * t)) / rate;
                        sound = std::sin(phase) * std::exp(-9 * t) + noise * 0.13 * std::exp(-180 * t); break;
                    case 1: sound = (noise * 0.8 + std::sin(2 * pi * 180 * t) * 0.3) * std::exp(-19 * t); break;
                    case 2: sound = high * std::exp(-65 * t); break;
                    case 3: sound = high * std::exp(-10 * t); break;
                    case 4: case 5: phase += 2 * pi * ((instrument == 4 ? 120 : 65) + 55 * std::exp(-20 * t)) / rate;
                        sound = std::sin(phase) * std::exp(-(instrument == 4 ? 9 : 6) * t); break;
                    case 6: sound = (high * 0.8 + std::sin(2 * pi * 3711 * t) * 0.1) * std::exp(-4 * t); break;
                    case 7: sound = (std::sin(2 * pi * 880 * t) + noise * 0.45) * std::exp(-65 * t); break;
                    }
                    const double attack = std::min(1.0, t * 1500);
                    const double release = std::min(1.0, (end - frame) / (rate * 0.003));
                    samples[frame][0] += sound * gain * attack * release * std::sqrt((1 - pan) * 0.5);
                    samples[frame][1] += sound * gain * attack * release * std::sqrt((1 + pan) * 0.5);
                }
            }
        }
    }
    double peak = 1;
    for (const auto& frame : samples) for (double value : frame) peak = std::max(peak, std::abs(value));
    std::string output;
    output.reserve(44 + count * 4);
    const auto put = [&output](std::uint32_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) output.push_back(static_cast<char>((value >> (i * 8)) & 255));
    };
    output += "RIFF"; put(static_cast<std::uint32_t>(36 + count * 4), 4); output += "WAVEfmt ";
    put(16, 4); put(1, 2); put(2, 2); put(rate, 4); put(rate * 4, 4); put(4, 2); put(16, 2);
    output += "data"; put(static_cast<std::uint32_t>(count * 4), 4);
    for (const auto& frame : samples) for (double value : frame) {
        const auto pcm = static_cast<std::int16_t>(std::llround(value / peak * 30000));
        put(static_cast<std::uint16_t>(pcm), 2);
    }
    return output;
}

PodcastResponse handle(const PodcastRequest& request, const std::filesystem::path& root, const std::string& owner) {
    const auto enabled = std::getenv("SISTER_SOUND_LAB_ENABLED");
    if (enabled && std::string(enabled) == "0") return reply(404, {{"error", "Sound Lab desativado."}});
    if (owner.empty()) return reply(503, {{"error", "Workspace local indisponível."}});
    const auto origin = request.headers.find("origin"), host = request.headers.find("host");
    if (request.method != "GET" && origin != request.headers.end() &&
        (host == request.headers.end() || origin->second != "http://" + host->second))
        return reply(403, {{"error", "Origem não permitida."}});
    try {
        const auto directory = root / owner;
        require(!std::filesystem::is_symlink(root) && !std::filesystem::is_symlink(directory), "Diretório inválido.");
        std::filesystem::create_directories(directory);
        std::filesystem::permissions(root, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace);
        std::filesystem::permissions(directory, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace);
        Lock lock(directory / ".lock");
        const std::string prefix = "/api/sound-lab/";
        const auto action = request.path.substr(prefix.size());
        Json body;
        if (request.method == "POST" || request.method == "PUT" || request.method == "DELETE") {
            require(request.body.size() <= 262144, "Requisição excede 256 KiB.");
            int depth = 0;
            bool quoted = false, escaped = false;
            for (const char character : request.body) {
                if (quoted) {
                    if (escaped) escaped = false;
                    else if (character == '\\') escaped = true;
                    else if (character == '\"') quoted = false;
                } else if (character == '\"') quoted = true;
                else if (character == '{' || character == '[') {
                    ++depth;
                    require(depth <= 32, "JSON excede a profundidade permitida.");
                } else if (character == '}' || character == ']') --depth;
            }
            body = Json::parse(request.body);
        }
        if ((action == "validate" || action == "render") && request.method == "POST") {
            const auto score = validate(body);
            if (action == "validate") return reply(200, {{"score", score}, {"duration_seconds", duration(score)}});
            PodcastResponse result;
            result.body = render(score);
            result.media_type = "audio/wav";
            result.headers = "Content-Disposition: attachment; filename=\"sound-lab.wav\"\r\n";
            return result;
        }
        if (action == "projects" && request.method == "GET") {
            Json records = Json::array();
            for (const auto& entry : std::filesystem::directory_iterator(directory)) {
                if (!std::regex_match(entry.path().filename().string(), std::regex("[0-9a-f]{32}\\.json"))) continue;
                const auto record = read(entry.path());
                records.push_back({{"id", record.at("id")}, {"version", record.at("version")},
                                   {"title", record.at("score").at("title")}, {"duration_seconds", duration(record.at("score"))}});
            }
            return reply(200, records);
        }
        if (action == "projects" && request.method == "POST") {
            std::size_t count = 0;
            for (const auto& entry : std::filesystem::directory_iterator(directory)) if (entry.path().extension() == ".json") ++count;
            require(count < 200, "Limite de 200 projetos atingido.");
            const auto score = validate(body);
            const auto id = opaque_id();
            Json record = {{"id", id}, {"version", 1}, {"score", score}};
            save(directory / (id + ".json"), record);
            return reply(201, record);
        }
        if (action.rfind("projects/", 0) == 0) {
            const auto id = action.substr(9);
            require(std::regex_match(id, std::regex("[0-9a-f]{32}")), "ID inválido.");
            const auto path = directory / (id + ".json");
            if (!std::filesystem::exists(path)) return reply(404, {{"error", "Projeto não encontrado."}});
            auto record = read(path);
            if (request.method == "GET") return reply(200, record);
            if (request.method == "PUT" || request.method == "DELETE") {
                if (!body.contains("version") || body["version"] != record["version"])
                    return reply(409, {{"error", "Projeto alterado em outra aba. Reabra antes de salvar."}});
                if (request.method == "DELETE") { std::filesystem::remove(path); return reply(200, {{"deleted", true}}); }
                record["score"] = validate(body.at("score"));
                record["version"] = record["version"].get<int>() + 1;
                save(path, record);
                return reply(200, record);
            }
        }
        return reply(404, {{"error", "Endpoint não encontrado."}});
    } catch (const Json::exception&) { return reply(400, {{"error", "JSON inválido ou campos obrigatórios ausentes."}});
    } catch (const std::invalid_argument& error) { return reply(400, {{"error", error.what()}});
    } catch (const std::exception&) { return reply(503, {{"error", "Armazenamento do Sound Lab indisponível."}}); }
}
}

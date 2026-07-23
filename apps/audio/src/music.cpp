#include "sister_audio/music.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <regex>
#include <sstream>
#include <stdexcept>

namespace sister_audio {
namespace {

constexpr int kTicksPerQuarter = 480;
constexpr std::array<int, 7> kMajorScale{0, 2, 4, 5, 7, 9, 11};
constexpr std::array<int, 7> kMinorScale{0, 2, 3, 5, 7, 8, 10};

int key_pitch_class(const std::string& key) {
    static const std::array<std::pair<const char*, int>, 12> keys{{
        {"C", 0}, {"C#", 1}, {"D", 2}, {"D#", 3}, {"E", 4}, {"F", 5},
        {"F#", 6}, {"G", 7}, {"G#", 8}, {"A", 9}, {"A#", 10}, {"B", 11},
    }};
    const auto found = std::find_if(keys.begin(), keys.end(), [&](const auto& item) { return key == item.first; });
    return found == keys.end() ? -1 : found->second;
}

const std::array<int, 7>& scale_intervals(const std::string& scale) {
    return scale == "major" ? kMajorScale : kMinorScale;
}

int diatonic_pitch(int root, const std::string& scale_name, int degree, int octave) {
    const auto& scale = scale_intervals(scale_name);
    const int normalized = ((degree % 7) + 7) % 7;
    const int octave_shift = degree >= 0 ? degree / 7 : (degree - 6) / 7;
    return 12 * (octave + octave_shift) + root + scale[static_cast<std::size_t>(normalized)];
}

double number_value(const std::string& json, const std::string& key, double fallback) {
    const std::regex pattern("\"" + key + "\"\\s*:\\s*(-?[0-9]+(?:\\.[0-9]+)?)");
    std::smatch match;
    return std::regex_search(json, match, pattern) ? std::stod(match[1].str()) : fallback;
}

std::string string_value(const std::string& json, const std::string& key, const std::string& fallback) {
    const std::regex pattern("\"" + key + "\"\\s*:\\s*\"([^\"]*)\"");
    std::smatch match;
    return std::regex_search(json, match, pattern) ? match[1].str() : fallback;
}

bool bool_value(const std::string& json, const std::string& key, bool fallback) {
    const std::regex pattern("\"" + key + "\"\\s*:\\s*(true|false)");
    std::smatch match;
    return std::regex_search(json, match, pattern) ? match[1].str() == "true" : fallback;
}

std::uint64_t unsigned_value(const std::string& json, const std::string& key, std::uint64_t fallback) {
    const std::regex pattern("\"" + key + "\"\\s*:\\s*([0-9]+)");
    std::smatch match;
    return std::regex_search(json, match, pattern) ? std::stoull(match[1].str()) : fallback;
}

struct InstrumentChoice {
    const char* name;
    int program;
    int bank{-1};
    bool program_change{false};
};

InstrumentChoice instrument_choice(const GenerationRequest& request, TrackRole role) {
    if (request.ensemble == "acoustic") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria acústica", 0, -1, true};
            case TrackRole::Bass:
                return {"Contrabaixo acústico", 32};
            case TrackRole::Harmony:
                return {"Violão de nylon", 24};
            case TrackRole::Melody:
                return {"Flauta", 73};
        }
    }
    if (request.ensemble == "jazz") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria jazz", 32, -1, true};
            case TrackRole::Bass:
                return {"Baixo fretless", 35};
            case TrackRole::Harmony:
                return {"Rhodes", 4};
            case TrackRole::Melody:
                return {"Sax alto", 65};
        }
    }
    if (request.ensemble == "orchestral") {
        switch (role) {
            case TrackRole::Drums:
                return {"Percussão orquestral", 48, -1, true};
            case TrackRole::Bass:
                return {"Contrabaixo", 43};
            case TrackRole::Harmony:
                return {"Cordas", 48};
            case TrackRole::Melody:
                return {"Oboé", 68};
        }
    }
    if (request.ensemble == "pop") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria room", 8, -1, true};
            case TrackRole::Bass:
                return {"Baixo dedilhado", 33};
            case TrackRole::Harmony:
                return {"Piano Yamaha", 0};
            case TrackRole::Melody:
                return {"Guitarra limpa", 27};
        }
    }
    if (request.ensemble == "rock") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria power", 16, -1, true};
            case TrackRole::Bass:
                return {"Baixo com palheta", 34};
            case TrackRole::Harmony:
                return {"Guitarra com overdrive", 29};
            case TrackRole::Melody:
                return {"Guitarra com distorção", 30};
        }
    }
    if (request.ensemble == "blues") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria com vassourinhas", 40, -1, true};
            case TrackRole::Bass:
                return {"Baixo dedilhado", 33};
            case TrackRole::Harmony:
                return {"Piano elétrico", 4};
            case TrackRole::Melody:
                return {"Gaita", 22};
        }
    }
    if (request.ensemble == "chamber") {
        switch (role) {
            case TrackRole::Drums:
                return {"Percussão orquestral", 48, -1, true};
            case TrackRole::Bass:
                return {"Violoncelo", 42};
            case TrackRole::Harmony:
                return {"Cordas de câmara", 48};
            case TrackRole::Melody:
                return {"Clarinete", 71};
        }
    }
    if (request.ensemble == "folk") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria acústica", 0, -1, true};
            case TrackRole::Bass:
                return {"Contrabaixo acústico", 32};
            case TrackRole::Harmony:
                return {"Violão de aço", 25};
            case TrackRole::Melody:
                return {"Rabeca", 110};
        }
    }
    if (request.ensemble == "brazilian") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria acústica", 0, -1, true};
            case TrackRole::Bass:
                return {"Contrabaixo acústico", 32};
            case TrackRole::Harmony:
                return {"Violão de nylon", 24};
            case TrackRole::Melody:
                return {"Acordeão", 21};
        }
    }
    if (request.ensemble == "electronic") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria eletrônica", 24, -1, true};
            case TrackRole::Bass:
                return {"Baixo sintetizado", 38};
            case TrackRole::Harmony:
                return {"Pad quente", 89};
            case TrackRole::Melody:
                return {"Lead serrilhado", 81};
        }
    }
    switch (role) {
        case TrackRole::Drums:
            return {"Bateria", 0};
        case TrackRole::Bass:
            return {"Baixo", 33};
        case TrackRole::Harmony:
            return {"Harmonia", request.style == "ambient" ? 89 : 4};
        case TrackRole::Melody:
            return {"Melodia", 81};
    }
    return {"Instrumento", 0};
}

Track generate_drums(const GenerationRequest& request, int bars, std::mt19937_64& random) {
    Track track{"Bateria", TrackRole::Drums, 9, 0, {}};
    const auto instrument = instrument_choice(request, TrackRole::Drums);
    track.name = instrument.name;
    track.midi_program = instrument.program;
    track.midi_bank = instrument.bank;
    track.midi_program_change = instrument.program_change;
    std::uniform_real_distribution<double> chance(0.0, 1.0);
    const int eighth = kTicksPerQuarter / 2;
    for (int bar = 0; bar < bars; ++bar) {
        const auto base = static_cast<std::int64_t>(bar * 4 * kTicksPerQuarter);
        if (bar == 0 || bar % 4 == 0) {
            track.notes.push_back({49, 94, base, eighth});
        }
        for (int step = 0; step < 8; ++step) {
            const auto tick = base + step * eighth;
            const int hat_velocity = 48 + static_cast<int>(request.intensity * 32.0) + (step % 2 == 0 ? 6 : 0);
            track.notes.push_back({42, std::min(110, hat_velocity), tick, eighth / 2});
            if (step == 0 || step == 4 || (chance(random) < request.complexity * 0.22 && step % 2 == 1)) {
                track.notes.push_back({36, 88 + static_cast<int>(request.intensity * 24.0), tick, eighth / 2});
            }
            if (step == 2 || step == 6) {
                track.notes.push_back({38, 92, tick, eighth / 2});
            }
        }
        if ((bar + 1) % 4 == 0 && request.complexity > 0.35) {
            for (int fill = 0; fill < 4; ++fill) {
                track.notes.push_back({38, 70 + fill * 7, base + 3 * kTicksPerQuarter + fill * (eighth / 2),
                                       eighth / 3});
            }
        }
    }
    return track;
}

std::vector<int> progression(const GenerationRequest& request) {
    if (request.scale == "major") {
        return request.style == "upbeat" ? std::vector<int>{0, 4, 5, 3} : std::vector<int>{0, 3, 4, 0};
    }
    return request.style == "ambient" ? std::vector<int>{0, 5, 2, 6} : std::vector<int>{0, 3, 4, 0};
}

Track generate_bass(const GenerationRequest& request, int bars, int root) {
    Track track{"Baixo", TrackRole::Bass, 1, 33, {}};
    const auto instrument = instrument_choice(request, TrackRole::Bass);
    track.name = instrument.name;
    track.midi_program = instrument.program;
    track.midi_bank = instrument.bank;
    const auto chords = progression(request);
    const int notes_per_bar = request.intensity > 0.65 ? 4 : (request.complexity > 0.5 ? 2 : 1);
    const int note_ticks = 4 * kTicksPerQuarter / notes_per_bar;
    for (int bar = 0; bar < bars; ++bar) {
        const int degree = chords[static_cast<std::size_t>(bar) % chords.size()];
        const int pitch = diatonic_pitch(root, request.scale, degree, 3);
        for (int note = 0; note < notes_per_bar; ++note) {
            track.notes.push_back({pitch, 66 + static_cast<int>(request.intensity * 28.0),
                                   static_cast<std::int64_t>((bar * 4 * kTicksPerQuarter) + note * note_ticks),
                                   note_ticks - 30});
        }
    }
    return track;
}

Track generate_harmony(const GenerationRequest& request, int bars, int root) {
    Track track{"Harmonia", TrackRole::Harmony, 2, request.style == "ambient" ? 89 : 4, {}};
    const auto instrument = instrument_choice(request, TrackRole::Harmony);
    track.name = instrument.name;
    track.midi_program = instrument.program;
    track.midi_bank = instrument.bank;
    const auto chords = progression(request);
    for (int bar = 0; bar < bars; ++bar) {
        const int degree = chords[static_cast<std::size_t>(bar) % chords.size()];
        const auto tick = static_cast<std::int64_t>(bar * 4 * kTicksPerQuarter);
        for (int offset : {0, 2, 4}) {
            track.notes.push_back({diatonic_pitch(root, request.scale, degree + offset, 4),
                                   48 + static_cast<int>(request.intensity * 24.0), tick,
                                   4 * kTicksPerQuarter - 40});
        }
    }
    return track;
}

Track generate_melody(const GenerationRequest& request, int bars, int root, std::mt19937_64& random) {
    Track track{"Melodia", TrackRole::Melody, 3, 81, {}};
    const auto instrument = instrument_choice(request, TrackRole::Melody);
    track.name = instrument.name;
    track.midi_program = instrument.program;
    track.midi_bank = instrument.bank;
    std::uniform_int_distribution<int> degree(0, 6);
    std::uniform_real_distribution<double> chance(0.0, 1.0);
    const int eighth = kTicksPerQuarter / 2;
    int previous_degree = 3;
    for (int step = 0; step < bars * 8; ++step) {
        if (chance(random) > 0.34 + request.complexity * 0.52) {
            continue;
        }
        const int candidate = degree(random);
        previous_degree += std::clamp(candidate - previous_degree, -2, 2);
        previous_degree = std::clamp(previous_degree, 0, 6);
        track.notes.push_back({diatonic_pitch(root, request.scale, previous_degree, 5),
                               58 + static_cast<int>(request.intensity * 32.0),
                               static_cast<std::int64_t>(step * eighth), eighth - 35});
    }
    return track;
}

std::string escape_json(const std::string& value) {
    std::string result;
    for (const char character : value) {
        if (character == '"' || character == '\\') {
            result.push_back('\\');
        }
        result.push_back(character);
    }
    return result;
}

double track_volume(const GenerationRequest& request, TrackRole role) {
    switch (role) {
        case TrackRole::Drums:
            return request.volumes.drums;
        case TrackRole::Bass:
            return request.volumes.bass;
        case TrackRole::Harmony:
            return request.volumes.harmony;
        case TrackRole::Melody:
            return request.volumes.melody;
    }
    return 1.0;
}

} // namespace

std::vector<Preset> presets() {
    GenerationRequest minimal;
    minimal.bpm = 82;
    minimal.style = "minimal";
    minimal.intensity = 0.30;
    minimal.complexity = 0.20;
    minimal.scale = "minor";
    minimal.layers.melody = false;

    GenerationRequest ambient = minimal;
    ambient.bpm = 76;
    ambient.style = "ambient";
    ambient.intensity = 0.35;
    ambient.complexity = 0.40;
    ambient.layers.drums = false;

    GenerationRequest upbeat = minimal;
    upbeat.bpm = 118;
    upbeat.style = "upbeat";
    upbeat.intensity = 0.78;
    upbeat.complexity = 0.67;
    upbeat.scale = "major";
    upbeat.layers.melody = true;

    return {
        {"minimal", "Minimal", "Pulso contido, baixo espaçado e harmonia limpa.", minimal},
        {"ambient", "Ambient", "Camadas longas e movimento suave, sem percussão por padrão.", ambient},
        {"upbeat", "Upbeat", "Ritmo ativo, progressão clara e melodia opcional.", upbeat},
    };
}

std::optional<std::string> validate(const GenerationRequest& request) {
    if (request.bpm < 40 || request.bpm > 220) {
        return "O BPM deve estar entre 40 e 220.";
    }
    if (request.duration_seconds < 5 || request.duration_seconds > 300) {
        return "A duracao deve estar entre 5 e 300 segundos.";
    }
    if (request.intensity < 0.0 || request.intensity > 1.0 || request.complexity < 0.0 ||
        request.complexity > 1.0) {
        return "Intensidade e complexidade devem estar entre 0 e 1.";
    }
    if (key_pitch_class(request.key) < 0) {
        return "A tonalidade informada nao e reconhecida.";
    }
    if (request.scale != "major" && request.scale != "minor") {
        return "A escala deve ser major ou minor.";
    }
    if (request.renderer != "classic" && request.renderer != "soundfont") {
        return "O renderizador deve ser classic ou soundfont.";
    }
    const std::array ensembles{
        "studio",
        "acoustic",
        "jazz",
        "orchestral",
        "pop",
        "rock",
        "blues",
        "chamber",
        "folk",
        "brazilian",
        "electronic",
    };
    if (std::ranges::find(ensembles, request.ensemble) == ensembles.end()) {
        return "O conjunto instrumental informado nao e reconhecido.";
    }
    const std::array volumes{
        request.volumes.drums,
        request.volumes.bass,
        request.volumes.harmony,
        request.volumes.melody,
    };
    if (std::ranges::any_of(volumes, [](double volume) { return volume < 0.0 || volume > 1.0; })) {
        return "O volume de cada faixa deve estar entre 0 e 1.";
    }
    if (!request.layers.drums && !request.layers.bass && !request.layers.harmony && !request.layers.melody) {
        return "Ative ao menos uma camada musical.";
    }
    return std::nullopt;
}

Song generate_song(const GenerationRequest& request) {
    if (const auto error = validate(request)) {
        throw std::invalid_argument(*error);
    }
    const double requested_beats = static_cast<double>(request.duration_seconds * request.bpm) / 60.0;
    const int bars = std::max(1, static_cast<int>(std::ceil(requested_beats / 4.0)));
    const int root = key_pitch_class(request.key);
    std::mt19937_64 random(request.seed);

    Song song{request.bpm, kTicksPerQuarter, 4, bars, request.seed, {}};
    if (request.layers.drums) {
        song.tracks.push_back(generate_drums(request, bars, random));
    }
    if (request.layers.bass) {
        song.tracks.push_back(generate_bass(request, bars, root));
    }
    if (request.layers.harmony) {
        song.tracks.push_back(generate_harmony(request, bars, root));
    }
    if (request.layers.melody) {
        song.tracks.push_back(generate_melody(request, bars, root, random));
    }
    for (auto& track : song.tracks) {
        const auto volume = track_volume(request, track.role);
        for (auto& note : track.notes) {
            note.velocity = std::clamp(static_cast<int>(std::lround(note.velocity * volume)), 0, 127);
        }
    }
    return song;
}

std::string role_name(TrackRole role) {
    switch (role) {
        case TrackRole::Drums:
            return "drums";
        case TrackRole::Bass:
            return "bass";
        case TrackRole::Harmony:
            return "harmony";
        case TrackRole::Melody:
            return "melody";
    }
    return "unknown";
}

std::string song_to_json(const Song& song) {
    std::ostringstream out;
    out << "{\"bpm\":" << song.bpm << ",\"ticks_per_quarter\":" << song.ticks_per_quarter
        << ",\"beats_per_bar\":" << song.beats_per_bar << ",\"bars\":" << song.bars << ",\"seed\":"
        << song.seed << ",\"tracks\":[";
    for (std::size_t track_index = 0; track_index < song.tracks.size(); ++track_index) {
        if (track_index != 0) {
            out << ',';
        }
        const auto& track = song.tracks[track_index];
        out << "{\"name\":\"" << escape_json(track.name) << "\",\"role\":\"" << role_name(track.role)
            << "\",\"channel\":" << track.midi_channel << ",\"program\":" << track.midi_program
            << ",\"bank\":" << track.midi_bank << ",\"notes\":[";
        for (std::size_t note_index = 0; note_index < track.notes.size(); ++note_index) {
            if (note_index != 0) {
                out << ',';
            }
            const auto& note = track.notes[note_index];
            out << "{\"pitch\":" << note.pitch << ",\"velocity\":" << note.velocity << ",\"start_tick\":"
                << note.start_tick << ",\"duration_ticks\":" << note.duration_ticks << '}';
        }
        out << "]}";
    }
    out << "]}";
    return out.str();
}

std::string presets_to_json() {
    std::ostringstream out;
    out << '[';
    const auto values = presets();
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (index != 0) {
            out << ',';
        }
        const auto& preset = values[index];
        out << "{\"id\":\"" << preset.id << "\",\"name\":\"" << preset.name << "\",\"description\":\""
            << escape_json(preset.description) << "\",\"bpm\":" << preset.request.bpm << ",\"intensity\":"
            << preset.request.intensity << ",\"complexity\":" << preset.request.complexity << ",\"scale\":\""
            << preset.request.scale << "\",\"layers\":{\"drums\":"
            << (preset.request.layers.drums ? "true" : "false") << ",\"bass\":"
            << (preset.request.layers.bass ? "true" : "false") << ",\"harmony\":"
            << (preset.request.layers.harmony ? "true" : "false") << ",\"melody\":"
            << (preset.request.layers.melody ? "true" : "false") << "},\"volumes\":{\"drums\":"
            << preset.request.volumes.drums << ",\"bass\":" << preset.request.volumes.bass
            << ",\"harmony\":" << preset.request.volumes.harmony << ",\"melody\":"
            << preset.request.volumes.melody << "}}";
    }
    out << ']';
    return out.str();
}

GenerationRequest request_from_json(const std::string& json) {
    GenerationRequest request;
    const auto style = string_value(json, "style", request.style);
    const auto preset_values = presets();
    const auto found = std::find_if(preset_values.begin(), preset_values.end(), [&](const auto& item) {
        return item.id == style;
    });
    if (found != preset_values.end()) {
        request = found->request;
    }
    request.style = style;
    request.bpm = static_cast<int>(number_value(json, "bpm", request.bpm));
    request.duration_seconds = static_cast<int>(number_value(json, "duration_seconds", request.duration_seconds));
    request.intensity = number_value(json, "intensity", request.intensity);
    request.complexity = number_value(json, "complexity", request.complexity);
    request.key = string_value(json, "key", request.key);
    request.scale = string_value(json, "scale", request.scale);
    request.seed = unsigned_value(json, "seed", request.seed);
    request.renderer = string_value(json, "renderer", request.renderer);
    request.ensemble = string_value(json, "ensemble", request.ensemble);
    request.layers.drums = bool_value(json, "drums", request.layers.drums);
    request.layers.bass = bool_value(json, "bass", request.layers.bass);
    request.layers.harmony = bool_value(json, "harmony", request.layers.harmony);
    request.layers.melody = bool_value(json, "melody", request.layers.melody);
    request.volumes.drums = number_value(json, "drums_volume", request.volumes.drums);
    request.volumes.bass = number_value(json, "bass_volume", request.volumes.bass);
    request.volumes.harmony = number_value(json, "harmony_volume", request.volumes.harmony);
    request.volumes.melody = number_value(json, "melody_volume", request.volumes.melody);
    return request;
}

} // namespace sister_audio

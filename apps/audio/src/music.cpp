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
constexpr std::array<const char*, 11> kEnsembleIds{
    "studio", "acoustic", "jazz", "orchestral", "pop", "rock",
    "blues", "chamber", "folk", "brazilian", "electronic",
};
constexpr std::array<TrackRole, 6> kTrackRoles{
    TrackRole::Drums,
    TrackRole::Percussion,
    TrackRole::Bass,
    TrackRole::Harmony,
    TrackRole::Melody,
    TrackRole::Texture,
};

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
            case TrackRole::Percussion:
                return {"Bloco de madeira", 115};
            case TrackRole::Bass:
                return {"Contrabaixo acústico", 32};
            case TrackRole::Harmony:
                return {"Violão de nylon", 24};
            case TrackRole::Melody:
                return {"Flauta", 73};
            case TrackRole::Texture:
                return {"Acordeão suave", 21};
        }
    }
    if (request.ensemble == "jazz") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria jazz", 32, -1, true};
            case TrackRole::Percussion:
                return {"Vibrafone", 11};
            case TrackRole::Bass:
                return {"Baixo fretless", 35};
            case TrackRole::Harmony:
                return {"Rhodes", 4};
            case TrackRole::Melody:
                return {"Sax alto", 65};
            case TrackRole::Texture:
                return {"Trompete com surdina", 59};
        }
    }
    if (request.ensemble == "orchestral") {
        switch (role) {
            case TrackRole::Drums:
                return {"Percussão orquestral", 48, -1, true};
            case TrackRole::Percussion:
                return {"Tímpanos", 47};
            case TrackRole::Bass:
                return {"Contrabaixo", 43};
            case TrackRole::Harmony:
                return {"Cordas", 48};
            case TrackRole::Melody:
                return {"Oboé", 68};
            case TrackRole::Texture:
                return {"Trompa", 60};
        }
    }
    if (request.ensemble == "pop") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria room", 8, -1, true};
            case TrackRole::Percussion:
                return {"Marimba", 12};
            case TrackRole::Bass:
                return {"Baixo dedilhado", 33};
            case TrackRole::Harmony:
                return {"Piano Yamaha", 0};
            case TrackRole::Melody:
                return {"Guitarra limpa", 27};
            case TrackRole::Texture:
                return {"Pad quente", 89};
        }
    }
    if (request.ensemble == "rock") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria power", 16, -1, true};
            case TrackRole::Percussion:
                return {"Agogô", 113};
            case TrackRole::Bass:
                return {"Baixo com palheta", 34};
            case TrackRole::Harmony:
                return {"Guitarra com overdrive", 29};
            case TrackRole::Melody:
                return {"Guitarra com distorção", 30};
            case TrackRole::Texture:
                return {"Órgão Hammond", 17};
        }
    }
    if (request.ensemble == "blues") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria com vassourinhas", 40, -1, true};
            case TrackRole::Percussion:
                return {"Vibrafone", 11};
            case TrackRole::Bass:
                return {"Baixo dedilhado", 33};
            case TrackRole::Harmony:
                return {"Piano elétrico", 4};
            case TrackRole::Melody:
                return {"Gaita", 22};
            case TrackRole::Texture:
                return {"Guitarra limpa", 27};
        }
    }
    if (request.ensemble == "chamber") {
        switch (role) {
            case TrackRole::Drums:
                return {"Percussão orquestral", 48, -1, true};
            case TrackRole::Percussion:
                return {"Tímpanos", 47};
            case TrackRole::Bass:
                return {"Violoncelo", 42};
            case TrackRole::Harmony:
                return {"Cordas de câmara", 48};
            case TrackRole::Melody:
                return {"Clarinete", 71};
            case TrackRole::Texture:
                return {"Trompa", 60};
        }
    }
    if (request.ensemble == "folk") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria acústica", 0, -1, true};
            case TrackRole::Percussion:
                return {"Bloco de madeira", 115};
            case TrackRole::Bass:
                return {"Contrabaixo acústico", 32};
            case TrackRole::Harmony:
                return {"Violão de aço", 25};
            case TrackRole::Melody:
                return {"Rabeca", 110};
            case TrackRole::Texture:
                return {"Acordeão", 21};
        }
    }
    if (request.ensemble == "brazilian") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria acústica", 0, -1, true};
            case TrackRole::Percussion:
                return {"Agogô", 113};
            case TrackRole::Bass:
                return {"Contrabaixo acústico", 32};
            case TrackRole::Harmony:
                return {"Violão de nylon", 24};
            case TrackRole::Melody:
                return {"Acordeão", 21};
            case TrackRole::Texture:
                return {"Flauta", 73};
        }
    }
    if (request.ensemble == "electronic") {
        switch (role) {
            case TrackRole::Drums:
                return {"Bateria eletrônica", 24, -1, true};
            case TrackRole::Percussion:
                return {"Bateria sintetizada", 118};
            case TrackRole::Bass:
                return {"Baixo sintetizado", 38};
            case TrackRole::Harmony:
                return {"Pad quente", 89};
            case TrackRole::Melody:
                return {"Lead serrilhado", 81};
            case TrackRole::Texture:
                return {"Pad new age", 88};
        }
    }
    switch (role) {
        case TrackRole::Drums:
            return {"Bateria", 0};
        case TrackRole::Percussion:
            return {"Percussão sintetizada", 118};
        case TrackRole::Bass:
            return {"Baixo", 33};
        case TrackRole::Harmony:
            return {"Harmonia", request.style == "ambient" ? 89 : 4};
        case TrackRole::Melody:
            return {"Melodia", 81};
        case TrackRole::Texture:
            return {"Textura ambiente", 89};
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
    if (request.progression == "four_chords") {
        return request.scale == "major" ? std::vector<int>{0, 4, 5, 3} : std::vector<int>{0, 5, 2, 6};
    }
    if (request.progression == "cinematic") {
        return request.scale == "major" ? std::vector<int>{0, 5, 3, 4} : std::vector<int>{0, 5, 3, 6};
    }
    if (request.progression == "jazz") {
        return {1, 4, 0, 5};
    }
    if (request.progression == "pedal") {
        return {0, 3, 0, 4};
    }
    if (request.scale == "major") {
        return request.style == "upbeat" ? std::vector<int>{0, 4, 5, 3} : std::vector<int>{0, 3, 4, 0};
    }
    return request.style == "ambient" ? std::vector<int>{0, 5, 2, 6} : std::vector<int>{0, 3, 4, 0};
}

int register_shift(const GenerationRequest& request) {
    if (request.register_range == "low") {
        return -1;
    }
    if (request.register_range == "high") {
        return 1;
    }
    return 0;
}

std::vector<int> harmony_offsets(const GenerationRequest& request) {
    std::vector<int> offsets;
    if (request.voicing == "open") {
        offsets = {0, 4, 9};
    } else if (request.voicing == "inverted") {
        offsets = {2, 4, 7};
    } else {
        offsets = {0, 2, 4};
    }
    if (request.harmonic_tension >= 0.34) {
        offsets.push_back(6);
    }
    if (request.harmonic_tension >= 0.72) {
        offsets.push_back(8);
    }
    return offsets;
}

Track generate_percussion(const GenerationRequest& request, int bars, int root) {
    Track track{"Percussão auxiliar", TrackRole::Percussion, 4, 118, {}};
    const auto instrument = instrument_choice(request, TrackRole::Percussion);
    track.name = instrument.name;
    track.midi_program = instrument.program;
    track.midi_bank = instrument.bank;
    const auto chords = progression(request);
    const int hits_per_bar = request.complexity > 0.58 ? 4 : 2;
    const int interval = 4 * kTicksPerQuarter / hits_per_bar;
    const int octave = instrument.program == 47 ? 3 : 5;
    for (int bar = 0; bar < bars; ++bar) {
        const int degree = chords[static_cast<std::size_t>(bar) % chords.size()];
        for (int hit = 0; hit < hits_per_bar; ++hit) {
            const int note_degree = degree + (hit % 2 == 0 ? 0 : 4);
            track.notes.push_back({
                diatonic_pitch(root, request.scale, note_degree, octave),
                42 + static_cast<int>(request.intensity * 28.0),
                static_cast<std::int64_t>(bar * 4 * kTicksPerQuarter + hit * interval),
                std::max(60, interval / 3),
            });
        }
    }
    return track;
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
        const int pitch = diatonic_pitch(root, request.scale, degree, 3 + register_shift(request));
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
    const auto offsets = harmony_offsets(request);
    for (int bar = 0; bar < bars; ++bar) {
        const int degree = chords[static_cast<std::size_t>(bar) % chords.size()];
        const auto tick = static_cast<std::int64_t>(bar * 4 * kTicksPerQuarter);
        for (const int offset : offsets) {
            track.notes.push_back({diatonic_pitch(root, request.scale, degree + offset,
                                                 4 + register_shift(request)),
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
        track.notes.push_back({diatonic_pitch(root, request.scale, previous_degree,
                                              5 + register_shift(request)),
                               58 + static_cast<int>(request.intensity * 32.0),
                               static_cast<std::int64_t>(step * eighth), eighth - 35});
    }
    return track;
}

Track generate_texture(const GenerationRequest& request, int bars, int root) {
    Track track{"Textura", TrackRole::Texture, 5, 89, {}};
    const auto instrument = instrument_choice(request, TrackRole::Texture);
    track.name = instrument.name;
    track.midi_program = instrument.program;
    track.midi_bank = instrument.bank;
    const auto chords = progression(request);
    const int note_ticks = request.style == "ambient" ? 4 * kTicksPerQuarter - 50 : 2 * kTicksPerQuarter - 45;
    const int notes_per_bar = request.style == "ambient" ? 1 : 2;
    for (int bar = 0; bar < bars; ++bar) {
        const int degree = chords[static_cast<std::size_t>(bar) % chords.size()];
        for (int note = 0; note < notes_per_bar; ++note) {
            const int counter_degree =
                degree + (note % 2 == 0 ? (request.harmonic_tension >= 0.6 ? 6 : 4) : 2);
            track.notes.push_back({
                diatonic_pitch(root, request.scale, counter_degree, 4 + register_shift(request)),
                38 + static_cast<int>(request.intensity * 24.0),
                static_cast<std::int64_t>(bar * 4 * kTicksPerQuarter + note * 2 * kTicksPerQuarter),
                note_ticks,
            });
        }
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
        case TrackRole::Percussion:
            return request.volumes.percussion;
        case TrackRole::Bass:
            return request.volumes.bass;
        case TrackRole::Harmony:
            return request.volumes.harmony;
        case TrackRole::Melody:
            return request.volumes.melody;
        case TrackRole::Texture:
            return request.volumes.texture;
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
    minimal.progression = "pedal";
    minimal.register_range = "middle";
    minimal.voicing = "close";
    minimal.harmonic_tension = 0.10;
    minimal.layers.melody = false;
    minimal.layers.percussion = false;
    minimal.layers.texture = false;

    GenerationRequest ambient = minimal;
    ambient.bpm = 76;
    ambient.style = "ambient";
    ambient.intensity = 0.35;
    ambient.complexity = 0.40;
    ambient.progression = "cinematic";
    ambient.voicing = "open";
    ambient.harmonic_tension = 0.55;
    ambient.layers.drums = false;
    ambient.layers.texture = true;

    GenerationRequest upbeat = minimal;
    upbeat.bpm = 118;
    upbeat.style = "upbeat";
    upbeat.intensity = 0.78;
    upbeat.complexity = 0.67;
    upbeat.scale = "major";
    upbeat.progression = "four_chords";
    upbeat.voicing = "inverted";
    upbeat.harmonic_tension = 0.25;
    upbeat.layers.melody = true;
    upbeat.layers.percussion = true;
    upbeat.layers.texture = true;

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
    const std::array<const char*, 5> progressions{"auto", "four_chords", "cinematic", "jazz", "pedal"};
    if (std::ranges::find(progressions, request.progression) == progressions.end()) {
        return "A progressao harmonica informada nao e reconhecida.";
    }
    const std::array<const char*, 3> registers{"low", "middle", "high"};
    if (std::ranges::find(registers, request.register_range) == registers.end()) {
        return "O registro instrumental informado nao e reconhecido.";
    }
    const std::array<const char*, 3> voicings{"close", "open", "inverted"};
    if (std::ranges::find(voicings, request.voicing) == voicings.end()) {
        return "O voicing informado nao e reconhecido.";
    }
    if (request.harmonic_tension < 0.0 || request.harmonic_tension > 1.0) {
        return "A tensao harmonica deve estar entre 0 e 1.";
    }
    if (request.renderer != "classic" && request.renderer != "soundfont") {
        return "O renderizador deve ser classic ou soundfont.";
    }
    if (std::ranges::find(kEnsembleIds, request.ensemble) == kEnsembleIds.end()) {
        return "O conjunto instrumental informado nao e reconhecido.";
    }
    const std::array volumes{
        request.volumes.drums,
        request.volumes.percussion,
        request.volumes.bass,
        request.volumes.harmony,
        request.volumes.melody,
        request.volumes.texture,
    };
    if (std::ranges::any_of(volumes, [](double volume) { return volume < 0.0 || volume > 1.0; })) {
        return "O volume de cada faixa deve estar entre 0 e 1.";
    }
    if (!request.layers.drums && !request.layers.percussion && !request.layers.bass &&
        !request.layers.harmony && !request.layers.melody && !request.layers.texture) {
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
    if (request.layers.percussion) {
        song.tracks.push_back(generate_percussion(request, bars, root));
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
    if (request.layers.texture) {
        song.tracks.push_back(generate_texture(request, bars, root));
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
        case TrackRole::Percussion:
            return "percussion";
        case TrackRole::Bass:
            return "bass";
        case TrackRole::Harmony:
            return "harmony";
        case TrackRole::Melody:
            return "melody";
        case TrackRole::Texture:
            return "texture";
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
            << preset.request.scale << "\",\"progression\":\"" << preset.request.progression
            << "\",\"register\":\"" << preset.request.register_range << "\",\"voicing\":\""
            << preset.request.voicing << "\",\"harmonic_tension\":" << preset.request.harmonic_tension
            << ",\"layers\":{\"drums\":"
            << (preset.request.layers.drums ? "true" : "false") << ",\"percussion\":"
            << (preset.request.layers.percussion ? "true" : "false") << ",\"bass\":"
            << (preset.request.layers.bass ? "true" : "false") << ",\"harmony\":"
            << (preset.request.layers.harmony ? "true" : "false") << ",\"melody\":"
            << (preset.request.layers.melody ? "true" : "false") << ",\"texture\":"
            << (preset.request.layers.texture ? "true" : "false") << "},\"volumes\":{\"drums\":"
            << preset.request.volumes.drums << ",\"percussion\":" << preset.request.volumes.percussion
            << ",\"bass\":" << preset.request.volumes.bass
            << ",\"harmony\":" << preset.request.volumes.harmony << ",\"melody\":"
            << preset.request.volumes.melody << ",\"texture\":" << preset.request.volumes.texture << "}}";
    }
    out << ']';
    return out.str();
}

std::string ensembles_to_json() {
    std::ostringstream out;
    out << '[';
    for (std::size_t ensemble_index = 0; ensemble_index < kEnsembleIds.size(); ++ensemble_index) {
        if (ensemble_index != 0) {
            out << ',';
        }
        GenerationRequest request;
        request.ensemble = kEnsembleIds[ensemble_index];
        out << "{\"id\":\"" << request.ensemble << "\",\"instruments\":{";
        for (std::size_t role_index = 0; role_index < kTrackRoles.size(); ++role_index) {
            if (role_index != 0) {
                out << ',';
            }
            const auto role = kTrackRoles[role_index];
            const auto instrument = instrument_choice(request, role);
            out << '"' << role_name(role) << "\":{\"name\":\"" << escape_json(instrument.name)
                << "\",\"program\":" << instrument.program << '}';
        }
        out << "}}";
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
    request.progression = string_value(json, "progression", request.progression);
    request.register_range = string_value(json, "register", request.register_range);
    request.voicing = string_value(json, "voicing", request.voicing);
    request.harmonic_tension = number_value(json, "harmonic_tension", request.harmonic_tension);
    request.seed = unsigned_value(json, "seed", request.seed);
    request.renderer = string_value(json, "renderer", request.renderer);
    request.ensemble = string_value(json, "ensemble", request.ensemble);
    request.layers.drums = bool_value(json, "drums", request.layers.drums);
    request.layers.percussion = bool_value(json, "percussion", request.layers.percussion);
    request.layers.bass = bool_value(json, "bass", request.layers.bass);
    request.layers.harmony = bool_value(json, "harmony", request.layers.harmony);
    request.layers.melody = bool_value(json, "melody", request.layers.melody);
    request.layers.texture = bool_value(json, "texture", request.layers.texture);
    request.volumes.drums = number_value(json, "drums_volume", request.volumes.drums);
    request.volumes.percussion = number_value(json, "percussion_volume", request.volumes.percussion);
    request.volumes.bass = number_value(json, "bass_volume", request.volumes.bass);
    request.volumes.harmony = number_value(json, "harmony_volume", request.volumes.harmony);
    request.volumes.melody = number_value(json, "melody_volume", request.volumes.melody);
    request.volumes.texture = number_value(json, "texture_volume", request.volumes.texture);
    return request;
}

} // namespace sister_audio

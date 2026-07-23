#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sister_audio {

enum class TrackRole { Drums, Percussion, Bass, Harmony, Melody, Texture };

struct NoteEvent {
    int pitch{};
    int velocity{};
    std::int64_t start_tick{};
    std::int64_t duration_ticks{};

    bool operator==(const NoteEvent&) const = default;
};

struct Track {
    std::string name;
    TrackRole role{};
    int midi_channel{};
    int midi_program{};
    std::vector<NoteEvent> notes;
    int midi_bank{-1};
    bool midi_program_change{false};

    bool operator==(const Track&) const = default;
};

struct Song {
    int bpm{90};
    int ticks_per_quarter{480};
    int beats_per_bar{4};
    int bars{4};
    std::uint64_t seed{};
    std::vector<Track> tracks;

    bool operator==(const Song&) const = default;
};

struct Layers {
    bool drums{true};
    bool percussion{false};
    bool bass{true};
    bool harmony{true};
    bool melody{false};
    bool texture{true};
};

struct TrackVolumes {
    double drums{1.0};
    double percussion{0.72};
    double bass{1.0};
    double harmony{1.0};
    double melody{1.0};
    double texture{0.68};
};

struct GenerationRequest {
    int bpm{90};
    int duration_seconds{30};
    std::string style{"ambient"};
    double intensity{0.35};
    double complexity{0.40};
    std::string key{"C"};
    std::string scale{"minor"};
    std::string progression{"auto"};
    std::string register_range{"middle"};
    std::string voicing{"close"};
    double harmonic_tension{0.25};
    std::uint64_t seed{12345};
    std::string renderer{"classic"};
    std::string ensemble{"studio"};
    Layers layers{};
    TrackVolumes volumes{};
};

struct Preset {
    std::string id;
    std::string name;
    std::string description;
    GenerationRequest request;
};

std::vector<Preset> presets();
std::optional<std::string> validate(const GenerationRequest& request);
Song generate_song(const GenerationRequest& request);
std::string song_to_json(const Song& song);
std::string presets_to_json();
std::string ensembles_to_json();
std::string role_name(TrackRole role);
GenerationRequest request_from_json(const std::string& json);

} // namespace sister_audio

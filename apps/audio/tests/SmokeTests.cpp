#include "sister_audio/audio.hpp"
#include "sister_audio/midi.hpp"
#include "sister_audio/music.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

bool is_minor_scale_note(int pitch, int root) {
    const int interval = ((pitch - root) % 12 + 12) % 12;
    return interval == 0 || interval == 2 || interval == 3 || interval == 5 || interval == 7 || interval == 8 ||
           interval == 10;
}

} // namespace

int main() {
    sister_audio::GenerationRequest request;
    request.bpm = 80;
    request.duration_seconds = 30;
    request.style = "ambient";
    request.intensity = 0.35;
    request.complexity = 0.40;
    request.key = "C";
    request.scale = "minor";
    request.seed = 12345;
    request.layers = {true, true, true, true, true, true};

    require(!sister_audio::validate(request).has_value(), "valid request should pass");
    const auto first = sister_audio::generate_song(request);
    const auto second = sister_audio::generate_song(request);
    require(first == second, "same parameters and seed must produce the same song");
    require(first.tracks.size() == 6, "six enabled instrument layers must generate six MIDI tracks");

    const auto first_midi = sister_audio::export_midi(first);
    const auto second_midi = sister_audio::export_midi(second);
    require(first_midi == second_midi, "same song must produce byte-identical MIDI");
    require(first_midi.size() > 14, "MIDI must contain tracks");
    require(std::string(first_midi.begin(), first_midi.begin() + 4) == "MThd", "MIDI header must be valid");

    const auto first_audio = sister_audio::render_audio(first);
    const auto second_audio = sister_audio::render_audio(second);
    require(first_audio == second_audio, "same song must produce byte-identical PCM");
    require(first_audio.sample_rate == 44100 && first_audio.channels == 2, "audio must be 44.1 kHz stereo");
    const auto first_wav = sister_audio::export_wav(first_audio);
    const auto second_wav = sister_audio::export_wav(second_audio);
    require(first_wav == second_wav, "same song must produce byte-identical WAV");
    require(first_wav.size() > 44, "WAV must contain PCM samples");
    require(std::string(first_wav.begin(), first_wav.begin() + 4) == "RIFF", "WAV RIFF header must be valid");
    require(std::string(first_wav.begin() + 8, first_wav.begin() + 12) == "WAVE",
            "WAV format marker must be valid");

    bool found_drums = false;
    bool found_percussion = false;
    bool found_melody = false;
    bool found_texture = false;
    for (const auto& track : first.tracks) {
        if (track.role == sister_audio::TrackRole::Drums) {
            found_drums = true;
            require(track.midi_channel == 9, "drums must use General MIDI channel 10");
        }
        if (track.role == sister_audio::TrackRole::Percussion) {
            found_percussion = true;
            require(track.midi_channel == 4, "auxiliary percussion must use an independent MIDI channel");
        }
        if (track.role == sister_audio::TrackRole::Melody) {
            found_melody = true;
        }
        if (track.role == sister_audio::TrackRole::Texture) {
            found_texture = true;
            require(track.midi_channel == 5, "texture must use an independent MIDI channel");
        }
        for (const auto& note : track.notes) {
            require(note.pitch >= 0 && note.pitch <= 127, "pitch must fit MIDI");
            require(note.velocity >= 1 && note.velocity <= 127, "velocity must fit MIDI");
            require(note.start_tick >= 0 && note.duration_ticks > 0, "note timing must be positive");
            if (track.role == sister_audio::TrackRole::Melody) {
                require(is_minor_scale_note(note.pitch, 0), "melody notes must belong to C minor");
            }
        }
    }
    require(found_drums && found_percussion && found_melody && found_texture,
            "all requested layers must be generated");

    request.bpm = 20;
    require(sister_audio::validate(request).has_value(), "invalid BPM must be rejected");
    request.bpm = 80;
    request.layers = {false, false, false, false, false, false};
    require(sister_audio::validate(request).has_value(), "at least one layer is required");

    const auto preset_json = sister_audio::presets_to_json();
    require(preset_json.find("\"ambient\"") != std::string::npos, "ambient preset must be exposed");
    require(sister_audio::presets().size() >= 3, "at least three presets are required");
    const auto ensemble_json = sister_audio::ensembles_to_json();
    require(ensemble_json.find(R"("electronic")") != std::string::npos,
            "electronic ensemble metadata must be exposed");
    require(ensemble_json.find(R"("percussion":{"name":"Bateria sintetizada","program":118})") !=
                std::string::npos,
            "ensemble metadata must match the canonical MIDI instrument");
    require(ensemble_json.find(R"("texture":{"name":"Pad new age","program":88})") != std::string::npos,
            "ensemble metadata must expose the texture instrument");
    const auto parsed = sister_audio::request_from_json(R"({"seed":18446744073709551615,"style":"minimal"})");
    require(parsed.seed == 18446744073709551615ULL, "uint64 seed must be parsed without precision loss");
    auto harmonic = sister_audio::request_from_json(
        R"({"style":"minimal","progression":"jazz","register":"high","voicing":"open","harmonic_tension":0.8,"drums":false,"percussion":false,"bass":true,"harmony":true,"melody":false,"texture":false})");
    require(harmonic.progression == "jazz" && harmonic.register_range == "high" &&
                harmonic.voicing == "open" && harmonic.harmonic_tension == 0.8,
            "harmonic controls must be parsed");
    const auto high_song = sister_audio::generate_song(harmonic);
    auto middle = harmonic;
    middle.register_range = "middle";
    const auto middle_song = sister_audio::generate_song(middle);
    const auto high_bass =
        std::find_if(high_song.tracks.begin(), high_song.tracks.end(), [](const auto& track) {
            return track.role == sister_audio::TrackRole::Bass;
        });
    const auto middle_bass =
        std::find_if(middle_song.tracks.begin(), middle_song.tracks.end(), [](const auto& track) {
            return track.role == sister_audio::TrackRole::Bass;
        });
    require(high_bass != high_song.tracks.end() && middle_bass != middle_song.tracks.end() &&
                high_bass->notes.front().pitch == middle_bass->notes.front().pitch + 12,
            "high register must transpose pitched tracks by one octave");
    auto low_tension = middle;
    low_tension.voicing = "close";
    low_tension.harmonic_tension = 0.0;
    auto high_tension = low_tension;
    high_tension.harmonic_tension = 0.8;
    const auto low_tension_song = sister_audio::generate_song(low_tension);
    const auto high_tension_song = sister_audio::generate_song(high_tension);
    const auto low_harmony =
        std::find_if(low_tension_song.tracks.begin(), low_tension_song.tracks.end(), [](const auto& track) {
            return track.role == sister_audio::TrackRole::Harmony;
        });
    const auto high_harmony =
        std::find_if(high_tension_song.tracks.begin(), high_tension_song.tracks.end(), [](const auto& track) {
            return track.role == sister_audio::TrackRole::Harmony;
        });
    require(low_harmony != low_tension_song.tracks.end() && high_harmony != high_tension_song.tracks.end() &&
                high_harmony->notes.size() > low_harmony->notes.size(),
            "harmonic tension must add chord extensions");
    auto pedal = middle;
    pedal.progression = "pedal";
    require(sister_audio::export_midi(sister_audio::generate_song(pedal)) !=
                sister_audio::export_midi(middle_song),
            "different chord progressions must produce distinct MIDI");
    auto invalid_harmony = harmonic;
    invalid_harmony.progression = "unknown";
    require(sister_audio::validate(invalid_harmony).has_value(), "unknown progression must be rejected");
    invalid_harmony = harmonic;
    invalid_harmony.register_range = "unknown";
    require(sister_audio::validate(invalid_harmony).has_value(), "unknown register must be rejected");
    invalid_harmony = harmonic;
    invalid_harmony.voicing = "unknown";
    require(sister_audio::validate(invalid_harmony).has_value(), "unknown voicing must be rejected");
    invalid_harmony = harmonic;
    invalid_harmony.harmonic_tension = 1.1;
    require(sister_audio::validate(invalid_harmony).has_value(), "harmonic tension above one must be rejected");
    const auto soundfont_request =
        sister_audio::request_from_json(R"({"style":"minimal","renderer":"soundfont"})");
    require(soundfont_request.renderer == "soundfont", "soundfont renderer must be parsed");
    auto invalid_renderer = soundfont_request;
    invalid_renderer.renderer = "unknown";
    require(sister_audio::validate(invalid_renderer).has_value(), "unknown renderer must be rejected");
    auto quieter = sister_audio::request_from_json(
        R"({"style":"upbeat","drums_volume":0.5,"percussion_volume":0.6,"bass_volume":0,"harmony_volume":0.75,"melody_volume":1,"texture_volume":0.4})");
    const auto quieter_song = sister_audio::generate_song(quieter);
    const auto bass = std::find_if(quieter_song.tracks.begin(), quieter_song.tracks.end(), [](const auto& track) {
        return track.role == sister_audio::TrackRole::Bass;
    });
    require(bass != quieter_song.tracks.end(), "volume test must include bass");
    require(std::ranges::all_of(bass->notes, [](const auto& note) { return note.velocity == 0; }),
            "zero volume must mute the MIDI track");
    quieter.volumes.drums = 1.1;
    require(sister_audio::validate(quieter).has_value(), "track volume above one must be rejected");
    quieter.volumes.drums = 1.0;
    quieter.volumes.texture = -0.1;
    require(sister_audio::validate(quieter).has_value(), "texture volume below zero must be rejected");
    quieter.volumes.texture = 0.4;
    auto jazz = sister_audio::request_from_json(R"({"style":"upbeat","ensemble":"jazz"})");
    const auto jazz_song = sister_audio::generate_song(jazz);
    const auto jazz_drums = std::find_if(jazz_song.tracks.begin(), jazz_song.tracks.end(), [](const auto& track) {
        return track.role == sister_audio::TrackRole::Drums;
    });
    const auto jazz_melody = std::find_if(jazz_song.tracks.begin(), jazz_song.tracks.end(), [](const auto& track) {
        return track.role == sister_audio::TrackRole::Melody;
    });
    require(jazz_drums != jazz_song.tracks.end() && jazz_drums->midi_program_change &&
                jazz_drums->midi_program == 32,
            "jazz ensemble must select the Jazz drum kit");
    require(jazz_melody != jazz_song.tracks.end() && jazz_melody->midi_program == 65,
            "jazz ensemble must select alto sax");
    require(sister_audio::export_midi(jazz_song) != sister_audio::export_midi(sister_audio::generate_song(quieter)),
            "instrument ensembles must produce distinct MIDI");
    const std::array<const char*, 6> additional_ensembles{
        "rock",
        "blues",
        "chamber",
        "folk",
        "brazilian",
        "electronic",
    };
    for (const auto* ensemble : additional_ensembles) {
        auto request = sister_audio::request_from_json(
            std::string{"{\"style\":\"upbeat\",\"ensemble\":\""} + ensemble + "\"}");
        require(!sister_audio::validate(request).has_value(),
                std::string{"ensemble must be accepted: "} + ensemble);
        require(sister_audio::export_midi(sister_audio::generate_song(request)) !=
                    sister_audio::export_midi(jazz_song),
                std::string{"ensemble must produce distinct MIDI from jazz: "} + ensemble);
    }
    auto chamber = sister_audio::request_from_json(R"({"ensemble":"chamber","melody":true})");
    const auto chamber_song = sister_audio::generate_song(chamber);
    const auto chamber_melody =
        std::find_if(chamber_song.tracks.begin(), chamber_song.tracks.end(), [](const auto& track) {
            return track.role == sister_audio::TrackRole::Melody;
        });
    require(chamber_melody != chamber_song.tracks.end() && chamber_melody->midi_program == 71,
            "chamber ensemble must select clarinet");
    jazz.ensemble = "unknown";
    require(sister_audio::validate(jazz).has_value(), "unknown ensemble must be rejected");

    std::cout << "sister_audio tests ok\n";
    return 0;
}

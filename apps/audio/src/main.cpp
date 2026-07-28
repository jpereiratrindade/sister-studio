#include "sister_audio/audio.hpp"
#include "sister_audio/midi.hpp"
#include "sister_audio/music.hpp"
#include "sister_audio/server.hpp"

#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

std::string argument_value(int argc, char** argv, const std::string& name, const std::string& fallback) {
    for (int index = 1; index + 1 < argc; ++index) {
        if (argv[index] == name) {
            return argv[index + 1];
        }
    }
    return fallback;
}

bool has_argument(int argc, char** argv, const std::string& name) {
    for (int index = 1; index < argc; ++index) {
        if (argv[index] == name) {
            return true;
        }
    }
    return false;
}

void usage() {
    std::cout << "Sister-Studio 0.3.0-alpha.10 (audio engine)\n"
              << "  sister_audio serve [--host 127.0.0.1] [--port 8013] [--web web] [--generated generated]\n"
              << "  sister_audio generate [--preset ambient] [--bpm 90] [--duration 30]\n"
              << "                        [--seed 12345] [--renderer classic|soundfont]\n"
              << "                        [--progression auto|four_chords|cinematic|jazz|pedal]\n"
              << "                        [--register low|middle|high] [--voicing close|open|inverted]\n"
              << "                        [--harmonic-tension 0.0..1.0]\n"
              << "                        [--ensemble studio|acoustic|jazz|orchestral|pop|rock|blues|\n"
              << "                                    chamber|folk|brazilian|electronic]\n"
              << "                        [--output generated.mid]\n"
              << "                        [--wav-output generated.wav] [--ogg-output generated.ogg]\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || has_argument(argc, argv, "--help")) {
        usage();
        return 0;
    }
    const std::string command = argv[1];
    try {
        if (command == "serve") {
            const int port = std::stoi(argument_value(argc, argv, "--port", "8013"));
            return sister_audio::run_server(argument_value(argc, argv, "--host", "127.0.0.1"), port,
                                            argument_value(argc, argv, "--web", "web"),
                                            argument_value(argc, argv, "--generated", "generated"));
        }
        if (command == "generate") {
            sister_audio::GenerationRequest request;
            request.style = argument_value(argc, argv, "--preset", "minimal");
            for (const auto& preset : sister_audio::presets()) {
                if (preset.id == request.style) {
                    request = preset.request;
                }
            }
            request.bpm = std::stoi(argument_value(argc, argv, "--bpm", std::to_string(request.bpm)));
            request.duration_seconds =
                std::stoi(argument_value(argc, argv, "--duration", std::to_string(request.duration_seconds)));
            request.seed = std::stoull(argument_value(argc, argv, "--seed", std::to_string(request.seed)));
            request.renderer = argument_value(argc, argv, "--renderer", request.renderer);
            request.ensemble = argument_value(argc, argv, "--ensemble", request.ensemble);
            request.progression = argument_value(argc, argv, "--progression", request.progression);
            request.register_range = argument_value(argc, argv, "--register", request.register_range);
            request.voicing = argument_value(argc, argv, "--voicing", request.voicing);
            request.harmonic_tension =
                std::stod(argument_value(argc, argv, "--harmonic-tension",
                                         std::to_string(request.harmonic_tension)));
            if (const auto error = sister_audio::validate(request)) {
                throw std::invalid_argument(*error);
            }
            const auto output = std::filesystem::path(argument_value(argc, argv, "--output", "generated.mid"));
            const auto song = sister_audio::generate_song(request);
            const auto bytes = sister_audio::export_midi(song);
            sister_audio::write_midi(output, bytes);
            std::cout << "midi_created path=" << output << " bytes=" << bytes.size() << " seed=" << request.seed << '\n';
            const auto wav_value = argument_value(argc, argv, "--wav-output", "");
            const auto ogg_value = argument_value(argc, argv, "--ogg-output", "");
            if (!wav_value.empty() || !ogg_value.empty()) {
                const auto wav_output =
                    wav_value.empty() ? (std::filesystem::temp_directory_path() / "sister-audio-export.wav")
                                      : std::filesystem::path(wav_value);
                if (request.renderer == "soundfont") {
                    std::string error;
                    const double song_duration =
                        static_cast<double>(song.bars * song.beats_per_bar * 60) / song.bpm;
                    if (!sister_audio::render_midi_soundfont(output, wav_output, song_duration + 0.35, error)) {
                        throw std::runtime_error(error);
                    }
                } else {
                    sister_audio::write_wav(wav_output, sister_audio::render_audio(song));
                }
                std::cout << "wav_created path=" << wav_output << " seed=" << request.seed << '\n';
                if (!ogg_value.empty()) {
                    std::string error;
                    if (!sister_audio::encode_ogg(wav_output, ogg_value, error)) {
                        throw std::runtime_error(error);
                    }
                    std::cout << "ogg_created path=" << ogg_value << " seed=" << request.seed << '\n';
                    if (wav_value.empty()) {
                        std::filesystem::remove(wav_output);
                    }
                }
            }
            return 0;
        }
        usage();
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}

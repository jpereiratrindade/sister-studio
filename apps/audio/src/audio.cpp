#include "sister_media/capabilities.hpp"
#include "sister_audio/audio.hpp"

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace sister_audio {
namespace {

constexpr double pi = 3.14159265358979323846;

std::filesystem::path executable_path(const char* environment_name, const char* default_name) {
    if (const char* configured = std::getenv(environment_name); configured && *configured) {
        const std::filesystem::path path(configured);
        if (std::filesystem::is_regular_file(path) && access(path.c_str(), X_OK) == 0) {
            return path;
        }
    }
    if (const char* path = std::getenv("PATH")) {
        std::string paths(path);
        std::size_t begin = 0;
        while (begin <= paths.size()) {
            const auto end = paths.find(':', begin);
            const auto directory = paths.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
            const auto candidate = std::filesystem::path(directory) / default_name;
            if (!directory.empty() && access(candidate.c_str(), X_OK) == 0) {
                return candidate;
            }
            if (end == std::string::npos) {
                break;
            }
            begin = end + 1;
        }
    }
    return {};
}

std::filesystem::path configured_soundfont() {
    if (const char* value = std::getenv("SISTER_AUDIO_SOUNDFONT"); value && *value) {
        const std::filesystem::path path(value);
        if (std::filesystem::is_regular_file(path) &&
            (path.extension() == ".sf2" || path.extension() == ".sf3")) {
            return path;
        }
    }
    return {};
}

bool trim_pcm_wav(const std::filesystem::path& path, double maximum_duration_seconds, std::string& error) {
    constexpr std::uintmax_t header_size = 44;
    constexpr std::uintmax_t bytes_per_frame = 4;
    constexpr std::uintmax_t sample_rate = 44100;
    if (maximum_duration_seconds <= 0.0) {
        error = "duracao maxima invalida para o WAV SoundFont";
        return false;
    }
    std::ifstream input(path, std::ios::binary);
    std::array<char, header_size> header{};
    input.read(header.data(), static_cast<std::streamsize>(header.size()));
    if (!input || std::string_view(header.data(), 4) != "RIFF" ||
        std::string_view(header.data() + 8, 4) != "WAVE" ||
        std::string_view(header.data() + 36, 4) != "data") {
        error = "FluidSynth produziu um WAV PCM inesperado";
        return false;
    }
    input.close();

    const auto maximum_frames = static_cast<std::uintmax_t>(
        std::ceil(maximum_duration_seconds * static_cast<double>(sample_rate)));
    const auto maximum_size = header_size + maximum_frames * bytes_per_frame;
    std::error_code filesystem_error;
    const auto current_size = std::filesystem::file_size(path, filesystem_error);
    if (filesystem_error) {
        error = "nao foi possivel medir o WAV SoundFont";
        return false;
    }
    if (current_size <= maximum_size) {
        return true;
    }
    std::filesystem::resize_file(path, maximum_size, filesystem_error);
    if (filesystem_error) {
        error = "nao foi possivel limitar a cauda do WAV SoundFont";
        return false;
    }

    auto write_u32_at = [&](std::streamoff offset, std::uint32_t value) {
        std::array<char, 4> bytes{};
        for (int index = 0; index < 4; ++index) {
            bytes[static_cast<std::size_t>(index)] = static_cast<char>((value >> (index * 8)) & 0xffU);
        }
        std::fstream stream(path, std::ios::binary | std::ios::in | std::ios::out);
        stream.seekp(offset);
        stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        return static_cast<bool>(stream);
    };
    const auto data_size = static_cast<std::uint32_t>(maximum_size - header_size);
    if (!write_u32_at(4, static_cast<std::uint32_t>(maximum_size - 8)) || !write_u32_at(40, data_size)) {
        error = "nao foi possivel atualizar o cabecalho do WAV SoundFont";
        return false;
    }
    return true;
}

void append_u16(std::vector<std::uint8_t>& bytes, std::uint16_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value & 0xffU));
    bytes.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xffU));
}

void append_u32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<std::uint8_t>((value >> shift) & 0xffU));
    }
}

double midi_frequency(int pitch) {
    return 440.0 * std::pow(2.0, (static_cast<double>(pitch) - 69.0) / 12.0);
}

double oscillator(TrackRole role, int pitch, double phase, std::uint64_t noise_state) {
    if (role == TrackRole::Drums) {
        if (pitch == 36) {
            return std::sin(phase) * 1.15;
        }
        if (pitch == 38) {
            const auto noise = static_cast<double>((noise_state >> 16U) & 0xffffU) / 32767.5 - 1.0;
            return noise * 0.85 + std::sin(phase) * 0.15;
        }
        const auto noise = static_cast<double>((noise_state >> 24U) & 0xffffU) / 32767.5 - 1.0;
        return noise * 0.65;
    }
    if (role == TrackRole::Percussion) {
        return std::sin(phase) * 0.72 + std::sin(phase * 2.0) * 0.28;
    }
    if (role == TrackRole::Bass) {
        return std::sin(phase) * 0.72 + (std::sin(phase) >= 0.0 ? 0.28 : -0.28);
    }
    if (role == TrackRole::Harmony) {
        return std::sin(phase);
    }
    if (role == TrackRole::Texture) {
        return std::sin(phase) * 0.78 + std::sin(phase * 0.5) * 0.22;
    }
    return std::asin(std::sin(phase)) * (2.0 / pi);
}

double role_gain(TrackRole role) {
    switch (role) {
    case TrackRole::Drums:
        return 0.30;
    case TrackRole::Percussion:
        return 0.11;
    case TrackRole::Bass:
        return 0.20;
    case TrackRole::Harmony:
        return 0.13;
    case TrackRole::Melody:
        return 0.17;
    case TrackRole::Texture:
        return 0.09;
    }
    return 0.1;
}

} // namespace

PcmAudio render_audio(const Song& song) {
    PcmAudio result;
    const double seconds_per_tick = 60.0 / static_cast<double>(song.bpm * song.ticks_per_quarter);
    const auto total_ticks = static_cast<std::int64_t>(song.bars) * song.beats_per_bar * song.ticks_per_quarter;
    const auto frame_count = static_cast<std::size_t>(
        std::ceil(static_cast<double>(total_ticks) * seconds_per_tick * result.sample_rate));
    std::vector<double> mono(frame_count, 0.0);

    for (const auto& track : song.tracks) {
        for (const auto& note : track.notes) {
            const auto first = static_cast<std::size_t>(
                std::max(0.0, std::floor(note.start_tick * seconds_per_tick * result.sample_rate)));
            const auto note_frames = static_cast<std::size_t>(
                std::max(1.0, std::ceil(note.duration_ticks * seconds_per_tick * result.sample_rate)));
            const auto last = std::min(frame_count, first + note_frames);
            const double frequency = track.role == TrackRole::Drums
                                         ? (note.pitch == 36 ? 72.0 : note.pitch == 38 ? 180.0 : 620.0)
                                         : midi_frequency(note.pitch);
            const double gain = role_gain(track.role) * static_cast<double>(note.velocity) / 127.0;
            const double attack_frames = std::max(1.0, result.sample_rate * 0.008);
            const double release_frames =
                std::max(1.0, std::min(result.sample_rate * 0.09, static_cast<double>(note_frames) * 0.35));
            std::uint64_t noise = song.seed ^ (static_cast<std::uint64_t>(note.pitch) << 32U) ^
                                  static_cast<std::uint64_t>(note.start_tick);

            for (std::size_t frame = first; frame < last; ++frame) {
                const auto local = static_cast<double>(frame - first);
                const auto remaining = static_cast<double>(last - frame);
                const double attack = std::min(1.0, local / attack_frames);
                const double release = std::min(1.0, remaining / release_frames);
                double envelope = attack * release;
                if (track.role == TrackRole::Drums) {
                    envelope *= std::exp(-6.0 * local / std::max(1.0, static_cast<double>(note_frames)));
                } else if (track.role == TrackRole::Percussion) {
                    envelope *= std::exp(-3.2 * local / std::max(1.0, static_cast<double>(note_frames)));
                }
                noise = noise * 6364136223846793005ULL + 1442695040888963407ULL;
                const double phase = 2.0 * pi * frequency * local / result.sample_rate;
                mono[frame] += oscillator(track.role, note.pitch, phase, noise) * envelope * gain;
            }
        }
    }

    double peak = 0.0;
    for (const double sample : mono) {
        peak = std::max(peak, std::abs(sample));
    }
    const double scale = peak > 0.0 ? 0.92 / peak : 1.0;
    result.samples.reserve(frame_count * static_cast<std::size_t>(result.channels));
    for (const double sample : mono) {
        const auto value = static_cast<std::int16_t>(
            std::clamp(std::lround(sample * scale * std::numeric_limits<std::int16_t>::max()),
                       static_cast<long>(std::numeric_limits<std::int16_t>::min()),
                       static_cast<long>(std::numeric_limits<std::int16_t>::max())));
        result.samples.push_back(value);
        result.samples.push_back(value);
    }
    return result;
}

std::vector<std::uint8_t> export_wav(const PcmAudio& audio) {
    if (audio.sample_rate <= 0 || audio.channels <= 0) {
        throw std::invalid_argument("Invalid PCM format.");
    }
    const auto data_size = audio.samples.size() * sizeof(std::int16_t);
    if (data_size > std::numeric_limits<std::uint32_t>::max() - 36U) {
        throw std::length_error("WAV is too large for RIFF.");
    }
    std::vector<std::uint8_t> bytes;
    bytes.reserve(44 + data_size);
    bytes.insert(bytes.end(), {'R', 'I', 'F', 'F'});
    append_u32(bytes, static_cast<std::uint32_t>(36 + data_size));
    bytes.insert(bytes.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    append_u32(bytes, 16);
    append_u16(bytes, 1);
    append_u16(bytes, static_cast<std::uint16_t>(audio.channels));
    append_u32(bytes, static_cast<std::uint32_t>(audio.sample_rate));
    append_u32(bytes, static_cast<std::uint32_t>(audio.sample_rate * audio.channels * 2));
    append_u16(bytes, static_cast<std::uint16_t>(audio.channels * 2));
    append_u16(bytes, 16);
    bytes.insert(bytes.end(), {'d', 'a', 't', 'a'});
    append_u32(bytes, static_cast<std::uint32_t>(data_size));
    for (const auto sample : audio.samples) {
        append_u16(bytes, static_cast<std::uint16_t>(sample));
    }
    return bytes;
}

void write_wav(const std::filesystem::path& path, const PcmAudio& audio) {
    std::filesystem::create_directories(path.parent_path().empty() ? "." : path.parent_path());
    const auto bytes = export_wav(audio);
    std::ofstream stream(path, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream) {
        throw std::runtime_error("Could not write WAV file: " + path.string());
    }
}

bool ffmpeg_available() {
    try { return !sister_media::MediaCapabilityManager::executable("ffmpeg").empty(); } catch (...) { return false; }
}

bool soundfont_renderer_available() {
    return !executable_path("SISTER_AUDIO_FLUIDSYNTH", "fluidsynth").empty() &&
           !configured_soundfont().empty();
}

std::string configured_soundfont_name() {
    const auto path = configured_soundfont();
    return path.empty() ? std::string{} : path.filename().string();
}

bool render_midi_soundfont(const std::filesystem::path& midi_path, const std::filesystem::path& wav_path,
                           double maximum_duration_seconds, std::string& error) {
    const auto executable = executable_path("SISTER_AUDIO_FLUIDSYNTH", "fluidsynth");
    const auto soundfont = configured_soundfont();
    if (executable.empty()) {
        error = "FluidSynth nao esta disponivel";
        return false;
    }
    if (soundfont.empty()) {
        error = "SISTER_AUDIO_SOUNDFONT deve apontar para um arquivo SF2 ou SF3";
        return false;
    }

    const std::array<std::string, 9> values = {
        executable.string(), "-ni", "-q", "-F", wav_path.string(), "-r", "44100",
        soundfont.string(), midi_path.string(),
    };
    std::vector<char*> arguments;
    arguments.reserve(values.size() + 1);
    for (const auto& value : values) {
        arguments.push_back(const_cast<char*>(value.c_str()));
    }
    arguments.push_back(nullptr);

    const pid_t child = fork();
    if (child == 0) {
        execv(arguments[0], arguments.data());
        _exit(127);
    }
    if (child < 0) {
        error = "nao foi possivel iniciar o FluidSynth";
        return false;
    }
    int status = 0;
    if (waitpid(child, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0 ||
        !std::filesystem::is_regular_file(wav_path)) {
        error = "FluidSynth nao conseguiu renderizar o MIDI";
        std::error_code ignored;
        std::filesystem::remove(wav_path, ignored);
        return false;
    }
    return trim_pcm_wav(wav_path, maximum_duration_seconds, error);
}

bool encode_ogg(const std::filesystem::path& wav_path, const std::filesystem::path& ogg_path, std::string& error) {
    if (!ffmpeg_available()) {
        error = "ffmpeg is not available";
        return false;
    }
    const std::array<std::string, 14> values = {
        sister_media::MediaCapabilityManager::executable("ffmpeg"), "-hide_banner", "-loglevel", "error", "-y", "-i", wav_path.string(),
        "-map_metadata", "-1", "-vn", "-c:a", "libvorbis", "-q:a", "5"};
    std::vector<char*> arguments;
    arguments.reserve(values.size() + 2);
    for (const auto& value : values) {
        arguments.push_back(const_cast<char*>(value.c_str()));
    }
    const auto output = ogg_path.string();
    arguments.push_back(const_cast<char*>(output.c_str()));
    arguments.push_back(nullptr);

    const pid_t child = fork();
    if (child == 0) {
        execvp(arguments[0], arguments.data());
        _exit(127);
    }
    if (child < 0) {
        error = "could not start ffmpeg";
        return false;
    }
    int status = 0;
    if (waitpid(child, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        error = "ffmpeg could not encode OGG";
        std::error_code ignored;
        std::filesystem::remove(ogg_path, ignored);
        return false;
    }
    return true;
}

} // namespace sister_audio

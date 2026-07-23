#pragma once

#include "sister_audio/music.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace sister_audio {

struct PcmAudio {
    int sample_rate{44100};
    int channels{2};
    std::vector<std::int16_t> samples;

    bool operator==(const PcmAudio&) const = default;
};

PcmAudio render_audio(const Song& song);
std::vector<std::uint8_t> export_wav(const PcmAudio& audio);
void write_wav(const std::filesystem::path& path, const PcmAudio& audio);
bool ffmpeg_available();
bool soundfont_renderer_available();
std::string configured_soundfont_name();
bool render_midi_soundfont(const std::filesystem::path& midi_path, const std::filesystem::path& wav_path,
                           double maximum_duration_seconds, std::string& error);
bool encode_ogg(const std::filesystem::path& wav_path, const std::filesystem::path& ogg_path,
                std::string& error);

} // namespace sister_audio

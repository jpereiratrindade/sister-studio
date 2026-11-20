#include "sister_audio/audio.hpp"
#include "sister_audio/voice_quality.hpp"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <unistd.h>

namespace {
void require(bool value, const char* message) {
    if (!value) { throw std::runtime_error(message); }
}
}
int main() {
    const auto root = std::filesystem::temp_directory_path() / ("sister-voice-quality-" + std::to_string(getpid()));
    std::filesystem::create_directory(root);
    try {
        using namespace sister_audio;
        PcmAudio audio;
        audio.sample_rate = 16000; audio.channels = 1; audio.samples.resize(16000);
        for (int i = 8000; i < 16000; ++i) {
            audio.samples[i] = static_cast<std::int16_t>(16000 * std::sin(2 * 3.141592653589793 * 440 * i / 16000));
        }
        write_wav(root / "voice.wav", audio);
        const auto measured = measure_voice_audio(root / "voice.wav");
        require(std::abs(measured.duration - 1) < 1e-9, "Duration must use audio frames");
        require(std::abs(measured.silence_percent - 50) < 1e-9, "Silence must use frame RMS, not zero crossings");
        require(measured.clipping_percent == 0, "Unclipped signal must not report clipping");
        require(measured.peak_dbfs < -6 && measured.peak_dbfs > -7, "Known sine peak");
        audio.samples.assign(16000, 32767);
        write_wav(root / "clipped.wav", audio);
        require(measure_voice_audio(root / "clipped.wav").clipping_percent == 100, "Full-scale signal clipping");
        audio.samples.assign(16000, 0);
        write_wav(root / "silence.wav", audio);
        const auto silent = measure_voice_audio(root / "silence.wav");
        require(silent.silence_percent == 100 && std::isfinite(silent.rms_dbfs), "Silence must remain finite");
        audio.channels = 2; audio.samples.resize(32000);
        for (std::size_t i = 0; i < audio.samples.size(); ++i) { audio.samples[i] = i % 2 ? -10000 : 10000; }
        write_wav(root / "stereo.wav", audio);
        const auto stereo = measure_voice_audio(root / "stereo.wav");
        require(stereo.duration == 1 && stereo.silence_percent == 0, "Stereo energy must not cancel opposite phases");
        std::ofstream(root / "bad.wav") << "RIFF";
        bool rejected = false;
        try { measure_voice_audio(root / "bad.wav"); } catch (const std::exception&) { rejected = true; }
        require(rejected, "Malformed audio must be rejected");
        const auto exact = measure_voice_text("AÇÃO, atenção!", "ação atenção");
        require(exact.wer == 0 && exact.cer == 0, "Portuguese case and punctuation normalization");
        require(measure_voice_text("ação", "ac\u0327a\u0303o").cer == 0, "Decomposed Portuguese accents");
        const auto errors = measure_voice_text("o campo exige cuidado", "o pasto exige muito cuidado");
        require(errors.substitutions == 1 && errors.insertions == 1 && errors.deletions == 0, "Edit counts");
        require(std::abs(errors.wer - 0.5) < 1e-9, "WER denominator must be expected words");
        const auto unicode = measure_voice_text("avó", "avô");
        require(unicode.characters == 3 && unicode.character_errors == 1, "CER must count Unicode characters");
        require(measure_voice_text("olá", "").deletions == 1, "Missing transcript counts deletions");
        require(measure_voice_text("oi", "oi um dois três").wer == 3, "WER can exceed 100 percent");
        require(voice_cosine_similarity({1, 0}, {1, 0}) == 1, "Self similarity");
        require(voice_cosine_similarity({1, 0}, {0, 1}) == 0, "Orthogonal similarity");
        require(voice_cosine_similarity({1, 0}, {-1, 0}) == -1, "Negative cosine must not be hidden");
        rejected = false;
        try { voice_cosine_similarity({0, 0}, {1, 0}); } catch (const std::exception&) { rejected = true; }
        require(rejected, "Zero embedding is not evidence of identity");
        std::filesystem::remove_all(root);
        std::cout << "Voice quality metrics passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::filesystem::remove_all(root);
        std::cerr << error.what() << '\n';
        return 1;
    }
}

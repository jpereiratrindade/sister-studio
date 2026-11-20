#include "sister_audio/voice_quality.hpp"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>

namespace {
std::string read(const std::string& path) {
    std::ifstream stream(path);
    if (!stream) { throw std::runtime_error("Cannot read analysis input"); }
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
std::vector<double> vector(const std::string& path) {
    std::ifstream stream(path);
    std::vector<double> result;
    double value;
    while (stream >> value) { result.push_back(value); }
    if (!stream.eof()) { throw std::runtime_error("Invalid embedding input"); }
    return result;
}
void audio(const sister_audio::VoiceAudioMetrics& value) {
    std::cout << "{\"duration_seconds\":" << value.duration << ",\"peak_dbfs\":" << value.peak_dbfs
              << ",\"rms_dbfs\":" << value.rms_dbfs << ",\"clipping_percent\":" << value.clipping_percent
              << ",\"silence_percent\":" << value.silence_percent << ",\"sample_rate\":" << value.sample_rate
              << ",\"channels\":" << value.channels << '}';
}
}
int main(int argc, char** argv) {
    try {
        std::map<std::string, std::string> args;
        for (int i = 1; i + 1 < argc; i += 2) { args[argv[i]] = argv[i + 1]; }
        const auto reference = sister_audio::measure_voice_audio(args.at("--reference"));
        const auto candidate = sister_audio::measure_voice_audio(args.at("--candidate"));
        std::cout << std::fixed << std::setprecision(6)
                  << "{\"schema\":\"sister.voice-quality/1.0\",\"reference\":";
        audio(reference);
        std::cout << ",\"candidate\":"; audio(candidate);
        std::cout << ",\"speaker\":";
        if (args.contains("--reference-embedding") && args.contains("--candidate-embedding")) {
            const auto score = sister_audio::voice_cosine_similarity(vector(args.at("--reference-embedding")),
                                                                   vector(args.at("--candidate-embedding")));
            std::cout << "{\"available\":true,\"cosine_similarity\":" << score
                      << ",\"calibrated_for_pt_br\":false}";
        } else { std::cout << "{\"available\":false}"; }
        std::cout << ",\"pronunciation\":";
        if (args.contains("--expected-file") && args.contains("--recognized-file")) {
            const auto value = sister_audio::measure_voice_text(read(args.at("--expected-file")), read(args.at("--recognized-file")));
            std::cout << "{\"available\":true,\"wer\":" << value.wer << ",\"cer\":" << value.cer
                      << ",\"reference_words\":" << value.words << ",\"substitutions\":" << value.substitutions
                      << ",\"deletions\":" << value.deletions << ",\"insertions\":" << value.insertions << '}';
        } else { std::cout << "{\"available\":false}"; }
        std::cout << ",\"naturalness\":{\"available\":false,\"method\":\"listening_required\"},"
                  << "\"silence_method\":\"10ms_rms_below_minus40_dbfs\",\"overall_score\":null}\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

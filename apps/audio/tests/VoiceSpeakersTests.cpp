#include "sister_audio/voice_speakers.hpp"
#include <iostream>
#include <stdexcept>
using nlohmann::json;
namespace {
void require(bool value, const char* message) { if (!value) { throw std::runtime_error(message); } }
json feature(const json& embedding) { return {{"available", true}, {"embedding", embedding}}; }
}
int main() {
    try {
        const auto windows = sister_audio::speaker_windows({{"audio_seconds", 12}, {"timestamp_granularity", "word"},
            {"chunks", {{{"text", "Olá"}, {"timestamp", {0, 1}}}, {{"text", " Maria"}, {"timestamp", {1, 2}}},
                         {{"text", "Oi"}, {"timestamp", {5, 7}}}, {{"text", " sem tempo"}, {"timestamp", {nullptr, nullptr}}}}}});
        require(windows.size() == 3, "Pause and missing times must separate windows");
        require(windows[0]["text"] == "Olá Maria" && windows[0]["end_seconds"] == 2, "Must retain word alignment");
        require(windows[2]["start_seconds"].is_null(), "Must not invent missing times");
        const json profiles = {{{"profile_id", "maria"}, {"label", "Maria"}}, {{"profile_id", "joao"}, {"label", "João"}}};
        const auto report = sister_audio::match_speakers(windows,
            {{"references", {feature({1, 0}), feature({0, 1})}},
             {"windows", {feature({1, 0}), feature({0, 1}), feature({1, 0})}}}, profiles);
        require(report["segments"][0]["speaker"]["profile_id"] == "maria", "Must suggest first known voice");
        require(report["segments"][1]["speaker"]["profile_id"] == "joao", "Must suggest changed voice");
        require(report["segments"][2]["speaker"]["status"] == "unidentified", "Missing time must remain unidentified");
        require(report["segments"][0]["human_review"]["status"] == "pending", "Automatic suggestion cannot imply confirmation");
        require(report.dump().find("embedding") == std::string::npos, "Reports must not expose biometric vectors");
        const auto captions = sister_audio::speaker_srt(report);
        require(captions.find("Possível: Maria") != std::string::npos, "Subtitles must mark unconfirmed names");
        require(captions.find("sem tempo") == std::string::npos, "Subtitles must omit unknown times");
        const auto unknown = sister_audio::match_speakers(windows,
            {{"references", {feature({1, 0}), feature({0, 1})}},
             {"windows", {feature({-1, 0}), feature({1, 1}), {{"available", false}}}}}, profiles);
        for (const auto& segment : unknown["segments"]) { require(segment["speaker"]["profile_id"].is_null(), "Unknown voice must not inherit a profile"); }
        const auto ambiguous = sister_audio::match_speakers(windows,
            {{"references", {feature({1, 0}), feature({1, .01})}},
             {"windows", {feature({1, 0}), feature({1, 0}), feature({1, 0})}}}, profiles);
        require(ambiguous["segments"][0]["speaker"]["status"] == "unidentified", "Near-tied voices require abstention");
        const auto short_windows = sister_audio::speaker_windows({{"audio_seconds", 1}, {"timestamp_granularity", "word"},
            {"chunks", {{{"text", "Oi"}, {"timestamp", {0, .5}}}}}});
        const auto short_report = sister_audio::match_speakers(short_windows,
            {{"references", {feature({1, 0}), feature({0, 1})}}, {"windows", {feature({1, 0})}}}, profiles);
        require(short_report["segments"][0]["speaker"]["status"] == "unidentified", "Short speech requires abstention");
        const auto broken_reference = sister_audio::match_speakers(windows,
            {{"references", {feature({1, 0}), {{"available", false}}}},
             {"windows", {feature({1, 0}), feature({1, 0}), feature({1, 0})}}}, profiles);
        require(!broken_reference["available"].get<bool>(), "Missing selected reference must disable suggestions");
        const auto invalid_vectors = sister_audio::match_speakers(windows,
            {{"references", {feature({1, 0}), feature({0, 1})}},
             {"windows", {feature({0, 0}), feature({1}), feature({0, 0})}}}, profiles);
        require(!invalid_vectors["available"].get<bool>(), "Invalid neural features must preserve transcription without suggestions");
        std::cout << "Speaker matching checks passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

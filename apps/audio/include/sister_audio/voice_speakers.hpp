#pragma once
#include <nlohmann/json.hpp>
#include <string>

namespace sister_audio {
// Windows follow observed word times; they are not asserted speaker turns.
nlohmann::json speaker_windows(const nlohmann::json& asr);
nlohmann::json match_speakers(const nlohmann::json& windows, const nlohmann::json& features,
                              const nlohmann::json& profiles);
std::string speaker_srt(const nlohmann::json& report);
nlohmann::json diarize_speakers(const nlohmann::json& segments, const nlohmann::json& features);
}

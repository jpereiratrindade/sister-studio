#pragma once
#include <nlohmann/json.hpp>
#include <string>

namespace sister_audio {
// Independent ASR evidence; neither alignment nor WER proves pronunciation.
nlohmann::json analyze_voice_segment(const std::string& expected,
                                    const nlohmann::json& asr,
                                    double start_seconds, double duration_seconds);
}

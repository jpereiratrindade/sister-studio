#include "sister_audio/voice_speakers.hpp"
#include "sister_audio/voice_quality.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <iomanip>
#include <sstream>
#include <vector>

using nlohmann::json;
namespace sister_audio {
json speaker_windows(const json& asr) {
    const double duration = asr.at("audio_seconds").get<double>();
    if (!std::isfinite(duration) || duration <= 0 || duration > 3600) {
        throw std::runtime_error("Invalid audio duration");
    }
    if (asr.value("timestamp_granularity", "") != "word") {
        throw std::runtime_error("Word timestamps required");
    }
    json windows = json::array();
    double previous = 0;
    for (const auto& word : asr.at("chunks")) {
        const auto times = word.value("timestamp", json::array());
        json start = nullptr, end = nullptr;
        if (times.is_array() && times.size() == 2 && times[0].is_number() && times[1].is_number()) {
            const auto a = times[0].get<double>(), b = times[1].get<double>();
            if (std::isfinite(a) && std::isfinite(b) && a >= previous && b > a && b <= duration) {
                start = a; end = b; previous = b;
            }
        }
        const auto text = word.value("text", "");
        if (text.empty()) { continue; }
        if (!start.is_null() && !windows.empty() && !windows.back()["end_seconds"].is_null() &&
            start.get<double>() - windows.back()["end_seconds"].get<double>() <= .6 &&
            end.get<double>() - windows.back()["start_seconds"].get<double>() <= 4) {
            windows.back()["text"] = windows.back()["text"].get<std::string>() + text;
            windows.back()["end_seconds"] = end;
        } else {
            windows.push_back({{"text", text}, {"start_seconds", start}, {"end_seconds", end}});
        }
        if (windows.size() > 4000) { throw std::runtime_error("Too many speech windows"); }
    }
    return windows;
}

json match_speakers(const json& windows, const json& features, const json& profiles) {
    // Experimental policy, deliberately distinct from a calibrated identity decision.
    constexpr double minimum_cosine = .86, minimum_margin = .08;
    if (features.at("windows").size() != windows.size() || features.at("references").size() != profiles.size()) {
        throw std::runtime_error("Inconsistent speaker features");
    }
    json result = windows;
    const bool references_usable = std::all_of(features.at("references").begin(), features.at("references").end(),
        [](const auto& reference) { return reference.value("available", false); });
    bool any_window_usable = false;
    for (std::size_t i = 0; i < result.size(); ++i) {
        auto& segment = result[i];
        segment["speaker"] = {{"status", "unidentified"}, {"profile_id", nullptr}, {"label", "Voz não identificada"},
                              {"cosine_similarity", nullptr}, {"margin", nullptr}};
        segment["human_review"] = {{"status", "pending"}, {"profile_id", nullptr}, {"label", nullptr}};
        const auto& feature = features.at("windows")[i];
        if (!references_usable || !feature.value("available", false) || segment["start_seconds"].is_null() ||
            segment["end_seconds"].get<double>() - segment["start_seconds"].get<double>() < 1.5) { continue; }
        std::vector<std::pair<double, std::size_t>> scores;
        for (std::size_t j = 0; j < profiles.size(); ++j) {
            const auto& reference = features.at("references")[j];
            if (!reference.value("available", false)) { continue; }
            try {
                scores.emplace_back(voice_cosine_similarity(feature.at("embedding").get<std::vector<double>>(),
                                                            reference.at("embedding").get<std::vector<double>>()), j);
            } catch (const std::exception&) { scores.clear(); break; }
        }
        if (scores.empty()) { continue; }
        any_window_usable = true;
        std::sort(scores.begin(), scores.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        const double best = scores[0].first;
        const double margin = scores.size() > 1 ? best - scores[1].first : 2.;
        auto& speaker = segment["speaker"];
        speaker["cosine_similarity"] = best;
        speaker["margin"] = scores.size() > 1 ? json(margin) : json(nullptr);
        if (best >= minimum_cosine && margin >= minimum_margin) {
            const auto& profile = profiles[scores[0].second];
            speaker["status"] = "suggested";
            speaker["profile_id"] = profile.at("profile_id");
            speaker["label"] = profile.at("label");
        }
    }
    return {{"schema", "sister.voice-speakers/1.0"}, {"segments", result}, {"available", references_usable && any_window_usable},
            {"model", features.value("model", "microsoft/wavlm-base-plus-sv")},
            {"revision", features.value("revision", json(nullptr))},
            {"policy", {{"minimum_cosine", minimum_cosine}, {"minimum_margin", minimum_margin},
                         {"pt_br_calibration", false}, {"identity_confirmed", false}}},
            {"limitations", {"Experimental matching of word-aligned windows, not speaker-turn diarization",
                             "Short, mixed or overlapping speech can remain unknown or be misattributed",
                             "Cosine similarity is not a probability of identity; human review is required"}}};
}

std::string speaker_srt(const json& report) {
    const auto format = [](double seconds) {
        const auto ms = static_cast<long long>(std::llround(seconds * 1000));
        std::ostringstream stream;
        stream << std::setfill('0') << std::setw(2) << ms / 3600000 << ':'
               << std::setw(2) << (ms / 60000) % 60 << ':' << std::setw(2) << (ms / 1000) % 60
               << ',' << std::setw(3) << ms % 1000;
        return stream.str();
    };
    std::ostringstream result;
    unsigned index = 0;
    for (const auto& segment : report.at("segments")) {
        if (segment["start_seconds"].is_null() || segment["end_seconds"].is_null()) { continue; }
        const auto& speaker = segment["speaker"];
        auto label = speaker["status"] == "suggested" ? "Possível: " + speaker["label"].get<std::string>() : "Voz não identificada";
        std::replace(label.begin(), label.end(), '\n', ' ');
        std::replace(label.begin(), label.end(), '\r', ' ');
        result << ++index << '\n' << format(segment["start_seconds"]) << " --> " << format(segment["end_seconds"])
               << '\n' << label << ": " << segment["text"].get<std::string>() << "\n\n";
    }
    return result.str();
}
}

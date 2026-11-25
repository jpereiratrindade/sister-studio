#include "sister_audio/voice_speakers.hpp"
#include "sister_audio/voice_quality.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <iomanip>
#include <sstream>
#include <map>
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
    const auto group_key = [](const json& profile) {
        const auto name = profile.value("speaker_name", "");
        return name.empty() ? "profile:" + profile.at("profile_id").get<std::string>() : "speaker:" + name;
    };
    for (std::size_t i = 0; i < result.size(); ++i) {
        auto& segment = result[i];
        segment["speaker"] = {{"status", "unidentified"}, {"profile_id", nullptr}, {"label", "Voz não identificada"},
                              {"speaker_id", nullptr}, {"cosine_similarity", nullptr}, {"margin", nullptr}};
        segment["human_review"] = {{"status", "pending"}, {"profile_id", nullptr}, {"label", nullptr}};
        segment["comparison"] = {{"reason", "features_unavailable"}, {"candidates", json::array()}};
        const auto& feature = features.at("windows")[i];
        if (profiles.empty()) { segment["comparison"]["reason"] = "not_requested"; continue; }
        if (!references_usable) { segment["comparison"]["reason"] = "reference_unavailable"; continue; }
        if (segment["start_seconds"].is_null()) { segment["comparison"]["reason"] = "missing_time"; continue; }
        if (segment["end_seconds"].get<double>() - segment["start_seconds"].get<double>() < 1.5) {
            segment["comparison"]["reason"] = "too_short"; continue;
        }
        if (!feature.value("available", false)) { continue; }
        std::vector<std::pair<double, std::size_t>> scores;
        for (std::size_t j = 0; j < profiles.size(); ++j) {
            const auto& reference = features.at("references")[j];
            if (!reference.value("available", false)) { continue; }
            try {
                scores.emplace_back(voice_cosine_similarity(feature.at("embedding").get<std::vector<double>>(),
                                                            reference.at("embedding").get<std::vector<double>>()), j);
            } catch (const std::exception&) { scores.clear(); break; }
        }
        if (scores.empty()) { segment["comparison"]["reason"] = "invalid_features"; continue; }
        any_window_usable = true;
        std::sort(scores.begin(), scores.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        const double best = scores[0].first;
        // Several explicit references of one person must not compete with each
        // other. Compare the best score of each operator-declared speaker.
        const auto best_key = group_key(profiles[scores[0].second]);
        const auto runner = std::find_if(scores.begin() + 1, scores.end(), [&](const auto& score) {
            return group_key(profiles[score.second]) != best_key;
        });
        const double margin = runner != scores.end() ? best - runner->first : 2.;
        auto& speaker = segment["speaker"];
        speaker["cosine_similarity"] = best;
        speaker["margin"] = runner != scores.end() ? json(margin) : json(nullptr);
        for (const auto& [score, index] : scores) {
            segment["comparison"]["candidates"].push_back({{"profile_id", profiles[index].at("profile_id")},
                {"label", profiles[index].at("label")}, {"cosine_similarity", score}});
        }
        segment["comparison"]["reason"] = best < minimum_cosine ? "low_similarity" : "ambiguous";
        if (best >= minimum_cosine && margin >= minimum_margin) {
            const auto& profile = profiles[scores[0].second];
            speaker["status"] = "suggested";
            speaker["profile_id"] = profile.at("profile_id");
            const auto representative = std::find_if(profiles.begin(), profiles.end(), [&](const auto& candidate) {
                return group_key(candidate) == best_key;
            });
            speaker["speaker_id"] = representative->at("profile_id");
            speaker["label"] = profile.value("speaker_name", profile.at("label").get<std::string>());
            segment["comparison"]["reason"] = "suggested";
        }
    }
    json compared = json::array(), reference_comparisons = json::array();
    for (std::size_t i = 0; i < profiles.size(); ++i) {
        compared.push_back({{"profile_id", profiles[i].at("profile_id")}, {"label", profiles[i].at("label")},
                            {"available", features.at("references")[i].value("available", false)}});
        if (profiles[i].contains("speaker_name")) { compared.back()["speaker_name"] = profiles[i].at("speaker_name"); }
        for (std::size_t j = 0; j < i; ++j) {
            if (!features.at("references")[i].value("available", false) ||
                !features.at("references")[j].value("available", false)) { continue; }
            try {
                const auto score = voice_cosine_similarity(features.at("references")[i].at("embedding").get<std::vector<double>>(),
                                                          features.at("references")[j].at("embedding").get<std::vector<double>>());
                reference_comparisons.push_back({{"first_profile_id", profiles[j].at("profile_id")},
                    {"first_label", profiles[j].at("label")}, {"second_profile_id", profiles[i].at("profile_id")},
                    {"second_label", profiles[i].at("label")}, {"cosine_similarity", score}});
            } catch (const std::exception&) { /* Unusable reference already prevents suggestions. */ }
        }
    }
    return {{"schema", "sister.voice-speakers/1.0"}, {"segments", result}, {"available", references_usable && any_window_usable},
            {"compared_profiles", compared},
            {"reference_comparisons", reference_comparisons},
            {"model", features.value("model", "microsoft/wavlm-base-plus-sv")},
            {"revision", features.value("revision", json(nullptr))},
            {"policy", {{"minimum_cosine", minimum_cosine}, {"minimum_margin", minimum_margin},
                         {"pt_br_calibration", false}, {"identity_confirmed", false}}},
            {"limitations", {"Experimental matching of word-aligned windows, not speaker-turn diarization",
                             "Short, mixed or overlapping speech can remain unknown or be misattributed",
                             "Cosine similarity is not a probability of identity; human review is required"}}};
}

json diarize_speakers(const json& segments, const json& features) {
    // Experimental online cosine clustering, independent of named references.
    // Mixed/short windows are not reliable speaker turns. Keep this evidence
    // separate from known-voice matching and from human identity corrections.
    constexpr double threshold = .75;
    constexpr std::size_t maximum = 12;
    struct Cluster { std::vector<double> sum; std::size_t count; double start, end; };
    std::vector<Cluster> clusters;
    json result = segments;
    if (features.at("windows").size() != result.size()) { throw std::runtime_error("Invalid diarization features"); }
    for (std::size_t i = 0; i < result.size(); ++i) {
        auto& segment = result[i];
        segment["diarization"] = {{"cluster_id", nullptr}, {"label", "Voz não separada"}, {"status", "unavailable"}};
        const auto& feature = features.at("windows")[i];
        if (!feature.value("available", false) || segment["start_seconds"].is_null() ||
            segment["end_seconds"].get<double>() - segment["start_seconds"].get<double>() < 1.5) { continue; }
        try {
            auto vector = feature.at("embedding").get<std::vector<double>>();
            voice_cosine_similarity(vector, vector); // validate size, energy and finite values
            double norm = 0;
            for (const auto value : vector) { norm += value * value; }
            norm = std::sqrt(norm);
            for (auto& value : vector) { value /= norm; }
            std::size_t chosen = clusters.size();
            double best = threshold;
            for (std::size_t j = 0; j < clusters.size(); ++j) {
                const auto score = voice_cosine_similarity(vector, clusters[j].sum);
                if (score >= best) { chosen = j; best = score; }
            }
            if (chosen == clusters.size()) {
                if (clusters.size() >= maximum) { segment["diarization"]["status"] = "cluster_limit"; continue; }
                clusters.push_back({vector, 0, segment["start_seconds"], segment["end_seconds"]});
            } else {
                for (std::size_t k = 0; k < vector.size(); ++k) { clusters[chosen].sum[k] += vector[k]; }
            }
            auto& cluster = clusters[chosen]; cluster.count++; cluster.end = segment["end_seconds"];
            segment["diarization"] = {{"cluster_id", "voice-" + std::to_string(chosen + 1)},
                {"label", "Voz " + std::to_string(chosen + 1)}, {"status", "estimated"}};
        } catch (const std::exception&) { /* Preserve the transcript when inference features are unusable. */ }
    }
    json descriptions = json::array();
    for (std::size_t i = 0; i < clusters.size(); ++i) {
        descriptions.push_back({{"cluster_id", "voice-" + std::to_string(i + 1)}, {"label", "Voz " + std::to_string(i + 1)},
            {"segment_count", clusters[i].count}, {"start_seconds", clusters[i].start}, {"end_seconds", clusters[i].end}});
    }
    return {{"segments", result}, {"diarization", {{"available", !clusters.empty()}, {"clusters", descriptions},
        {"method", "online_cosine_clustering"}, {"minimum_cosine", threshold}, {"maximum_clusters", maximum},
        {"pt_br_calibration", false}, {"speaker_turn_boundaries", false}, {"overlapping_speech_separated", false}}}};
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
        if (speaker["status"] != "suggested" && segment.contains("diarization") &&
            !segment["diarization"]["cluster_id"].is_null()) {
            label = segment["diarization"]["label"].get<std::string>() + " (não identificada)";
        }
        std::replace(label.begin(), label.end(), '\n', ' ');
        std::replace(label.begin(), label.end(), '\r', ' ');
        result << ++index << '\n' << format(segment["start_seconds"]) << " --> " << format(segment["end_seconds"])
               << '\n' << label << ": " << segment["text"].get<std::string>() << "\n\n";
    }
    return result.str();
}
}

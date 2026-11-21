#include "sister_audio/voice_fidelity.hpp"
#include "sister_audio/voice_quality.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace sister_audio {
using nlohmann::json;

json analyze_voice_segment(const std::string& expected, const json& asr, double start, double duration) {
    if (!std::isfinite(start) || !std::isfinite(duration) || start < 0 || duration <= 0) {
        throw std::runtime_error("Invalid segment interval");
    }
    const auto recognized = asr.at("text").get<std::string>();
    const auto ref = normalize_voice_words(expected), cand = normalize_voice_words(recognized);
    if (ref.empty() || ref.size() > 2000 || cand.size() > 2000) {
        throw std::runtime_error("Unsupported transcript size");
    }
    const auto metrics = measure_voice_text(expected, recognized);
    const std::size_t columns = cand.size() + 1;
    std::vector<unsigned> matrix((ref.size() + 1) * columns);
    const auto cell = [&](std::size_t i, std::size_t j) -> unsigned& { return matrix[i * columns + j]; };
    for (std::size_t i = 0; i <= ref.size(); ++i) { cell(i, 0) = static_cast<unsigned>(i); }
    for (std::size_t j = 0; j <= cand.size(); ++j) { cell(0, j) = static_cast<unsigned>(j); }
    for (std::size_t i = 1; i <= ref.size(); ++i) {
        for (std::size_t j = 1; j <= cand.size(); ++j) {
            cell(i, j) = std::min({cell(i - 1, j - 1) + (ref[i - 1] != cand[j - 1]),
                                  cell(i - 1, j) + 1, cell(i, j - 1) + 1});
        }
    }
    json alignment = json::array();
    std::size_t i = ref.size(), j = cand.size();
    while (i || j) {
        if (i && j && cell(i, j) == cell(i - 1, j - 1) + (ref[i - 1] != cand[j - 1])) {
            alignment.push_back({{"operation", ref[i - 1] == cand[j - 1] ? "match" : "substitution"},
                                 {"expected", ref[i - 1]}, {"recognized", cand[j - 1]},
                                 {"expected_index", i - 1}, {"recognized_index", j - 1}});
            --i; --j;
        } else if (i && cell(i, j) == cell(i - 1, j) + 1) {
            alignment.push_back({{"operation", "deletion"}, {"expected", ref[i - 1]},
                                 {"recognized", ""}, {"expected_index", i - 1}, {"recognized_index", nullptr}});
            --i;
        } else {
            alignment.push_back({{"operation", "insertion"}, {"expected", ""},
                                 {"recognized", cand[j - 1]}, {"expected_index", nullptr}, {"recognized_index", j - 1}});
            --j;
        }
    }
    std::reverse(alignment.begin(), alignment.end());
    std::vector<std::string> chunk_words;
    std::vector<json> times;
    json chunks = json::array();
    for (const auto& chunk : asr.value("chunks", json::array())) {
        if (!chunk.contains("text") || !chunk["text"].is_string()) { continue; }
        const auto stamp = chunk.value("timestamp", json::array());
        json interval = nullptr;
        if (stamp.is_array() && stamp.size() == 2 && stamp[0].is_number() && stamp[1].is_number()) {
            const double a = stamp[0].get<double>(), b = stamp[1].get<double>();
            if (std::isfinite(a) && std::isfinite(b) && a >= 0 && b >= a && b <= duration + .1) {
                interval = {{"start_seconds", start + a}, {"end_seconds", start + std::min(b, duration)}};
            }
        }
        chunks.push_back({{"text", chunk["text"]}, {"interval", interval}});
        for (const auto& word : normalize_voice_words(chunk["text"])) {
            chunk_words.push_back(word); times.push_back(interval);
        }
    }
    const bool timed = chunk_words == cand && asr.value("timestamp_granularity", "unknown") == "word";
    json differences = json::array();
    for (std::size_t k = 0; k < alignment.size(); ++k) {
        auto& item = alignment[k];
        json interval = {{"start_seconds", start}, {"end_seconds", start + duration}};
        std::string basis = "segment_only";
        if (timed && !item["recognized_index"].is_null()) {
            const auto index = item["recognized_index"].get<std::size_t>();
            if (!times[index].is_null()) { interval = times[index]; basis = "asr_word_estimate"; }
        } else if (timed && item["operation"] == "deletion") {
            // A missing word has no timestamp. Use neighboring ASR anchors, never an invented word time.
            json previous = nullptr, next = nullptr;
            for (std::size_t p = k; p > 0; --p) {
                const auto& index = alignment[p - 1]["recognized_index"];
                if (!index.is_null() && !times[index.get<std::size_t>()].is_null()) {
                    previous = times[index.get<std::size_t>()]; break;
                }
            }
            for (std::size_t p = k + 1; p < alignment.size(); ++p) {
                const auto& index = alignment[p]["recognized_index"];
                if (!index.is_null() && !times[index.get<std::size_t>()].is_null()) {
                    next = times[index.get<std::size_t>()]; break;
                }
            }
            if (!previous.is_null() || !next.is_null()) {
                const double a = previous.is_null() ? start : previous["start_seconds"].get<double>();
                const double b = next.is_null() ? start + duration : next["end_seconds"].get<double>();
                if (b >= a) { interval = {{"start_seconds", a}, {"end_seconds", b}}; basis = "asr_neighbor_window"; }
            }
        }
        item["interval"] = interval;
        item["localization_basis"] = basis;
        if (item["operation"] != "match") { differences.push_back(item); }
    }
    return {{"expected_text", expected}, {"recognized_text", recognized},
            {"start_seconds", start}, {"end_seconds", start + duration},
            {"status", cand.empty() ? "asr_empty" : differences.empty() ? "no_asr_divergence_detected" : "asr_divergences_detected"},
            {"pronunciation", "unresolved_requires_listening"},
            {"metrics", {{"wer", metrics.wer}, {"cer", metrics.cer}, {"reference_words", metrics.words},
                         {"substitutions", metrics.substitutions}, {"deletions", metrics.deletions}, {"insertions", metrics.insertions}}},
            {"asr", {{"model", asr.value("model", json(nullptr))}, {"revision", asr.value("revision", json(nullptr))},
                     {"timestamp_granularity", asr.value("timestamp_granularity", "unknown")}, {"chunks", chunks}}},
            {"alignment", alignment}, {"differences", differences},
            {"human_review", {{"status", "pending"}, {"notes", ""}}}};
}
}

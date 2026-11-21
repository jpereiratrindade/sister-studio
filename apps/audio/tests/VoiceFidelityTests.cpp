#include "sister_audio/voice_fidelity.hpp"
#include <iostream>
#include <stdexcept>

using nlohmann::json;
namespace {
void require(bool value, const char* message) { if (!value) { throw std::runtime_error(message); } }
json asr(const std::string& text, const json& chunks) {
    return {{"text", text}, {"chunks", chunks}, {"timestamp_granularity", "word"},
            {"model", "test-asr"}, {"revision", "test-revision"}};
}
}
int main() {
    try {
        using sister_audio::analyze_voice_segment;
        const auto replaced = analyze_voice_segment("tirania da performatividade", asr("tirania da tolerância", {
            {{"text", "tirania"}, {"timestamp", {0, .8}}},
            {{"text", "da"}, {"timestamp", {.8, 1.0}}},
            {{"text", "tolerância"}, {"timestamp", {1, 2}}}
        }), 24.26, 3);
        require(replaced["differences"].size() == 1, "Must locate substitution");
        const auto& difference = replaced["differences"][0];
        require(difference["expected"] == "performatividade" && difference["recognized"] == "tolerância", "Must retain both words");
        require(difference["interval"]["start_seconds"] == 25.26, "Must offset ASR times into original WAV");
        require(difference["localization_basis"] == "asr_word_estimate", "Timestamp is an estimate");
        require(replaced["pronunciation"] == "unresolved_requires_listening", "ASR cannot certify pronunciation");
        const auto same = analyze_voice_segment("Controle gerencial.", asr("controle gerencial", {
            {{"text", "controle"}, {"timestamp", {0, 1}}},
            {{"text", "gerencial"}, {"timestamp", {1, 2}}}
        }), 0, 2);
        require(same["metrics"]["wer"] == 0 && same["differences"].empty(), "Case and punctuation normalize");
        require(same["pronunciation"] == "unresolved_requires_listening", "Zero WER cannot approve open/closed vowels");
        const auto missing = analyze_voice_segment("como professores gestores e estudantes", asr("como estudantes", {
            {{"text", "como"}, {"timestamp", {0, .5}}},
            {{"text", "estudantes"}, {"timestamp", {1, 2}}}
        }), 10, 2);
        require(missing["metrics"]["deletions"] == 3, "Must retain all omitted words");
        for (const auto& item : missing["differences"]) {
            require(item["localization_basis"] == "asr_neighbor_window", "Deletion has no exact word time");
        }
        const auto untimed = analyze_voice_segment("Passone", asr("Passione", {
            {{"text", "different chunk text"}, {"timestamp", {0, 1}}}
        }), 5, 2);
        require(untimed["differences"][0]["localization_basis"] == "segment_only", "Mismatched chunks cannot supply word timing");
        const auto invalid = analyze_voice_segment("projeto", asr("projetos", {
            {{"text", "projetos"}, {"timestamp", {nullptr, 500}}}
        }), 7, 2);
        require(invalid["differences"][0]["interval"]["start_seconds"] == 7, "Invalid timestamps fall back to segment");
        const auto empty = analyze_voice_segment("projeto", asr("", json::array()), 0, 2);
        require(empty["status"] == "asr_empty", "Empty ASR is uncertainty, not a passed result");
        const auto accents = analyze_voice_segment("Projetos Político-Pedagógicos", asr("projetos político pedagógicos", {}), 0, 2);
        require(accents["metrics"]["wer"] == 0, "Portuguese normalization must match existing metrics");
        std::cout << "Voice fidelity evidence tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

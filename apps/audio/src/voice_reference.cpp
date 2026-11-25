// Validate the original reference and the operator's explicit review snapshot.
#include "sister_audio/voice_quality.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <regex>
#include <stdexcept>
#include <string>
#include <nlohmann/json.hpp>
#include <cctype>
#include <openssl/evp.h>
namespace fs = std::filesystem;
using nlohmann::json;
namespace {
std::string digest(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    auto* context = EVP_MD_CTX_new();
    if (!stream || !context) { throw std::runtime_error("Cannot read reference"); }
    EVP_DigestInit_ex(context, EVP_sha256(), nullptr);
    char buffer[65536];
    while (stream.read(buffer, sizeof(buffer)) || stream.gcount()) {
        EVP_DigestUpdate(context, buffer, static_cast<std::size_t>(stream.gcount()));
    }
    unsigned char bytes[EVP_MAX_MD_SIZE]; unsigned size = 0;
    EVP_DigestFinal_ex(context, bytes, &size); EVP_MD_CTX_free(context);
    if (!stream.eof()) { throw std::runtime_error("Cannot read reference"); }
    constexpr char hex[] = "0123456789abcdef";
    std::string output;
    for (unsigned i = 0; i < size; ++i) { output += hex[bytes[i] >> 4]; output += hex[bytes[i] & 15]; }
    return output;
}
}
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "metadata") {
            std::string input, line;
            while (std::getline(std::cin, line)) {
                input += line + '\n';
                if (input.size() > 32768) { throw std::runtime_error("Metadata too large"); }
            }
            const auto request = json::parse(input);
            json result;
            for (const auto& field : {"name", "speaker_name", "notes"}) {
                const bool multiline = std::string(field) == "notes";
                const auto raw = request.value(field, "");
                std::string value;
                bool space = false;
                for (const unsigned char c : raw) {
                    if (c < 32 && c != '\n' && c != '\r' && c != '\t') { throw std::runtime_error("Invalid metadata"); }
                    if (!multiline && std::isspace(c)) { space = !value.empty(); continue; }
                    if (space) { value += ' '; space = false; }
                    value += static_cast<char>(c);
                }
                const auto first = value.find_first_not_of(" \r\n\t");
                value = first == std::string::npos ? "" : value.substr(first, value.find_last_not_of(" \r\n\t") - first + 1);
                std::size_t count = 0;
                for (const unsigned char c : value) { if ((c & 0xC0) != 0x80) { ++count; } }
                if (count > (multiline ? 1000U : 160U) || (std::string(field) == "name" && value.empty())) {
                    throw std::runtime_error("Invalid metadata length");
                }
                result[field] = value;
            }
            std::cout << result.dump() << '\n'; return 0;
        }
        const std::regex uuid("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}");
        if ((argc != 5 && argc != 6) || !std::regex_match(argv[2], uuid)) { throw std::runtime_error("Invalid arguments"); }
        const auto root = fs::canonical(argv[1]), audio = fs::canonical(argv[3]);
        bool scoped = audio.parent_path() == root / argv[2] || audio.parent_path() == root;
        if (!scoped && argc == 6 && fs::is_directory(argv[5])) {
            const auto legacy = fs::canonical(argv[5]);
            scoped = audio.parent_path() == legacy / argv[2] || audio.parent_path() == legacy;
        }
        if (!scoped) {
            throw std::runtime_error("Invalid reference owner");
        }
        std::string input;
        char buffer[1024];
        while (std::cin.read(buffer, sizeof(buffer)) || std::cin.gcount()) {
            input.append(buffer, static_cast<std::size_t>(std::cin.gcount()));
            if (input.size() > 32768) { throw std::runtime_error("Reference input too large"); }
        }
        const auto request = json::parse(input);
        const auto transcript = request.at("transcript").get<std::string>();
        std::size_t characters = 0;
        for (const unsigned char c : transcript) { if ((c & 0xC0) != 0x80) { ++characters; } }
        if (characters > 2000) { std::cout << "{\"error\":\"transcript_too_long\"}\n"; return 65; }
        const auto hash = digest(audio);
        const auto metrics = sister_audio::measure_voice_audio(audio);
        const std::string action = argv[4];
        if (action == "validate") {
            if (transcript.find_first_not_of(" \t\r\n") == std::string::npos ||
                !request.value("confirmed", false)) {
                std::cout << "{\"error\":\"reference_review_required\"}\n"; return 65;
            }
            if (request.value("audio_sha256", "") != hash) {
                std::cout << "{\"error\":\"reference_changed\"}\n"; return 65;
            }
        } else if (action != "inspect") { throw std::runtime_error("Invalid action"); }
        std::cout << json({{"selection", "full_reference"}, {"audio_sha256", hash},
            {"duration_seconds", metrics.duration}, {"transcript", transcript},
            {"confirmation", action == "validate" ? "user_reported_audio_text_match" : "pending"}}).dump() << '\n';
        return 0;
    } catch (const std::exception&) {
        std::cerr << "Cannot inspect reference\n"; return 1;
    }
}

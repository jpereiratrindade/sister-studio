#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace learning {

struct PackEntry {
  std::string text;
  std::string variant;
  std::string status;
  std::string mime;
  std::string audio;
  std::string engine;
  std::string model;
  std::string speaker;
  std::string language;
  std::string instruct;
  std::string source_kind;
  std::string note;
  int64_t created_at = 0;
  int64_t reviewed_at = 0;
};

std::string sha256_hex(std::string_view data);
std::string detect_audio_mime(std::string_view bytes);
bool audio_ok(std::string_view bytes, std::string_view mime);
std::pair<std::string, std::string> transcode_wav_to_opus(
    const std::string& wav_bytes,
    const std::filesystem::path& tmp_dir);

std::string write_pronunciation_pack(const std::vector<PackEntry>& items);
std::vector<PackEntry> read_pronunciation_pack(std::string_view zip_bytes);

}  // namespace learning


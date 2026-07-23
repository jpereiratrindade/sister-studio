#pragma once

#include "sister_audio/music.hpp"

#include <cstdint>
#include <filesystem>
#include <vector>

namespace sister_audio {

std::vector<std::uint8_t> export_midi(const Song& song);
void write_midi(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes);

} // namespace sister_audio

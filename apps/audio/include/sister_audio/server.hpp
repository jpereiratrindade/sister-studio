#pragma once

#include <filesystem>
#include <string>

namespace sister_audio {

int run_server(const std::string& host, int port, const std::filesystem::path& web_root,
               const std::filesystem::path& generated_root);

} // namespace sister_audio

#pragma once
#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
namespace video_production {
struct Error : std::runtime_error {
 int status;
 Error(int code,const std::string& message):std::runtime_error(message),status(code){}
};
nlohmann::json run(const std::filesystem::path& owner,const std::string& action,
                   const std::string& key,const nlohmann::json& input);
}

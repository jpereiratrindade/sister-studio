#pragma once
#include <boost/json.hpp>
#include <string>
#include <string_view>
namespace learning {
// Parses the two authoritative sheets, preserves source notes; never executes formulas.
boost::json::object read_xlsx(std::string_view bytes);
}

#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

#include "warp/codegen/detail/diagnostics.hpp"
#include "warp/codegen/detail/spec_model.hpp"

namespace warp::codegen {

[[nodiscard]] spec_ast parse_spec_ast(std::string_view yaml_text);
[[nodiscard]] spec_ast load_spec_ast(const std::filesystem::path &yaml_path);
[[nodiscard]] api_spec parse_api_spec(std::string_view yaml_text);
[[nodiscard]] api_spec load_api_spec(const std::filesystem::path &yaml_path);

} // namespace warp::codegen

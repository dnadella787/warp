#include "codegen/spec_parser.hpp"

#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string_view>

#include "warp/codegen/detail/spec_ast_decoder.hpp"

namespace warp::codegen {

namespace {

std::string read_file(const std::filesystem::path &path) {
	std::ifstream input(path);
	if (!input.is_open()) {
		throw std::runtime_error("failed to open YAML spec: " + path.string());
	}
	std::ostringstream buffer;
	buffer << input.rdbuf();
	return buffer.str();
}

} // namespace

spec_ast parse_spec_ast(std::string_view yaml_text) {
	return detail::decode_spec_ast(detail::parse_yaml_document(yaml_text));
}

spec_ast load_spec_ast(const std::filesystem::path &yaml_path) {
	return parse_spec_ast(read_file(yaml_path));
}

api_spec parse_api_spec(std::string_view yaml_text) {
	return parse_spec_ast(yaml_text);
}

api_spec load_api_spec(const std::filesystem::path &yaml_path) {
	return load_spec_ast(yaml_path);
}

} // namespace warp::codegen

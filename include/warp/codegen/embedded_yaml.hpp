#pragma once

#include "warp/codegen/detail/spec_ast_decoder.hpp"

#include <span>

namespace warp::codegen {

// Consume the owning tree within constant evaluation. Its allocations are transient.
[[nodiscard]] consteval spec_ast parse_embedded_yaml(std::span<const unsigned char> bytes) {
	if (bytes.size() > 256 * 1024) {
		throw spec_error(1, 1, "embedded YAML exceeds 256 KiB");
	}
	const std::string text(bytes.begin(), bytes.end());
	return detail::decode_spec_ast(detail::parse_yaml_document(text));
}

} // namespace warp::codegen

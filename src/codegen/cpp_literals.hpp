#pragma once

#include "warp/codegen/detail/spec_model.hpp"

#include <charconv>
#include <concepts>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>

namespace warp::codegen {

inline std::string cpp_string_literal(std::string_view value) {
	std::string out;
	out.reserve(value.size() + 2);
	out.push_back('"');
	for (char c : value) {
		switch (c) {
		case '\\':
			out.append("\\\\");
			break;
		case '"':
			out.append("\\\"");
			break;
		case '\n':
			out.append("\\n");
			break;
		case '\r':
			out.append("\\r");
			break;
		case '\t':
			out.append("\\t");
			break;
		default: {
			const auto uc = static_cast<unsigned char>(c);
			if (uc < 0x20) {
				// Fixed-width octal escapes cannot consume the next character.
				out.push_back('\\');
				out.push_back('0');
				out.push_back('0' + (uc >> 3));
				out.push_back('0' + (uc & 7));
			} else {
				out.push_back(c);
			}
			break;
		}
		}
	}
	out.push_back('"');
	return out;
}

template <std::integral T>
std::string numeric_literal(T value) {
	if constexpr (std::same_as<T, std::int64_t>) {
		if (value == INT64_MIN)
			return "INT64_MIN";
	} else if constexpr (std::unsigned_integral<T>) {
		if (value > INT64_MAX)
			return std::to_string(value) + "ULL";
	}
	return std::to_string(value);
}

inline std::string numeric_literal(double value) {
	char buffer[32];
	// The shortest round-tripping spelling may look like an integer.
	const auto [end, error] = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general);
	if (error != std::errc {}) {
		throw std::runtime_error("cannot format numeric constraint");
	}
	std::string literal(buffer, end);
	if (literal.find_first_of(".e") == std::string::npos) {
		literal += ".0";
	}
	return literal;
}

inline std::string numeric_literal(const numeric_validation_value &value) {
	return std::visit([](auto number) { return numeric_literal(number); }, value);
}

} // namespace warp::codegen

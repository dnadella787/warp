#pragma once

#include <charconv>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>
#include <limits>

namespace warp::codegen {

struct source_span {
	std::size_t line {0};
	std::size_t column {0};
};

enum class diagnostic_severity {
	error,
};

struct diagnostic {
	diagnostic_severity severity {diagnostic_severity::error};
	std::string code;
	std::string message;
	source_span span {};
};

constexpr std::string decimal(std::size_t value) {
	char buffer[std::numeric_limits<std::size_t>::digits10 + 1];
	auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
	return std::string(buffer, result.ptr);
}

constexpr std::string format_diagnostic(const diagnostic &item) {
	std::string formatted = "line " + decimal(item.span.line) + ", column " + decimal(item.span.column) + ": ";
	if (!item.code.empty()) {
		formatted += "[" + item.code + "] ";
	}
	formatted += item.message;
	return formatted;
}

class diagnostic_error : public std::runtime_error {
public:
	constexpr explicit diagnostic_error(diagnostic item)
	    : std::runtime_error(format_diagnostic(item)), item_(std::move(item)) {
	}

	[[nodiscard]] constexpr const diagnostic &item() const noexcept {
		return item_;
	}

private:
	diagnostic item_;
};

class spec_error : public diagnostic_error {
public:
	constexpr spec_error(source_span span, std::string code, std::string message)
	    : diagnostic_error(diagnostic {.severity = diagnostic_severity::error,
	                                   .code = std::move(code),
	                                   .message = std::move(message),
	                                   .span = span}) {
	}

	constexpr spec_error(std::size_t line, std::size_t column, std::string message)
	    : spec_error(source_span {.line = line, .column = column}, "spec.parse", std::move(message)) {
	}

	[[nodiscard]] constexpr std::size_t line() const noexcept {
		return item().span.line;
	}
	[[nodiscard]] constexpr std::size_t column() const noexcept {
		return item().span.column;
	}
};

} // namespace warp::codegen

#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "warp/codegen/detail/diagnostics.hpp"

namespace warp::codegen::detail {
struct yaml_node {
	enum class kind {
		scalar,
		map,
		list,
	};

	kind type {kind::scalar};
	source_span key_span {};
	std::string scalar;
	std::vector<std::pair<std::string, yaml_node>> map_values;
	std::vector<yaml_node> list_values;
	std::size_t line {0};
	std::size_t column {0};
};

constexpr source_span span_of(const yaml_node &node) {
	return source_span {.line = node.line, .column = node.column};
}

constexpr bool is_space(char c) {
	return c == ' ' || (c >= '\t' && c <= '\r');
}

struct source_line {
	std::size_t line {0};
	std::size_t indent {0};
	std::string_view text;
};

constexpr std::string trim(std::string_view text) {
	std::size_t begin = 0;
	while (begin < text.size() && is_space(text[begin])) {
		++begin;
	}
	std::size_t end = text.size();
	while (end > begin && is_space(text[end - 1])) {
		--end;
	}
	return std::string(text.substr(begin, end - begin));
}

// An escaped quote in a double-quoted value does not end the value.
constexpr std::size_t find_unquoted(std::string_view text, char delimiter) {
	bool single_quoted = false;
	bool double_quoted = false;
	for (std::size_t index = 0; index < text.size(); ++index) {
		const char c = text[index];
		if (double_quoted && c == '\\' && index + 1 < text.size()) {
			++index;
			continue;
		}
		if (c == '\'' && !double_quoted) {
			single_quoted = !single_quoted;
		} else if (c == '"' && !single_quoted) {
			double_quoted = !double_quoted;
		} else if (c == delimiter && !single_quoted && !double_quoted) {
			return index;
		}
	}
	return std::string_view::npos;
}

constexpr std::vector<source_line> tokenize_lines(std::string_view yaml_text) {
	std::vector<source_line> lines;
	std::size_t line_number = 1;
	std::size_t start = 0;
	while (start <= yaml_text.size()) {
		const auto end = yaml_text.find('\n', start);
		auto raw = yaml_text.substr(start, end - start);

		if (!raw.empty() && raw.back() == '\r') {
			raw.remove_suffix(1);
		}

		const auto uncommented = raw.substr(0, find_unquoted(raw, '#'));
		if (!std::all_of(uncommented.begin(), uncommented.end(), is_space)) {
			std::size_t indent = 0;
			while (indent < uncommented.size() && uncommented[indent] == ' ') {
				++indent;
			}

			if (indent < uncommented.size() && uncommented[indent] == '\t') {
				throw spec_error(line_number, indent + 1, "tabs are not supported in YAML indentation");
			}
			if (lines.size() == 8192) {
				throw spec_error(line_number, indent + 1, "YAML exceeds 8192 nonblank lines");
			}
			lines.push_back(source_line {
			    .line = line_number,
			    .indent = indent,
			    .text = uncommented.substr(indent),
			});
		}

		if (end == std::string_view::npos) {
			break;
		}
		start = end + 1;
		++line_number;
	}
	return lines;
}

constexpr std::string parse_scalar_text(std::string_view raw) {
	auto text = trim(raw);
	if (text.size() >= 2 &&
	    ((text.front() == '"' && text.back() == '"') || (text.front() == '\'' && text.back() == '\''))) {
		text = text.substr(1, text.size() - 2);
	}
	return text;
}

constexpr bool has_key(const std::vector<std::pair<std::string, yaml_node>> &entries, std::string_view key) {
	return std::any_of(entries.begin(), entries.end(),
	                   [key](const auto &entry) { return std::string_view(entry.first) == key; });
}

constexpr void reject_duplicate_key(const std::vector<std::pair<std::string, yaml_node>> &entries, std::string_view key,
                                    source_span span) {
	if (has_key(entries, key)) {
		throw spec_error(span, "spec.duplicate_key", "duplicate key '" + std::string(key) + "'");
	}
}

class yaml_parser {
public:
	constexpr explicit yaml_parser(std::vector<source_line> lines) : lines_(std::move(lines)) {
	}

	[[nodiscard]] constexpr yaml_node parse_document() {
		if (lines_.empty()) {
			throw spec_error(1, 1, "empty YAML document");
		}
		std::size_t index = 0;
		auto document = parse_block(index, lines_[0].indent);
		if (index != lines_.size()) {
			throw spec_error(lines_[index].line, lines_[index].indent + 1, "unexpected trailing YAML content");
		}
		return document;
	}

private:
	[[nodiscard]] constexpr yaml_node parse_block(std::size_t &index, std::size_t indent) {
		if (index >= lines_.size()) {
			throw spec_error(lines_.back().line, lines_.back().indent + 1, "expected nested YAML block");
		}
		if (lines_[index].indent < indent) {
			throw spec_error(lines_[index].line, lines_[index].indent + 1, "invalid indentation");
		}
		if (++depth_ > 64) {
			throw spec_error(lines_[index].line, indent + 1, "YAML nesting exceeds 64 blocks");
		}

		const auto text = lines_[index].text;
		auto block = text == "-" || text.starts_with("- ") ? parse_list(index, indent) : parse_map(index, indent);
		--depth_;
		return block;
	}

	// A mapping may start directly on a line or after the "- " of a list item.
	constexpr void parse_entry(yaml_node &map, std::size_t &index, const source_line &line, std::size_t offset,
	                           std::size_t separator) {
		const source_span key_span {line.line, line.indent + offset + 1};
		auto key = trim(line.text.substr(offset, separator));
		if (key.empty()) {
			throw spec_error(line.line, key_span.column, "mapping key cannot be empty");
		}
		reject_duplicate_key(map.map_values, key, key_span);
		const auto remainder = trim(line.text.substr(offset + separator + 1));
		yaml_node value;
		if (!remainder.empty()) {
			value.scalar = parse_scalar_text(remainder);
			value.line = line.line;
			value.column = key_span.column + separator + 1;
		} else {
			if (index == lines_.size() || lines_[index].indent <= line.indent) {
				throw spec_error(line.line, key_span.column + separator,
				                 "expected nested block after mapping key '" + key + "'");
			}
			value = parse_block(index, lines_[index].indent);
		}
		value.key_span = key_span;
		map.map_values.emplace_back(std::move(key), std::move(value));
	}

	[[nodiscard]] constexpr yaml_node parse_map(std::size_t &index, std::size_t indent) {
		yaml_node node {.type = yaml_node::kind::map, .line = lines_[index].line, .column = indent + 1};
		while (index < lines_.size()) {
			const auto &line = lines_[index];
			if (line.indent < indent) {
				break;
			}

			if (line.indent > indent) {
				throw spec_error(line.line, line.indent + 1, "unexpected indentation inside mapping");
			}

			if (line.text.rfind("- ", 0) == 0 || line.text == "-") {
				throw spec_error(line.line, line.indent + 1, "list item cannot appear at mapping scope");
			}

			const auto separator = find_unquoted(line.text, ':');
			if (separator == std::string_view::npos) {
				throw spec_error(line.line, line.indent + 1, "expected 'key: value' mapping entry");
			}

			++index;
			parse_entry(node, index, line, 0, separator);
		}
		return node;
	}

	[[nodiscard]] constexpr yaml_node parse_list(std::size_t &index, std::size_t indent) {
		yaml_node node {.type = yaml_node::kind::list, .line = lines_[index].line, .column = indent + 1};
		while (index < lines_.size()) {
			const auto &line = lines_[index];
			if (line.indent < indent) {
				break;
			}

			if (line.indent > indent) {
				throw spec_error(line.line, line.indent + 1, "unexpected indentation inside list");
			}

			if (!(line.text == "-" || line.text.starts_with("- "))) {
				break;
			}

			const auto remainder = line.text == "-" ? std::string_view {} : line.text.substr(2);
			++index;

			if (remainder.empty()) {
				// A bare "-" means this list element's value is the following indented block.
				if (index == lines_.size() || lines_[index].indent <= indent) {
					throw spec_error(line.line, line.indent + 1, "expected nested block after list item");
				}
				node.list_values.push_back(parse_block(index, lines_[index].indent));
				continue;
			}

			const auto separator = find_unquoted(remainder, ':');

			if (separator == std::string_view::npos) {
				node.list_values.push_back(yaml_node {
				    .type = yaml_node::kind::scalar,
				    .scalar = parse_scalar_text(remainder),
				    .line = line.line,
				    .column = indent + 3,
				});
				continue;
			}

			yaml_node item {.type = yaml_node::kind::map, .line = line.line, .column = indent + 1};
			parse_entry(item, index, line, 2, separator);
			if (index < lines_.size() && lines_[index].indent > indent) {
				auto continuation = parse_map(index, lines_[index].indent);

				for (auto &entry : continuation.map_values) {
					reject_duplicate_key(item.map_values, entry.first, entry.second.key_span);
					item.map_values.push_back(std::move(entry));
				}
			}

			node.list_values.push_back(std::move(item));
		}
		return node;
	}

	std::size_t depth_ {};
	std::vector<source_line> lines_;
};

constexpr yaml_node parse_yaml_document(std::string_view yaml_text) {
	yaml_parser parser(tokenize_lines(yaml_text));
	return parser.parse_document();
}

} // namespace warp::codegen::detail

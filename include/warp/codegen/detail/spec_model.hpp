#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "warp/codegen/detail/diagnostics.hpp"
#include "warp/codegen/parameter_location.hpp"

namespace warp::codegen {

enum class value_kind {
	string_value,
	int64_value,
	double_value,
	bool_value,
	object_value,
	array_value,
	enum_value,
};

[[nodiscard]] constexpr std::string_view to_string(value_kind kind) noexcept {
	switch (kind) {
	case value_kind::string_value:
		return "string";
	case value_kind::int64_value:
		return "int64";
	case value_kind::double_value:
		return "double";
	case value_kind::bool_value:
		return "bool";
	case value_kind::object_value:
		return "object";
	case value_kind::array_value:
		return "array";
	case value_kind::enum_value:
		return "enum";
	}
	return "unknown";
}

[[nodiscard]] constexpr bool is_primitive(value_kind kind) noexcept {
	return kind == value_kind::string_value || kind == value_kind::int64_value || kind == value_kind::double_value ||
	       kind == value_kind::bool_value;
}

using numeric_validation_value = std::variant<std::int64_t, double>;

struct validation_rule_spec {
	std::optional<numeric_validation_value> min;
	source_span min_span {};
	std::optional<numeric_validation_value> max;
	source_span max_span {};
	std::optional<std::size_t> min_length;
	source_span min_length_span {};
	std::optional<std::size_t> max_length;
	source_span max_length_span {};

	[[nodiscard]] bool empty() const noexcept;
};

struct schema;

struct schema_field {
	source_span span {};
	std::string name;
	schema *value {nullptr};
	bool required {true};
};

struct enum_value_spec {
	source_span span {};
	std::string wire_name;
};

struct schema {
	source_span span {};
	value_kind kind {value_kind::object_value};
	bool nullable {false};
	std::string name;
	std::string reference;
	source_span reference_span {};
	std::vector<std::unique_ptr<schema>> owned_children;
	std::vector<schema_field> fields;
	std::vector<enum_value_spec> values;
	schema *element_type {nullptr};
	validation_rule_spec validation;

	schema() = default;
	constexpr explicit schema(value_kind value) : kind(value) {
	}

	schema(const schema &other);
	schema &operator=(const schema &other);
	schema(schema &&) noexcept = default;
	schema &operator=(schema &&) noexcept = default;

	[[nodiscard]] static schema string(bool nullable = false);
	[[nodiscard]] static schema int64(bool nullable = false);
	[[nodiscard]] static schema number(bool nullable = false);
	[[nodiscard]] static schema boolean(bool nullable = false);
	[[nodiscard]] static schema object(std::string name = {}, bool nullable = false);
	[[nodiscard]] static schema array(schema element_type, std::string name = {}, bool nullable = false);

	constexpr schema &append_field(source_span field_span, std::string field_name, schema field_schema,
	                               bool required = true) {
		auto child = std::make_unique<schema>(std::move(field_schema));
		schema *field_ptr = child.get();
		owned_children.push_back(std::move(child));
		fields.push_back(
		    schema_field {.span = field_span, .name = std::move(field_name), .value = field_ptr, .required = required});
		return *this;
	}
	schema &append_field(std::string field_name, schema field_schema, bool required = true);
	constexpr schema &set_element(source_span element_span, schema element_schema) {
		auto child = std::make_unique<schema>(std::move(element_schema));
		child->span = element_span;
		element_type = child.get();
		owned_children.push_back(std::move(child));
		return *this;
	}
	schema &set_element(schema element_schema);
};

[[nodiscard]] std::string_view to_string(parameter_location location) noexcept;

enum class http_method {
	get,
	post,
	put,
	patch,
	delete_,
};

[[nodiscard]] constexpr std::string_view to_string(http_method method) noexcept {
	switch (method) {
	case http_method::get:
		return "GET";
	case http_method::post:
		return "POST";
	case http_method::put:
		return "PUT";
	case http_method::patch:
		return "PATCH";
	case http_method::delete_:
		return "DELETE";
	}
	return "UNKNOWN";
}

struct parameter_spec {
	source_span span {};
	std::string name;
	parameter_location location {parameter_location::query};
	value_kind kind {value_kind::string_value};
	bool required {false};
	validation_rule_spec validation;
};

struct request_spec {
	source_span span {};
	std::vector<parameter_spec> parameters;
	std::optional<schema> body;
};

struct response_spec {
	source_span span {};
	source_span status_span {};
	int status_code {200};
	std::optional<schema> body;
};

struct endpoint_spec {
	source_span span {};
	source_span name_span {};
	source_span method_span {};
	source_span path_span {};
	std::string name;
	http_method method {http_method::get};
	bool async {};
	std::string path;
	request_spec request;
	response_spec response;
};

struct resource_spec {
	source_span span {};
	source_span name_span {};
	std::string name;
	std::vector<endpoint_spec> endpoints;
};

struct api_spec {
	source_span span {};
	source_span namespace_span {};
	std::string cpp_namespace {"generated"};
	std::vector<resource_spec> resources;
	std::vector<schema> schemas;
};

using field_ast = schema_field;
using schema_ast = schema;
using parameter_ast = parameter_spec;
using request_ast = request_spec;
using response_ast = response_spec;
using endpoint_ast = endpoint_spec;
using resource_ast = resource_spec;
using spec_ast = api_spec;

} // namespace warp::codegen

#pragma once

#include <cstdint>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "warp/codegen/detail/spec_model.hpp"
#include "warp/server/router/detail/compiled_query_constraint.hpp"
#include "warp/server/router/detail/route_pattern.hpp"

namespace warp::codegen {

enum class http_body_mode {
	forbidden,
	optional,
	required,
};

struct validation_rules {
	std::optional<numeric_validation_value> min;
	std::optional<numeric_validation_value> max;
	std::optional<std::size_t> min_length;
	std::optional<std::size_t> max_length;
};

struct schema_type {
	using kind = value_kind;
	kind type {kind::string_value};
	std::string object_name;
	std::unique_ptr<schema_type> element_type;
	validation_rules validation;

	schema_type() = default;
	constexpr explicit schema_type(kind value) : type(value) {
	}
	constexpr schema_type(const schema_type &other)
	    : type(other.type), object_name(other.object_name), validation(other.validation) {
		if (other.element_type)
			element_type = std::make_unique<schema_type>(*other.element_type);
	}
	schema_type &operator=(const schema_type &other);
	schema_type(schema_type &&) noexcept = default;
	schema_type &operator=(schema_type &&) noexcept = default;
};

struct field_model {
	source_span span {};
	std::string json_name;
	std::string member_name;
	schema_type type;
	bool required {true};
};

struct object_schema_model {
	source_span span {};
	std::string name;
	std::vector<field_model> fields;
};

struct enum_value_model {
	std::string wire_name;
	std::string member_name;
};

struct enum_schema_model {
	source_span span {};
	std::string name;
	std::vector<enum_value_model> values;
};

struct parameter_model {
	source_span span {};
	std::string source_name;
	std::string member_name;
	parameter_location location {parameter_location::query};
	schema_type type;
	bool required {true};
};

struct request_model {
	source_span span {};
	std::string name;
	std::optional<schema_type> body_type;
	std::vector<parameter_model> parameters;
	http_body_mode body_mode {http_body_mode::forbidden};
};

struct response_model {
	source_span span {};
	source_span status_span {};
	int status_code {200};
	std::optional<schema_type> body_type;
	http_body_mode body_mode {http_body_mode::forbidden};
};

struct query_route_model {
	source_span span {};
	std::string spec_name;
	std::vector<warp::http::compiled_query_constraint> constraints;
};

struct endpoint_model {
	source_span span {};
	source_span name_span {};
	std::string resource_name;
	std::string endpoint_name;
	std::string endpoint_spec_name;
	std::string request_contract_name;
	std::string result_name;
	std::string handler_name;
	http_method method {http_method::get};
	bool async {};
	std::string path;
	warp::http::route_pattern route;
	request_model request;
	response_model response;
	std::optional<query_route_model> query_route;
	std::size_t route_group_index {};
};

struct route_group_model {
	http_method method {http_method::get};
	std::string path;
	std::vector<std::size_t> endpoint_indices;
	std::vector<std::size_t> query_route_endpoint_indices;
	std::optional<std::size_t> fallback_endpoint_index;
	std::vector<std::string> routing_query_parameters;
};

struct resource_model {
	source_span span {};
	std::string name;
	std::string interface_name;
	std::string routes_class_name;
	std::vector<endpoint_model> endpoints;
	std::vector<route_group_model> route_groups;
};

struct api_model {
	std::string cpp_namespace;
	std::vector<object_schema_model> schemas;
	std::vector<resource_model> resources;
	std::vector<enum_schema_model> enums;

	[[nodiscard]] const object_schema_model *find_schema(std::string_view name) const;
};

using ApiModel = api_model;

} // namespace warp::codegen

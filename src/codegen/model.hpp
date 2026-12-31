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
#include "server/router/compiled_route.hpp"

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

	[[nodiscard]] bool empty() const noexcept;
};

struct schema_type {
	enum class kind {
		string_value,
		int64_value,
		double_value,
		bool_value,
		object_value,
		array_value,
	};

	kind type {kind::string_value};
	std::string object_name;
	std::unique_ptr<schema_type> element_type;

	schema_type() = default;
	explicit schema_type(kind value) : type(value) {
	}
	schema_type(const schema_type &other);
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
	validation_rules validation;
};

struct object_schema_model {
	source_span span {};
	std::string name;
	std::vector<field_model> fields;
};

struct parameter_model {
	source_span span {};
	std::string source_name;
	std::string member_name;
	parameter_location location {parameter_location::query};
	schema_type type;
	bool required {true};
	validation_rules validation;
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
	std::string resource_name;
	std::string endpoint_name;
	std::string endpoint_spec_name;
	std::string request_contract_name;
	std::string result_name;
	std::string handler_name;
	http_method method {http_method::get};
	std::string path;
	warp::http::route_pattern route;
	request_model request;
	response_model response;
	std::optional<query_route_model> query_route;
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
	std::string routes_class_name;
	std::vector<endpoint_model> endpoints;
	std::vector<route_group_model> route_groups;
};

struct api_model {
	std::string cpp_namespace;
	std::vector<object_schema_model> schemas;
	std::vector<resource_model> resources;

	[[nodiscard]] const object_schema_model *find_schema(std::string_view name) const;
};

using ApiModel = api_model;

[[nodiscard]] api_model build_api_model(const spec_ast &spec, std::string_view namespace_override = {});

} // namespace warp::codegen

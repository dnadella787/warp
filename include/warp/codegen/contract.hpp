#pragma once

#include "warp/codegen/embedded_yaml.hpp"
#include "warp/codegen/detail/model_builder.hpp"

#include <meta>

namespace warp::codegen {

// define_static_array requires structural elements. Keep the pointer and extent
// public and point exclusively at compiler-owned storage, even for nested lists.
template <typename T>
struct contract_list {
	const T *data {};
	std::size_t count {};

	consteval explicit contract_list(const std::vector<T> &values)
	    : data(std::define_static_array(values).data()), count(values.size()) {
	}

	constexpr auto begin() const {
		return data;
	}
	constexpr auto end() const {
		return data + count;
	}
	constexpr std::size_t size() const {
		return count;
	}
	constexpr const T &operator[](std::size_t i) const {
		return data[i];
	}
};

struct contract_text {
	const char *data;
	std::size_t size;

	consteval explicit contract_text(std::string_view text) : data(std::define_static_string(text)), size(text.size()) {
	}
	constexpr operator std::string_view() const {
		return {data, size};
	}
	constexpr bool operator==(std::string_view other) const {
		return std::string_view(*this) == other;
	}
};

template <typename T>
struct contract_bounds {
	const T *min {};
	const T *max {};
};

struct contract_type {
	schema_type::kind kind;
	contract_text object_name;
	const contract_type *element {};
	contract_bounds<std::int64_t> integer;
	contract_bounds<double> number;
	contract_bounds<std::size_t> length;

	consteval explicit contract_type(const schema_type &type) : kind(type.type), object_name(type.object_name) {
		if (type.element_type)
			element = std::define_static_object(contract_type(*type.element_type));
		const auto &rules = type.validation;
		if (kind == schema_type::kind::int64_value) {
			if (rules.min)
				integer.min = std::define_static_object(std::get<std::int64_t>(*rules.min));
			if (rules.max)
				integer.max = std::define_static_object(std::get<std::int64_t>(*rules.max));
		} else if (kind == schema_type::kind::double_value) {
			if (rules.min)
				number.min = std::define_static_object(std::get<double>(*rules.min));
			if (rules.max)
				number.max = std::define_static_object(std::get<double>(*rules.max));
		}
		if (rules.min_length)
			length.min = std::define_static_object(*rules.min_length);
		if (rules.max_length)
			length.max = std::define_static_object(*rules.max_length);
	}
};

struct contract_field {
	source_span span;
	contract_text wire_name;
	contract_text member_name;
	contract_type type;
	bool required;
};

struct contract_object {
	source_span span;
	contract_text name;
	contract_list<contract_field> fields;
};

struct contract_parameter : contract_field {
	parameter_location location;
};

struct contract_query {
	contract_text name;
	http::query_constraint_presence presence;
	contract_text exact_value;
};

struct contract_operation {
	source_span span;
	contract_text resource_name;
	contract_text name;
	contract_text handler_name;
	http_method method;
	bool async;
	contract_text path;
	contract_list<contract_query> constraints;
	contract_list<contract_parameter> parameters;
	http_body_mode request_mode;
	const contract_type *request_body;
	int status;
	http_body_mode response_mode;
	const contract_type *response_body;
};

struct api_contract {
	std::string_view cpp_namespace;
	contract_list<contract_object> schemas;
	contract_list<contract_operation> operations;

	[[nodiscard]] consteval const contract_operation &operation(std::string_view name) const {
		return lookup({}, name);
	}
	[[nodiscard]] consteval const contract_operation &operation(std::string_view resource,
	                                                            std::string_view name) const {
		return lookup(resource, name);
	}

private:
	consteval const contract_operation &lookup(std::optional<std::string_view> resource, std::string_view name) const {
		const contract_operation *match = nullptr;
		for (const auto &op : operations) {
			if (op.name != name || (resource && op.resource_name != *resource))
				continue;
			if (match) {
				detail::fail(op.span, "model.ambiguous_operation",
				             "operation '" + std::string(name) +
				                 "' appears in multiple resources, qualify it with the resource name");
			}
			match = &op;
		}
		if (!match)
			throw std::invalid_argument("unknown operation '" + std::string(name) + "'");
		return *match;
	}
};

[[nodiscard]] consteval api_contract normalize_embedded_yaml(std::span<const unsigned char> bytes) {
	const auto model = build_api_model(parse_embedded_yaml(bytes));
	// define_aggregate can synthesize members, but cannot declare named enumerators.
	if (!model.enums.empty())
		detail::fail(model.enums.front().span, "model.embedded_enum",
		             "enum schemas require build-time generation with warp_generate_stubs or warp_codegen");
	std::vector<contract_object> schemas;
	std::vector<contract_operation> operations;
	for (const auto &schema : model.schemas) {
		std::vector<contract_field> fields;
		for (const auto &field : schema.fields) {
			fields.push_back({field.span, contract_text(field.json_name), contract_text(field.member_name),
			                  contract_type(field.type), field.required});
		}
		schemas.push_back({schema.span, contract_text(schema.name), contract_list(fields)});
	}
	for (const auto &resource : model.resources) {
		for (const auto &op : resource.endpoints) {
			std::vector<contract_parameter> parameters;
			for (const auto &p : op.request.parameters) {
				parameters.push_back({{p.span, contract_text(p.source_name), contract_text(p.member_name),
				                       contract_type(p.type), p.required},
				                      p.location});
			}
			std::vector<contract_query> constraints;
			if (op.query_route) {
				const auto &group = resource.route_groups[op.route_group_index];
				for (const auto &q : detail::effective_query_route_constraints(*op.query_route, group)) {
					constraints.push_back(
					    {contract_text(q.name), q.presence, contract_text(q.exact_value.value_or(""))});
				}
			}
			operations.push_back(contract_operation {
			    .span = op.name_span,
			    .resource_name = contract_text(resource.name),
			    .name = contract_text(op.endpoint_name),
			    .handler_name = contract_text(op.handler_name),
			    .method = op.method,
			    .async = op.async,
			    .path = contract_text(op.path),
			    .constraints = contract_list(constraints),
			    .parameters = contract_list(parameters),
			    .request_mode = op.request.body_mode,
			    .request_body =
			        op.request.body_type ? std::define_static_object(contract_type(*op.request.body_type)) : nullptr,
			    .status = op.response.status_code,
			    .response_mode = op.response.body_mode,
			    .response_body = op.response.body_type
			                         ? std::define_static_object(contract_type(*op.response.body_type))
			                         : nullptr});
		}
	}
	return {std::define_static_string(model.cpp_namespace), contract_list(schemas), contract_list(operations)};
}

} // namespace warp::codegen

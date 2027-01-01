#pragma once

#include "warp/codegen/detail/model.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>
#include <flat_map>
#include <flat_set>
#include <utility>

#include "warp/codegen/detail/model_diagnostics.hpp"
#include "warp/codegen/detail/query_route_analyzer.hpp"
#include "warp/codegen/detail/validation_rule_normalizer.hpp"

namespace warp::codegen {

namespace detail {
constexpr bool ascii_letter(char c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
constexpr bool ascii_digit(char c) {
	return c >= '0' && c <= '9';
}

constexpr bool is_cpp_keyword(std::string_view value) {
	static constexpr std::string_view keywords[] {"alignas",       "alignof",     "and",
	                                              "and_eq",        "asm",         "auto",
	                                              "bitand",        "bitor",       "bool",
	                                              "break",         "case",        "catch",
	                                              "char",          "char8_t",     "char16_t",
	                                              "char32_t",      "class",       "compl",
	                                              "concept",       "const",       "consteval",
	                                              "constexpr",     "constinit",   "const_cast",
	                                              "continue",      "co_await",    "co_return",
	                                              "co_yield",      "decltype",    "default",
	                                              "delete",        "do",          "double",
	                                              "dynamic_cast",  "else",        "enum",
	                                              "explicit",      "export",      "extern",
	                                              "false",         "float",       "for",
	                                              "friend",        "goto",        "if",
	                                              "inline",        "int",         "long",
	                                              "mutable",       "namespace",   "new",
	                                              "noexcept",      "not",         "not_eq",
	                                              "nullptr",       "operator",    "or",
	                                              "or_eq",         "private",     "protected",
	                                              "public",        "register",    "reinterpret_cast",
	                                              "requires",      "return",      "short",
	                                              "signed",        "sizeof",      "static",
	                                              "static_assert", "static_cast", "struct",
	                                              "switch",        "template",    "this",
	                                              "thread_local",  "throw",       "true",
	                                              "try",           "typedef",     "typeid",
	                                              "typename",      "union",       "unsigned",
	                                              "using",         "virtual",     "void",
	                                              "volatile",      "wchar_t",     "while",
	                                              "xor",           "xor_eq",      "contract_assert"};
	return std::ranges::contains(keywords, value);
}

constexpr bool is_valid_cpp_identifier(std::string_view value) {
	if (value.empty()) {
		return false;
	}
	if (!ascii_letter(value.front()) && value.front() != '_') {
		return false;
	}
	for (char c : value) {
		if (!ascii_letter(c) && !ascii_digit(c) && c != '_') {
			return false;
		}
	}
	return !is_cpp_keyword(value);
}

constexpr bool is_valid_cpp_namespace(std::string_view value) {
	// A C++ namespace definition must be a '::'-separated sequence of identifiers,
	// without a leading/trailing '::', and without whitespace.
	if (value.empty()) {
		return false;
	}

	std::size_t start = 0;
	while (start < value.size()) {
		const auto next = value.find("::", start);
		const auto part = value.substr(start, next == std::string_view::npos ? value.size() - start : next - start);
		if (!is_valid_cpp_identifier(part)) {
			return false;
		}
		if (next == std::string_view::npos) {
			break;
		}
		start = next + 2;
		if (start >= value.size()) {
			return false; // trailing ::
		}
	}
	return true;
}

constexpr bool request_method_forbids_body(http_method method) noexcept {
	switch (method) {
	case http_method::get:
	case http_method::delete_:
		return true;
	case http_method::post:
	case http_method::put:
	case http_method::patch:
		return false;
	}
	return true;
}

constexpr std::string canonical_identifier(std::string_view value, std::string_view fallback = "value") {
	std::string out;

	for (char c : value) {
		if (!ascii_letter(c) && !ascii_digit(c)) {
			if (!out.empty() && out.back() != '_') {
				out.push_back('_');
			}
			continue;
		}
		if (c >= 'A' && c <= 'Z' && !out.empty() && out.back() != '_') {
			out.push_back('_');
		}
		out.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
	}

	if (!out.empty() && out.back() == '_') {
		out.pop_back();
	}

	if (out.empty()) {
		out = std::string(fallback);
	}
	if (ascii_digit(out.front())) {
		out.insert(0, "n_");
	}
	if (is_cpp_keyword(out)) {
		out.push_back('_');
	}
	return out;
}

constexpr bool status_forbids_body(int status_code) {
	return (status_code >= 100 && status_code < 200) || status_code == 204 || status_code == 205 || status_code == 304;
}

class local_symbol_table {
public:
	constexpr std::string canonical(std::string_view raw_name, source_span span, std::string_view scope_description) {
		const auto value = canonical_identifier(raw_name);
		if (!symbols_.emplace(value).second) {
			fail(span, "model.symbol_collision",
			     std::string(scope_description) + " contains a colliding symbol '" + value + "'");
		}
		return value;
	}

private:
	std::flat_set<std::string> symbols_;
};

struct reserved_route_identity {
	std::string resource_name;
	std::string path;
};

struct model_builder {
	api_model model;
	std::flat_set<std::string> global_symbols;
	std::flat_map<std::string, reserved_route_identity> route_identities;

	struct resolved_schema {
		schema_type type;
		std::size_t height {1};
	};
	struct named_schema {
		const schema *definition;
		std::optional<resolved_schema> resolved;
		bool resolving {};
	};
	std::flat_map<std::string_view, named_schema> declarations;

	[[nodiscard]] constexpr std::string reserve_public_type(std::string_view raw_name, source_span span,
	                                                        std::string_view description) {
		const auto canonical = canonical_identifier(raw_name, "generated_type");
		if (!global_symbols.emplace(canonical).second) {
			fail(span, "model.symbol_collision",
			     "symbol collision for '" + canonical + "' while defining " + std::string(description));
		}
		return canonical;
	}

	constexpr void reserve_route_identity(std::string_view resource_name, http_method method,
	                                      const warp::http::route_pattern &route, std::string_view path,
	                                      source_span span) {
		const auto key = std::string(to_string(method)) + " " + route.shape_key;
		const auto [it, inserted] = route_identities.emplace(
		    key, reserved_route_identity {.resource_name = std::string(resource_name), .path = std::string(path)});
		if (!inserted && (it->second.resource_name != resource_name || it->second.path != path)) {
			fail(span, "model.duplicate_route",
			     "duplicate route shape '" + route.shape_key + "' for method " + std::string(to_string(method)));
		}
	}

	constexpr const resolved_schema &resolve_schema(std::string_view name, source_span span, std::size_t depth) {
		auto it = declarations.find(name);
		if (it == declarations.end()) {
			fail(span, "model.unknown_reference", "unknown schema reference '" + std::string(name) + "'");
		}
		auto &entry = it->second;
		if (entry.resolving) {
			fail(span, "model.recursive_reference", "recursive schema reference '" + std::string(name) + "'");
		}
		if (!entry.resolved) {
			entry.resolving = true;
			entry.resolved = normalize_schema_type(*entry.definition, name, depth);
			entry.resolving = false;
		}
		return *entry.resolved;
	}

	[[nodiscard]] constexpr resolved_schema normalize_schema_type(const schema &input, std::string_view hint,
	                                                              std::size_t depth = 0,
	                                                              std::string_view field_name = {}) {
		// Flat declarations can bypass the YAML nesting limit. Count cached subtrees too,
		// so the limit is independent of declaration order.
		auto check_depth = [&](std::size_t height) {
			if (depth + height > 64)
				fail(input.span, "model.schema_depth", "schema nesting exceeds 64 levels");
		};
		check_depth(1);
		if (!input.reference.empty()) {
			const auto &target = resolve_schema(input.reference, input.reference_span, depth + 1);
			check_depth(target.height + 1);
			return {target.type, target.height + 1};
		}
		if (input.nullable) {
			fail(input.span, "model.nullable_unsupported", "nullable schemas are not supported");
		}
		resolved_schema result {schema_type(input.kind)};
		auto &type = result.type;
		type.validation = normalize_validation_rules(input.validation, input.kind, input.span,
		                                             field_name.empty() ? validation_subject("schema", hint)
		                                                                : validation_subject("field", field_name));
		const auto name = input.name.empty() ? hint : input.name;
		if (input.kind == value_kind::object_value) {
			type.object_name = normalize_object_schema(input, name, depth, result.height);
		} else if (input.kind == value_kind::enum_value) {
			type.object_name = normalize_enum_schema(input, name);
		} else if (input.kind == value_kind::array_value) {
			if (!input.element_type) {
				fail(input.span, "model.missing_array_item", "array schema is missing an item schema");
			}
			auto item = normalize_schema_type(*input.element_type, std::string(hint) + "_item", depth + 1);
			result.height += item.height;
			type.element_type = std::make_unique<schema_type>(std::move(item.type));
		}
		return result;
	}

	[[nodiscard]] constexpr std::string normalize_enum_schema(const schema &input, std::string_view hint) {
		if (input.values.empty()) {
			fail(input.span, "model.empty_enum", "enum schema must declare at least one value");
		}
		// GNU mode and the generated header's dependencies define these as object-like macros.
		// Escape after canonicalization so strict and GNU consumers see identical identifiers.
		auto enum_identifier = [](std::string name) {
			if (name == "linux" || name == "unix" || name == "errno" || name == "math_errhandling")
				name += '_';
			return name;
		};
		enum_schema_model result;
		result.span = input.span;
		result.name = enum_identifier(reserve_public_type(hint, input.span, "enum"));
		local_symbol_table symbols;
		std::flat_set<std::string_view> wire_names;
		for (const auto &[span, wire_name] : input.values) {
			if (wire_name.empty() || wire_name.contains('\0')) {
				fail(span, "model.invalid_enum_value", "enum value cannot be empty or contain a null byte");
			}
			if (!wire_names.insert(wire_name).second) {
				fail(span, "model.duplicate_enum_value",
				     "duplicate wire value '" + wire_name + "' in enum '" + result.name + "'");
			}
			auto member = symbols.canonical(wire_name, span, "enum '" + result.name + "'");
			result.values.push_back({wire_name, enum_identifier(std::move(member))});
		}
		model.enums.push_back(std::move(result));
		return model.enums.back().name;
	}

	[[nodiscard]] constexpr std::string normalize_object_schema(const schema &input, std::string_view hint,
	                                                            std::size_t depth, std::size_t &height) {
		object_schema_model object;
		object.span = input.span;
		object.name = reserve_public_type(hint, input.span, "schema");

		local_symbol_table member_symbols;
		std::flat_set<std::string_view> wire_names;
		for (const auto &field : input.fields) {
			if (!wire_names.insert(field.name).second) {
				fail(field.span, "model.duplicate_field",
				     "duplicate wire name '" + field.name + "' in schema '" + object.name + "'");
			}
			if (field.value == nullptr) {
				fail(field.span, "model.missing_field_schema", "field '" + field.name + "' is missing a schema");
			}
			auto member = member_symbols.canonical(field.name, field.span, "schema '" + object.name + "'");
			auto child = normalize_schema_type(*field.value, object.name + "_" + field.name, depth + 1, field.name);
			height = std::max(height, child.height + 1);
			object.fields.push_back(field_model {
			    .span = field.span,
			    .json_name = field.name,
			    .member_name = std::move(member),
			    .type = std::move(child.type),
			    .required = field.required,
			});
		}

		model.schemas.push_back(std::move(object));
		return model.schemas.back().name;
	}

	[[nodiscard]] constexpr request_model build_request_model(const endpoint_spec &endpoint,
	                                                          const std::string &request_name,
	                                                          const warp::http::route_pattern &route) {
		request_model request;
		request.span = endpoint.request.span;
		request.name = request_name;
		request.body_mode = endpoint.request.body.has_value() ? http_body_mode::required : http_body_mode::forbidden;

		local_symbol_table member_symbols;
		if (endpoint.request.body.has_value()) {
			if (request_method_forbids_body(endpoint.method)) {
				fail(endpoint.request.body->span, "model.request_body_forbidden",
				     "request body is not allowed for " + std::string(to_string(endpoint.method)) + " endpoints");
			}
			member_symbols.canonical("body", endpoint.request.body->span, "request '" + request_name + "'");
		}

		std::flat_map<std::string_view, source_span> declared_path_parameters;
		for (const auto &parameter : endpoint.request.parameters) {
			if (!is_primitive(parameter.kind)) {
				fail(parameter.span, "model.invalid_parameter_kind", "request parameters must be primitive scalars");
			}
			if (parameter.location == parameter_location::query &&
			    http::detail::validate_query_constraint_name(parameter.name) !=
			        http::detail::query_constraint_name_error::none) {
				fail(parameter.span, "model.invalid_query_name",
				     "invalid query parameter name '" + parameter.name + "'");
			}
			if (parameter.location == parameter_location::path && !parameter.required) {
				fail(parameter.span, "model.optional_path_parameter", "path parameters cannot be optional");
			}
			if (parameter.location == parameter_location::path) {
				if (!declared_path_parameters.emplace(parameter.name, parameter.span).second) {
					fail(parameter.span, "model.duplicate_path_parameter",
					     "duplicate path parameter declaration '" + parameter.name + "'");
				}
			}
			schema_type type(parameter.kind);
			type.validation = normalize_validation_rules(parameter.validation, parameter.kind, parameter.span,
			                                             validation_subject("parameter", parameter.name));
			request.parameters.push_back(parameter_model {
			    .span = parameter.span,
			    .source_name = parameter.name,
			    .member_name =
			        member_symbols.canonical(parameter.name, parameter.span, "request '" + request_name + "'"),
			    .location = parameter.location,
			    .type = std::move(type),
			    .required = parameter.required,
			});
		}

		for (const auto &segment : route.segments) {
			if (segment.kind == warp::http::route_segment_kind::parameter) {
				if (declared_path_parameters.erase(segment.text) == 0) {
					fail(endpoint.path_span, "model.missing_path_parameter",
					     "route path parameter '" + segment.text + "' is missing from the request parameter list");
				}
			}
		}
		if (!declared_path_parameters.empty()) {
			const auto &[name, span] = *declared_path_parameters.begin();
			fail(span, "model.unused_path_parameter",
			     "path parameter '" + std::string(name) + "' is declared but not present in route path");
		}

		if (endpoint.request.body.has_value()) {
			request.body_type = normalize_schema_type(*endpoint.request.body, request_name + "_body").type;
		}
		return request;
	}

	[[nodiscard]] constexpr response_model build_response_model(const endpoint_spec &endpoint,
	                                                            const std::string &response_name) {
		if (endpoint.response.status_code < 100 || endpoint.response.status_code > 599) {
			fail(endpoint.response.status_span.line == 0 ? endpoint.response.span : endpoint.response.status_span,
			     "model.invalid_status", "response status code must be in the range [100, 599]");
		}

		response_model response;
		response.span = endpoint.response.span;
		response.status_span = endpoint.response.status_span;
		response.status_code = endpoint.response.status_code;
		response.body_mode = endpoint.response.body.has_value() ? http_body_mode::required : http_body_mode::forbidden;

		if (status_forbids_body(response.status_code) && endpoint.response.body.has_value()) {
			fail(endpoint.response.status_span.line == 0 ? endpoint.response.span : endpoint.response.status_span,
			     "model.status_body_forbidden",
			     "response status " + decimal(response.status_code) + " must not declare a body");
		}

		if (endpoint.response.body.has_value()) {
			response.body_type = normalize_schema_type(*endpoint.response.body, response_name + "_body").type;
		}
		return response;
	}

	constexpr resource_model build_resource_model(const resource_spec &resource) {
		resource_model resource_model;
		resource_model.span = resource.span;
		resource_model.name = resource.name;
		resource_model.interface_name = canonical_identifier(resource.name + "_resource");
		resource_model.routes_class_name =
		    reserve_public_type(resource.name + "_api_routes", resource.name_span, "resource routes");

		local_symbol_table handler_symbols;
		std::flat_map<std::string, std::size_t> route_group_indices;
		for (const auto &endpoint : resource.endpoints) {
			warp::http::route_pattern route;
			try {
				route = warp::http::parse_route_pattern(endpoint.path);
			} catch (const std::invalid_argument &ex) {
				fail(endpoint.path_span, "model.invalid_route", ex.what());
			}
			reserve_route_identity(resource.name, endpoint.method, route, endpoint.path, endpoint.path_span);

			endpoint_model endpoint_model;
			endpoint_model.span = endpoint.span;
			endpoint_model.name_span = validation_span_or(endpoint.name_span, endpoint.span);
			endpoint_model.resource_name = resource.name;
			endpoint_model.endpoint_name = endpoint.name;
			endpoint_model.method = endpoint.method;
			endpoint_model.async = endpoint.async;
			endpoint_model.path = endpoint.path;
			endpoint_model.route = std::move(route);

			endpoint_model.handler_name =
			    handler_symbols.canonical(endpoint.name, endpoint_model.name_span, "resource '" + resource.name + "'");
			const auto prefix = resource.name + "_" + endpoint.name;
			endpoint_model.endpoint_spec_name =
			    reserve_public_type(prefix + "_endpoint_spec", endpoint.span, "endpoint spec");
			const auto request_name = reserve_public_type(prefix + "_request", endpoint.span, "request type");
			endpoint_model.request_contract_name =
			    reserve_public_type(prefix + "_request_contract", endpoint.span, "request contract");
			endpoint_model.result_name = reserve_public_type(prefix + "_response", endpoint.span, "response contract");
			endpoint_model.request = build_request_model(endpoint, request_name, endpoint_model.route);
			endpoint_model.response = build_response_model(endpoint, endpoint_model.result_name);
			endpoint_model.query_route = build_query_route(
			    endpoint_model.request, reserve_public_type(prefix + "_query_route", endpoint.span, "query route spec"),
			    endpoint.span);

			const auto endpoint_index = resource_model.endpoints.size();
			resource_model.endpoints.push_back(std::move(endpoint_model));

			const auto group_key = std::string(to_string(endpoint.method)) + " " + resource_model.endpoints.back().path;
			auto [group_it, inserted] = route_group_indices.emplace(group_key, resource_model.route_groups.size());
			if (inserted) {
				resource_model.route_groups.push_back(route_group_model {
				    .method = resource_model.endpoints.back().method,
				    .path = resource_model.endpoints.back().path,
				});
			}
			resource_model.endpoints.back().route_group_index = group_it->second;
			resource_model.route_groups.at(group_it->second).endpoint_indices.push_back(endpoint_index);
		}

		for (auto &group : resource_model.route_groups) {
			validate_route_group(resource_model, group);
		}

		return resource_model;
	}
};

} // namespace detail

[[nodiscard]] constexpr api_model build_api_model(const spec_ast &spec, std::string_view namespace_override = {}) {
	using detail::fail;
	detail::model_builder builder;
	// use spec namespace if not provided via cli flag, otherwise its a spec error
	builder.model.cpp_namespace = namespace_override.empty() ? spec.cpp_namespace : std::string(namespace_override);
	if (builder.model.cpp_namespace.empty()) {
		fail(spec.namespace_span.line == 0 ? spec.span : spec.namespace_span, "model.invalid_namespace",
		     "C++ namespace cannot be empty");
	}

	if (!detail::is_valid_cpp_namespace(builder.model.cpp_namespace)) {
		fail(spec.namespace_span.line == 0 ? spec.span : spec.namespace_span, "model.invalid_namespace",
		     "C++ namespace must be a '::'-separated list of valid identifiers");
	}

	// Populate the index before following references, including forward references.
	for (const auto &definition : spec.schemas) {
		if (!builder.declarations.try_emplace(definition.name, &definition).second)
			fail(definition.span, "model.duplicate_schema", "duplicate schema '" + definition.name + "'");
	}
	for (const auto &definition : spec.schemas) {
		builder.resolve_schema(definition.name, definition.span, 0);
	}
	for (const auto &resource : spec.resources) {
		builder.model.resources.push_back(builder.build_resource_model(resource));
	}

	return std::move(builder.model);
}

} // namespace warp::codegen

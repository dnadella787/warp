#include "resource_stub_emitter.hpp"
#include "codegen/cpp_literals.hpp"

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace warp::codegen {

namespace {

void append_line(std::string &output, const std::string &line = {}) {
	output.append(line);
	output.push_back('\n');
}

std::string method_expression(http_method method) {
	switch (method) {
	case http_method::get:
		return "warp::method::get";
	case http_method::post:
		return "warp::method::post";
	case http_method::put:
		return "warp::method::put";
	case http_method::patch:
		return "warp::method::patch";
	case http_method::delete_:
		return "warp::method::delete_";
	}
	throw std::invalid_argument("unsupported HTTP method");
}

std::string request_type_name(const api_model &model, const endpoint_model &endpoint) {
	return model.cpp_namespace + "::" + endpoint.request.name;
}

std::string response_type_name(const api_model &model, const endpoint_model &endpoint) {
	return model.cpp_namespace + "::" + endpoint.result_name;
}

std::string route_alias_name(const endpoint_model &endpoint) {
	if (endpoint.query_route.has_value()) {
		return endpoint.query_route->spec_name;
	}
	return endpoint.request.name + "_route";
}

std::string generated_detail_namespace(const api_model &model) {
	return model.cpp_namespace + "::codegen_detail";
}

std::string qualified_generated_detail_name(const api_model &model, const std::string &name) {
	return generated_detail_namespace(model) + "::" + name;
}

std::string endpoint_binding_alias_name(const endpoint_model &endpoint) {
	return endpoint.request.name + "_endpoint";
}

std::string handler_result_alias_name(const endpoint_model &endpoint) {
	return endpoint.request.name + "_handler_result";
}

std::string handler_selector_name(const endpoint_model &endpoint) {
	return endpoint.request.name + "_handler_selector";
}

std::string request_validator_name(const endpoint_model &endpoint) {
	return endpoint.request.name + "_validator";
}

bool schema_type_has_validation(const api_model &model, const schema_type &type) {
	if (type.element_type) {
		return schema_type_has_validation(model, *type.element_type);
	}
	if (type.type == schema_type::kind::object_value) {
		const auto *schema = model.find_schema(type.object_name);
		if (!schema) {
			throw std::invalid_argument("unknown object schema: " + type.object_name);
		}
		for (const auto &field : schema->fields) {
			if (!field.validation.empty() || schema_type_has_validation(model, field.type)) {
				return true;
			}
		}
	}
	return false;
}

[[nodiscard]] std::optional<warp::http::compiled_query_constraint>
find_query_constraint(const query_route_model &query_route, std::string_view name) {
	for (const auto constraint : query_route.constraints) {
		if (constraint.name == name) {
			return constraint;
		}
	}
	return std::nullopt;
}

std::string query_constraint_expression(const query_route_model &query_route, std::string_view parameter_name) {
	const auto constraint = find_query_constraint(query_route, parameter_name);
	if (!constraint.has_value()) {
		return "warp::http::forbidden_query<" + cpp_string_literal(parameter_name) + ">";
	}
	if (constraint->value.has_value()) {
		if (constraint->presence == warp::http::query_constraint_presence::required) {
			return "warp::http::required_query_value<" + cpp_string_literal(parameter_name) + ", " +
			       cpp_string_literal(*constraint->value) + ">";
		}
		return "warp::http::optional_query_value<" + cpp_string_literal(parameter_name) + ", " +
		       cpp_string_literal(*constraint->value) + ">";
	}
	if (constraint->presence == warp::http::query_constraint_presence::required) {
		return "warp::http::required_query<" + cpp_string_literal(parameter_name) + ">";
	}
	if (constraint->presence == warp::http::query_constraint_presence::optional) {
		return "warp::http::optional_query<" + cpp_string_literal(parameter_name) + ">";
	}
	return "warp::http::forbidden_query<" + cpp_string_literal(parameter_name) + ">";
}

void emit_route_alias(std::string &output, const endpoint_model &endpoint) {
	std::string alias = "using " + route_alias_name(endpoint) + " = warp::http::route_spec<" +
	                    method_expression(endpoint.method) + ", " + cpp_string_literal(endpoint.path);
	alias.append(">;");
	append_line(output, alias);
}

void emit_query_route_spec_aliases(std::string &output, const resource_model &resource) {
	for (const auto &endpoint : resource.endpoints) {
		if (endpoint.query_route.has_value()) {
			continue;
		}
		emit_route_alias(output, endpoint);
	}

	for (const auto &group : resource.route_groups) {
		for (const auto endpoint_index : group.query_route_endpoint_indices) {
			const auto &endpoint = resource.endpoints[endpoint_index];
			std::string alias = "using " + route_alias_name(endpoint) + " = warp::http::route_spec<" +
			                    method_expression(endpoint.method) + ", " + cpp_string_literal(endpoint.path);
			for (const auto &parameter : group.routing_query_parameters) {
				alias.append(", ");
				alias.append(query_constraint_expression(*endpoint.query_route, parameter));
			}
			alias.append(">;");
			append_line(output, alias);
		}

		if (group.query_route_endpoint_indices.size() < 2) {
			continue;
		}

		std::string assertion = "static_assert(warp::http::deterministic_route_definitions<";
		for (std::size_t i = 0; i < group.query_route_endpoint_indices.size(); ++i) {
			if (i > 0) {
				assertion.append(", ");
			}
			assertion.append(route_alias_name(resource.endpoints[group.query_route_endpoint_indices[i]]));
		}
		assertion.append(">(), \"generated query routes must resolve deterministically\");");
		append_line(output, assertion);
	}
}

std::string binding_expression(const std::string &request_type, const parameter_model &parameter) {
	const auto source_name = cpp_string_literal(parameter.source_name);
	switch (parameter.location) {
	case parameter_location::path:
		return "warp::http::path_field_binding<&" + request_type + "::" + parameter.member_name + ", " + source_name +
		       ">";
	case parameter_location::query:
		return "warp::http::query_field_binding<&" + request_type + "::" + parameter.member_name + ", " + source_name +
		       ">";
	case parameter_location::header:
		return "warp::http::header_field_binding<&" + request_type + "::" + parameter.member_name + ", " + source_name +
		       ">";
	}
	throw std::invalid_argument("unsupported parameter location");
}

void emit_request_parameter_validation(std::string &output, const parameter_model &parameter) {
	const auto &rules = parameter.validation;
	if (rules.empty()) {
		return;
	}

	const auto location = parameter.location == parameter_location::path    ? "path parameter"
	                      : parameter.location == parameter_location::query ? "query parameter"
	                                                                        : "header";
	const auto member = "value." + parameter.member_name;
	const std::string indent = parameter.required ? "        " : "            ";
	if (!parameter.required) {
		append_line(output, "        if (" + member + ") {");
	}
	const auto arguments = cpp_string_literal(location) + ", " + cpp_string_literal(parameter.source_name) + ", " +
	                       (parameter.required ? member : "*" + member) + ", ";
	auto emit = [&](std::string_view check, const auto &limit) {
		if (limit) {
			append_line(output, indent + "if (auto error = warp::http::validate_" + std::string(check) + "(" +
			                        arguments + numeric_literal(*limit) + ")) {");
			append_line(output, indent + "    return error;");
			append_line(output, indent + "}");
		}
	};
	emit("min_length", rules.min_length);
	emit("max_length", rules.max_length);
	emit("min_value", rules.min);
	emit("max_value", rules.max);
	if (!parameter.required) {
		append_line(output, "        }");
	}
}

bool endpoint_has_request_validation(const api_model &model, const endpoint_model &endpoint) {
	for (const auto &parameter : endpoint.request.parameters) {
		if (!parameter.validation.empty()) {
			return true;
		}
	}

	return endpoint.request.body_type && schema_type_has_validation(model, *endpoint.request.body_type);
}

void emit_request_validator(std::string &output, const api_model &model, const endpoint_model &endpoint) {
	const auto request_type = request_type_name(model, endpoint);
	append_line(output, "struct " + request_validator_name(endpoint) + " {");
	append_line(output, "    using request_type = " + request_type + ";");
	append_line(output);
	append_line(output, "    static std::optional<warp::http::binding_error> validate(const request_type &value) {");
	for (const auto &parameter : endpoint.request.parameters) {
		emit_request_parameter_validation(output, parameter);
	}
	if (endpoint.request.body_type && schema_type_has_validation(model, *endpoint.request.body_type)) {
		append_line(output, "        if (auto error = warp::validate(value.body)) {");
		append_line(output, "            return warp::http::json_binding_error(*error);");
		append_line(output, "        }");
	}
	append_line(output, "        return std::nullopt;");
	append_line(output, "    }");
	append_line(output, "};");
	append_line(output);
}

void emit_request_contract_traits(std::string &output, const api_model &model, const endpoint_model &endpoint) {
	const auto request_type = request_type_name(model, endpoint);
	const auto has_validation = endpoint_has_request_validation(model, endpoint);
	append_line(output, "template <>");
	if (has_validation) {
		append_line(output,
		            "struct request_contract_traits<" + request_type + "> : warp::http::validated_request_contract<");
		append_line(output, "    warp::http::request_fields<");
		append_line(output, "        " + request_type);
	} else {
		append_line(output, "struct request_contract_traits<" + request_type + "> : warp::http::request_fields<");
		append_line(output, "    " + request_type);
	}
	for (const auto &parameter : endpoint.request.parameters) {
		append_line(output, "        , " + binding_expression(request_type, parameter));
	}
	if (endpoint.request.body_type.has_value()) {
		append_line(output, "        , warp::http::json_body_field_binding<&" + request_type + "::body>");
	}
	if (has_validation) {
		append_line(output, "    >,");
		append_line(output,
		            "    " + qualified_generated_detail_name(model, request_validator_name(endpoint)) + "> {};");
	} else {
		append_line(output, "> {};");
	}
	append_line(output);
}

void emit_response_contract_traits(std::string &output, const api_model &model, const endpoint_model &endpoint) {
	const auto response_type = response_type_name(model, endpoint);
	if (!endpoint.response.body_type.has_value()) {
		append_line(output, "template <>");
		append_line(output, "struct response_contract_traits<" + response_type +
		                        "> : warp::http::empty_response_contract<" + response_type + "> {};");
		append_line(output);
		return;
	}

	append_line(output, "template <>");
	append_line(output, "struct response_contract_traits<" + response_type + "> {");
	append_line(output, "    using response_type = " + response_type + ";");
	append_line(output, "    static constexpr unsigned status_code = response_type::status_code;");
	append_line(output, "    static constexpr bool has_body = true;");
	append_line(output);
	append_line(output, "    static decltype(auto) body(const response_type &value) {");
	append_line(output, "        return (value.body);");
	append_line(output, "    }");
	append_line(output);
	append_line(output, "    static decltype(auto) body(response_type &&value) {");
	append_line(output, "        return (std::move(value).body);");
	append_line(output, "    }");
	append_line(output, "};");
	append_line(output);
}

void emit_handler_selector(std::string &output, const endpoint_model &endpoint) {
	append_line(output, "struct " + handler_selector_name(endpoint) + " {");
	append_line(output, "    template <typename Signature, typename Service>");
	append_line(output, "    static consteval bool matches() {");
	append_line(output,
	            "        return requires { static_cast<Signature>(&Service::" + endpoint.handler_name + "); };");
	append_line(output, "    }");
	append_line(output, "    template <typename Signature, typename Service>");
	append_line(output, "    static constexpr Signature get() {");
	append_line(output, "        return static_cast<Signature>(&Service::" + endpoint.handler_name + ");");
	append_line(output, "    }");
	append_line(output, "};");
}

void emit_endpoint_binding_alias(std::string &output, const api_model &model, const endpoint_model &endpoint) {
	const auto endpoint_alias = endpoint_binding_alias_name(endpoint);
	const auto request_type = request_type_name(model, endpoint);
	const auto response_type = response_type_name(model, endpoint);
	const auto selector_name = qualified_generated_detail_name(model, handler_selector_name(endpoint));
	append_line(output, "using " + endpoint.endpoint_spec_name + " = warp::http::endpoint<");
	append_line(output, "    " + route_alias_name(endpoint) + ",");
	append_line(output, "    warp::codegen::request_contract_traits<" + request_type + ">,");
	append_line(output, "    warp::codegen::response_contract_traits<" + response_type + ">>;");
	append_line(output);
	append_line(output, "template <typename Service>");
	append_line(output, "using " + endpoint_alias + " = warp::codegen::generated_endpoint<");
	append_line(output, "    Service, " + endpoint.endpoint_spec_name + ",");
	append_line(output, "    " + selector_name + ">;");
	append_line(output);
}

void emit_resource_routes(std::string &output, const api_model &model, const resource_model &resource) {
	emit_query_route_spec_aliases(output, resource);
	if (!resource.endpoints.empty()) {
		append_line(output);
	}

	for (const auto &endpoint : resource.endpoints) {
		append_line(output, "using " + handler_result_alias_name(endpoint) + " = warp::http::handler_result<" +
		                        response_type_name(model, endpoint) + ">;");
	}
	if (!resource.endpoints.empty()) {
		append_line(output);
	}

	for (const auto &endpoint : resource.endpoints) {
		emit_endpoint_binding_alias(output, model, endpoint);
	}

	append_line(output, "template <typename Service>");
	append_line(output, "using " + resource.routes_class_name + " = warp::codegen::generated_resource<");
	append_line(output, "    Service");
	for (const auto &endpoint : resource.endpoints) {
		append_line(output, "    , " + endpoint_binding_alias_name(endpoint) + "<Service>");
	}
	append_line(output, ">;");
	append_line(output);
}

} // namespace

std::string resource_stub_emitter::emit_header(const api_model &model,
                                               const resource_stub_emitter_options &options) const {
	if (model.cpp_namespace.empty()) {
		throw std::invalid_argument("namespace_name cannot be empty");
	}
	if (options.include_data_header && options.data_header_include.empty()) {
		throw std::invalid_argument("data_header_include cannot be empty");
	}

	std::string output;
	output.reserve(8192);

	append_line(output, "#pragma once");
	append_line(output);
	if (options.include_data_header) {
		append_line(output, "#include \"" + options.data_header_include + "\"");
	}
	append_line(output, "#include \"warp/codegen/http_adapter.hpp\"");
	append_line(output);
	append_line(output, "namespace " + generated_detail_namespace(model) + " {");
	append_line(output);

	for (const auto &resource : model.resources) {
		for (const auto &endpoint : resource.endpoints) {
			if (endpoint_has_request_validation(model, endpoint)) {
				emit_request_validator(output, model, endpoint);
			}
		}
	}

	for (const auto &resource : model.resources) {
		for (const auto &endpoint : resource.endpoints) {
			emit_handler_selector(output, endpoint);
			append_line(output);
		}
	}

	append_line(output, "} // namespace " + generated_detail_namespace(model));
	append_line(output);
	append_line(output, "namespace warp::codegen {");
	append_line(output);

	for (const auto &resource : model.resources) {
		for (const auto &endpoint : resource.endpoints) {
			emit_request_contract_traits(output, model, endpoint);
			emit_response_contract_traits(output, model, endpoint);
		}
	}

	append_line(output, "} // namespace warp::codegen");
	append_line(output);
	append_line(output, "namespace " + model.cpp_namespace + " {");
	append_line(output);

	for (const auto &resource : model.resources) {
		emit_resource_routes(output, model, resource);
	}

	append_line(output, "} // namespace " + model.cpp_namespace);
	return output;
}

} // namespace warp::codegen

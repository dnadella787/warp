#include "resource_stub_emitter.hpp"
#include "codegen/cpp_literals.hpp"
#include "warp/codegen/detail/model_diagnostics.hpp"

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>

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

std::string endpoint_alias_name(const endpoint_model &endpoint) {
	return endpoint.request.name + "_endpoint";
}

std::string handler_result_alias_name(const endpoint_model &endpoint) {
	return endpoint.request.name + "_handler_result";
}

std::string handler_selector_name(const endpoint_model &endpoint) {
	return endpoint.request.name + "_handler_selector";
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

void emit_endpoint_alias(std::string &output, const api_model &model, const endpoint_model &endpoint) {
	const auto endpoint_alias = endpoint_alias_name(endpoint);
	const auto output_contract =
	    endpoint.response.body_type ? "warp::http::json_response_contract" : "warp::http::empty_response_contract";
	const auto selector_name = qualified_generated_detail_name(model, handler_selector_name(endpoint));
	append_line(output, "using " + endpoint.endpoint_spec_name + " = warp::http::endpoint<");
	append_line(output, "    " + route_alias_name(endpoint) + ",");
	append_line(output, "    " + endpoint.request_contract_name + ",");
	append_line(output, "    " + std::string(output_contract) + "<" + response_type_name(model, endpoint) + ">>;");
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
		append_line(output, "using " + endpoint.request_contract_name + " = warp::http::reflected_request<" +
		                        request_type_name(model, endpoint) + ">;");
		emit_endpoint_alias(output, model, endpoint);
	}

	append_line(output, "template <typename Service>");
	append_line(output, "using " + resource.routes_class_name + " = warp::codegen::generated_resource<");
	append_line(output, "    Service");
	for (const auto &endpoint : resource.endpoints) {
		append_line(output, "    , " + endpoint_alias_name(endpoint) + "<Service>");
	}
	append_line(output, ">;");
	append_line(output);

	const auto &name = resource.interface_name;
	append_line(output, "struct " + name + " {");
	append_line(output, "    using WarpRoutes = warp::codegen::interface_routes<" + name + ">;");
	append_line(output, "    virtual ~" + name + "() = default;");
	for (const auto &endpoint : resource.endpoints) {
		if (endpoint.handler_name == name)
			detail::fail(endpoint.name_span, "model.symbol_collision",
			             "handler conflicts with resource interface '" + name + "'");
		auto result = "::" + response_type_name(model, endpoint);
		if (endpoint.async)
			result = "warp::awaitable<" + result + ">";
		append_line(output, "    [[= ::" + model.cpp_namespace + "::" + endpoint.endpoint_spec_name + "{}]]");
		// A function-like macro such as assert must not expand in the declaration.
		append_line(output, "    virtual " + result + " (" + endpoint.handler_name + ")" +
		                        "(::" + request_type_name(model, endpoint) + " request) = 0;");
	}
	append_line(output, "};");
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

	// These names are introduced by the generated headers only. Embedded models
	// don't have interfaces, route aliases or a generated detail namespace.
	std::unordered_map<std::string_view, source_span> schemas;
	for (const auto &schema : model.schemas)
		schemas.emplace(schema.name, schema.span);
	for (const auto &schema : model.enums)
		schemas.emplace(schema.name, schema.span);
	auto check_name = [&](std::string_view name) {
		if (const auto it = schemas.find(name); it != schemas.end())
			detail::fail(it->second, "model.symbol_collision",
			             "schema conflicts with generated code name '" + std::string(name) + "'");
	};
	check_name("codegen_detail");
	check_name("warp");
	check_name("std");
	check_name(std::string_view(model.cpp_namespace).substr(0, model.cpp_namespace.find("::")));
	for (const auto &resource : model.resources) {
		check_name(resource.interface_name);
		for (const auto &endpoint : resource.endpoints) {
			check_name(route_alias_name(endpoint));
			check_name(endpoint_alias_name(endpoint));
			check_name(handler_result_alias_name(endpoint));
		}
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
			emit_handler_selector(output, endpoint);
			append_line(output);
		}
	}

	append_line(output, "} // namespace " + generated_detail_namespace(model));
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

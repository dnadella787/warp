#include "data_class_emitter.hpp"

#include "warp/codegen/detail/model.hpp"
#include "codegen/cpp_literals.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>

namespace warp::codegen {

namespace {

void append_line(std::string &output, const std::string &line = {}) {
	output.append(line);
	output.push_back('\n');
}

std::string cpp_type(const schema_type &type, const std::string &cpp_namespace) {
	switch (type.type) {
	case schema_type::kind::string_value:
		return "std::string";
	case schema_type::kind::int64_value:
		return "std::int64_t";
	case schema_type::kind::double_value:
		return "double";
	case schema_type::kind::bool_value:
		return "bool";
	case schema_type::kind::enum_value:
	case schema_type::kind::object_value:
		if (type.object_name.empty()) {
			throw std::invalid_argument("schema reference must include a type name");
		}
		// A member can have the same name as its schema, or hide a later field's type.
		return "::" + cpp_namespace + "::" + type.object_name;
	case schema_type::kind::array_value:
		if (!type.element_type) {
			throw std::invalid_argument("array schema must include an element type");
		}
		return "std::vector<" + cpp_type(*type.element_type, cpp_namespace) + ">";
	}
	throw std::invalid_argument("unsupported schema type");
}

const schema_type &leaf_type(const schema_type &type) {
	auto leaf = &type;
	while (leaf->element_type)
		leaf = leaf->element_type.get();
	return *leaf;
}

void emit_field(std::string &output, const std::string &cpp_namespace, const schema_type &type, const std::string &name,
                bool required = true, std::optional<std::string_view> wire = {},
                std::optional<parameter_location> location = {}) {
	std::string annotations;
	auto annotate = [&](const std::string &value) {
		if (!annotations.empty())
			annotations += ", ";
		annotations += "= warp::" + value;
	};
	if (location)
		annotate("codegen::parameter_location::" + std::string(to_string(*location)));
	if (wire && *wire != name)
		annotate("wire_name{" + cpp_string_literal(*wire) + "}");

	// Array constraints apply at the scalar leaf, just as in embedded models.
	const auto &rules = leaf_type(type).validation;
	auto limit = [&](std::string rule, const auto &bound) {
		if (bound)
			annotate(rule + "{" + numeric_literal(*bound) + "}");
	};
	limit("min_length", rules.min_length);
	limit("max_length", rules.max_length);
	limit("minimum", rules.min);
	limit("maximum", rules.max);
	if (!annotations.empty())
		append_line(output, "\t[[" + annotations + "]]");
	auto spelling = cpp_type(type, cpp_namespace);
	if (!required)
		spelling = "std::optional<" + spelling + ">";
	append_line(output, "\t" + spelling + " " + name + " {};");
}

void emit_endpoint_types(std::string &output, const std::string &cpp_namespace, const endpoint_model &endpoint) {
	append_line(output, "struct [[= warp::model{}]] " + endpoint.request.name + " {");
	for (const auto &parameter : endpoint.request.parameters) {
		emit_field(output, cpp_namespace, parameter.type, parameter.member_name, parameter.required,
		           parameter.source_name, parameter.location);
	}
	if (endpoint.request.body_type) {
		emit_field(output, cpp_namespace, *endpoint.request.body_type, "body");
	}
	append_line(output, "};");
	append_line(output);

	append_line(output, "struct [[= warp::model{}]] " + endpoint.result_name + " {");
	if (endpoint.response.body_type) {
		emit_field(output, cpp_namespace, *endpoint.response.body_type, "body");
	}
	append_line(output,
	            "\tstatic constexpr unsigned status_code = " + std::to_string(endpoint.response.status_code) + ";");
	append_line(output, "};");
	append_line(output);
}

} // namespace

std::string data_class_emitter::emit_header(const api_model &model) const {
	if (model.cpp_namespace.empty()) {
		throw std::invalid_argument("namespace_name cannot be empty");
	}

	std::string output;
	output.reserve(8192);

	append_line(output, "#pragma once");
	append_line(output);
	append_line(output, "#include \"warp/json.hpp\"");
	append_line(output, "#include \"warp/codegen/parameter_location.hpp\"");
	append_line(output, "#include <cstdint>");
	append_line(output, "#include <optional>");
	append_line(output, "#include <string>");
	append_line(output, "#include <vector>");
	append_line(output);
	append_line(output, "namespace " + model.cpp_namespace + " {");
	append_line(output);

	std::unordered_set<std::string_view> enum_types;
	for (const auto &schema : model.enums) {
		enum_types.insert(schema.name);
		append_line(output, "enum class [[= warp::model{}]] " + schema.name + " {");
		for (const auto &value : schema.values) {
			auto line = "\t" + value.member_name;
			if (value.member_name != value.wire_name)
				line += " [[= warp::wire_name{" + cpp_string_literal(value.wire_name) + "}]]";
			append_line(output, line + ",");
		}
		append_line(output, "};");
		append_line(output);
	}

	// Child schemas come first, so each object needs only its direct dependencies.
	for (const auto &schema : model.schemas) {
		const bool has_enum = !enum_types.empty() && std::ranges::any_of(schema.fields, [&](const auto &field) {
			return enum_types.contains(leaf_type(field.type).object_name);
		});
		if (has_enum)
			enum_types.insert(schema.name);
		std::string annotations = has_enum ? "warp::model{}, = warp::codegen::enum_fields{}" : "warp::model{}";
		append_line(output, "struct [[= " + annotations + "]] " + schema.name + " {");
		for (const auto &field : schema.fields)
			emit_field(output, model.cpp_namespace, field.type, field.member_name, field.required, field.json_name);
		append_line(output, "};");
		append_line(output);
	}

	for (const auto &resource : model.resources) {
		for (const auto &endpoint : resource.endpoints) {
			emit_endpoint_types(output, model.cpp_namespace, endpoint);
		}
	}

	append_line(output, "} // namespace " + model.cpp_namespace);
	return output;
}

} // namespace warp::codegen

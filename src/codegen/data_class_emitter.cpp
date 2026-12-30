#include "data_class_emitter.hpp"

#include "codegen/model.hpp"
#include "codegen/cpp_literals.hpp"

#include <stdexcept>
#include <set>
#include <string>
#include <string_view>

namespace warp::codegen {

namespace {

void append_line(std::string &output, const std::string &line = {}) {
	output.append(line);
	output.push_back('\n');
}

std::string cpp_type(const schema_type &type) {
	switch (type.type) {
	case schema_type::kind::string_value:
		return "std::string";
	case schema_type::kind::int64_value:
		return "std::int64_t";
	case schema_type::kind::double_value:
		return "double";
	case schema_type::kind::bool_value:
		return "bool";
	case schema_type::kind::object_value:
		if (type.object_name.empty()) {
			throw std::invalid_argument("object schema reference must include a type name");
		}
		return type.object_name;
	case schema_type::kind::array_value:
		if (!type.element_type) {
			throw std::invalid_argument("array schema must include an element type");
		}
		return "std::vector<" + cpp_type(*type.element_type) + ">";
	}
	throw std::invalid_argument("unsupported schema type");
}

void emit_field(std::string &output, const schema_type &type, const std::string &name, bool required = true) {
	auto spelling = cpp_type(type);
	if (!required) {
		spelling = "std::optional<" + spelling + ">";
	}
	append_line(output, "\t" + spelling + " " + name + " {};");
}

std::string validation_argument(const schema_type &type, const validation_rules &rules) {
	if (rules.empty()) {
		return {};
	}
	std::string output = ", json_field_validation<" + cpp_type(type) + ">{";
	auto append = [&](std::string_view name, const auto &limit) {
		if (limit) {
			if (output.back() != '{') {
				output += ", ";
			}
			output += "." + std::string(name) + " = " + numeric_literal(*limit);
		}
	};
	append("min_length", rules.min_length);
	append("max_length", rules.max_length);
	append("min", rules.min);
	append("max", rules.max);
	return output + "}";
}

void emit_json_contract_specialization(std::string &output, std::string_view cpp_namespace,
                                       const object_schema_model &schema) {
	const auto qualified_name = std::string(cpp_namespace) + "::" + schema.name;
	append_line(output, "template <>");
	append_line(output, "struct json_object_contract<" + qualified_name + "> {");
	append_line(output, "\tstatic constexpr std::string_view type_name = \"" + schema.name + "\";");
	append_line(output, "\tstatic constexpr auto fields = std::make_tuple(");
	for (std::size_t i = 0; i < schema.fields.size(); ++i) {
		const auto &field = schema.fields[i];
		const auto helper_name = field.required ? "make_required_json_field" : "make_optional_json_field";
		append_line(output, "\t\t" + std::string(helper_name) + "(" + cpp_string_literal(field.json_name) + ",");
		append_line(output, "\t\t\t&" + qualified_name + "::" + field.member_name +
		                        validation_argument(field.type, field.validation) + ")" +
		                        (i + 1U == schema.fields.size() ? "" : ","));
	}
	append_line(output, "\t);");
	append_line(output, "};");
	append_line(output);
}

void emit_schema_with_dependencies(std::string &output, std::string &contract_output, const api_model &model,
                                   const object_schema_model &schema, std::set<std::string> &emitted) {
	if (emitted.contains(schema.name)) {
		return;
	}

	for (const auto &field : schema.fields) {
		const auto *type = &field.type;
		while (type->element_type) {
			type = type->element_type.get();
		}
		if (type->type == schema_type::kind::object_value) {
			if (const auto *dependency = model.find_schema(type->object_name)) {
				emit_schema_with_dependencies(output, contract_output, model, *dependency, emitted);
			}
		}
	}

	append_line(output, "struct " + schema.name + " {");
	for (const auto &field : schema.fields) {
		emit_field(output, field.type, field.member_name, field.required);
	}
	append_line(output, "};");
	append_line(output);
	emit_json_contract_specialization(contract_output, model.cpp_namespace, schema);
	emitted.insert(schema.name);
}

void emit_endpoint_types(std::string &output, const endpoint_model &endpoint) {
	append_line(output, "struct " + endpoint.request.name + " {");
	for (const auto &parameter : endpoint.request.parameters) {
		emit_field(output, parameter.type, parameter.member_name, parameter.required);
	}
	if (endpoint.request.body_type) {
		emit_field(output, *endpoint.request.body_type, "body");
	}
	append_line(output, "};");
	append_line(output);

	append_line(output, "struct " + endpoint.result_name + " {");
	if (endpoint.response.body_type) {
		emit_field(output, *endpoint.response.body_type, "body");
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
	std::string contract_output;
	contract_output.reserve(4096);

	append_line(output, "#pragma once");
	append_line(output);
	append_line(output, "#include \"warp/codegen/json_object_contract.hpp\"");
	append_line(output);
	append_line(output, "#include <cstdint>");
	append_line(output, "#include <optional>");
	append_line(output, "#include <string>");
	append_line(output, "#include <utility>");
	append_line(output, "#include <vector>");
	append_line(output);
	append_line(output, "namespace " + model.cpp_namespace + " {");
	append_line(output);

	std::set<std::string> emitted_schemas;
	for (const auto &schema : model.schemas) {
		emit_schema_with_dependencies(output, contract_output, model, schema, emitted_schemas);
	}

	for (const auto &resource : model.resources) {
		for (const auto &endpoint : resource.endpoints) {
			emit_endpoint_types(output, endpoint);
		}
	}

	append_line(output, "template <typename T>");
	append_line(output, "\trequires warp::codegen::json_contract_type<T>");
	append_line(output, "inline T tag_invoke(boost::json::value_to_tag<T>, const boost::json::value &value) {");
	append_line(output, "\treturn warp::codegen::parse_json_object<T>(value);");
	append_line(output, "}");
	append_line(output);
	append_line(output, "template <typename T>");
	append_line(output, "\trequires warp::codegen::json_contract_type<T>");
	append_line(output, "inline void tag_invoke(boost::json::value_from_tag, boost::json::value &value, T &&input) {");
	append_line(output, "\twarp::codegen::serialize_json_object(value, std::forward<T>(input));");
	append_line(output, "}");
	append_line(output);
	append_line(output, "} // namespace " + model.cpp_namespace);
	append_line(output);
	append_line(output, "namespace warp::codegen {");
	append_line(output);
	output.append(contract_output);
	append_line(output, "} // namespace warp::codegen");
	return output;
}

} // namespace warp::codegen

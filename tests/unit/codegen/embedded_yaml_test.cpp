#include "codegen/spec_parser.hpp"
#include "../../../examples/codegen/embedded_users.hpp"

#include <gtest/gtest.h>

#include <meta>

namespace {
using namespace warp::codegen;

static_assert(embedded_users::endpoint_count == 2);

constexpr unsigned char items[] = {
#embed "../../../examples/codegen/items_api.yaml"
};
constexpr unsigned char primary[] = {
#embed "../../fixtures/codegen/multi_generated_header_primary_api.yaml"
};
constexpr unsigned char secondary[] = {
#embed "../../fixtures/codegen/multi_generated_header_secondary_api.yaml"
};
constexpr unsigned char nested[] = {
#embed "../../fixtures/codegen/nested_validation_api.yaml"
};
constexpr unsigned char overloaded[] = {
#embed "../../fixtures/codegen/overloaded_handler_api.yaml"
};
constexpr unsigned char routing[] = {
#embed "../../fixtures/codegen/query_routing_api.yaml"
};
constexpr unsigned char singleton[] = {
#embed "../../fixtures/codegen/singleton_required_query_api.yaml"
};

// Keep only the compared values in static storage, never pointers into the parse tree.
constexpr std::string describe(const spec_ast &spec) {
	std::string result = spec.cpp_namespace;
	auto append = [&](const std::string &value, source_span span) {
		result += format_diagnostic({.message = value, .span = span}) + "\n";
	};
	for (const auto &resource : spec.resources) {
		append(resource.name, resource.name_span);
		for (const auto &endpoint : resource.endpoints) {
			append(endpoint.name, endpoint.name_span);
			append(std::string(to_string(endpoint.method)), endpoint.method_span);
			append(endpoint.path, endpoint.path_span);
			for (const auto &parameter : endpoint.request.parameters) {
				append(parameter.name, parameter.span);
			}
		}
	}
	return result;
}

template <auto &Bytes, std::size_t Size = sizeof(Bytes)>
void check_parity() {
	constexpr std::string_view embedded = std::define_static_string(describe(parse_embedded_yaml({Bytes, Size})));
	EXPECT_EQ(embedded, describe(parse_spec_ast(std::string(Bytes, Bytes + Size))));
}

TEST(EmbeddedYaml, MatchesCliContentAndLocations) {
	check_parity<embedded_users::yaml, sizeof(embedded_users::yaml) - 1>();
	check_parity<items>();
	check_parity<primary>();
	check_parity<secondary>();
	check_parity<nested>();
	check_parity<overloaded>();
	check_parity<routing>();
	check_parity<singleton>();
}

static_assert([] consteval {
	const auto spec = parse_embedded_yaml(nested);
	const auto &request = spec.resources.front().endpoints.front().request;
	const auto &score = request.body->fields.front();
	return !score.required && std::get<double>(*score.value->validation.min) == 0.12345671 &&
	       score.value->validation.min_span.line == 22 && score.value->validation.min_span.column == 21 &&
	       request.body->fields[1].value->element_type->fields.front().name == "name";
}());

static_assert([] consteval {
	constexpr unsigned char text[] =
	    "namespace: demo\r\nname: 'a#b' # comment\r\nendpoints:\r\n"
	    "  - method: pAtCh\r\n    path: \"/a\\\"#b:c\" # comment\r\n    response:\r\n      status: 202 Accepted";
	const auto spec = parse_embedded_yaml({text, sizeof(text) - 1});
	const auto &resource = spec.resources.front();
	const auto &endpoint = resource.endpoints.front();
	return spec.cpp_namespace == "demo" && resource.name == "a#b" && endpoint.path == "/a\\\"#b:c" &&
	       endpoint.name == "patch_abc" && endpoint.path_span.line == 5 && endpoint.path_span.column == 10 &&
	       endpoint.response.status_code == 202;
}());
} // namespace

#include "codegen/spec_parser.hpp"
#include "../../../examples/codegen/embedded_users.hpp"

#include <gtest/gtest.h>

#include <cstdint>

namespace {
using namespace warp::codegen;

static_assert(embedded_users::contract.operations.size() == 2);
constexpr auto trace = embedded_users::contract.operation("create_user").parameters[3];
static_assert(trace.wire_name == "x-trace-id" && trace.member_name == "x_trace_id" && *trace.type.length.min == 3);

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

template <auto &Bytes, std::size_t Size = sizeof(Bytes)>
void check_parity() {
	constexpr auto embedded = normalize_embedded_yaml({Bytes, Size});
	const auto cli = build_api_model(parse_spec_ast(std::string(Bytes, Bytes + Size)));
	EXPECT_EQ(embedded.cpp_namespace, cli.cpp_namespace);
	ASSERT_EQ(embedded.schemas.size(), cli.schemas.size());
	for (std::size_t i = 0; i < cli.schemas.size(); ++i) {
		const auto &schema = embedded.schemas[i];
		EXPECT_EQ(schema.name, cli.schemas[i].name);
		ASSERT_EQ(schema.fields.size(), cli.schemas[i].fields.size());
		for (std::size_t j = 0; j < schema.fields.size(); ++j) {
			const auto &field = schema.fields[j];
			const auto &expected = cli.schemas[i].fields[j];
			EXPECT_EQ(field.wire_name, expected.json_name);
			EXPECT_EQ(field.member_name, expected.member_name);
			EXPECT_EQ(field.type.kind, expected.type.type);
			EXPECT_EQ(field.required, expected.required);
			EXPECT_EQ(field.span.line, expected.span.line);
			EXPECT_EQ(field.span.column, expected.span.column);
		}
	}
	std::size_t index = 0;
	for (const auto &resource : cli.resources) {
		for (const auto &endpoint : resource.endpoints) {
			ASSERT_LT(index, embedded.operations.size());
			const auto &op = embedded.operations[index++];
			EXPECT_EQ(op.resource_name, resource.name);
			EXPECT_EQ(op.name, endpoint.endpoint_name);
			EXPECT_EQ(op.handler_name, endpoint.handler_name);
			EXPECT_EQ(op.span.line, endpoint.name_span.line);
			EXPECT_EQ(op.span.column, endpoint.name_span.column);
			EXPECT_EQ(op.method, endpoint.method);
			EXPECT_EQ(op.async, endpoint.async);
			EXPECT_EQ(op.path, endpoint.path);
			EXPECT_EQ(op.status, endpoint.response.status_code);
			EXPECT_EQ(op.request_mode, endpoint.request.body_mode);
			EXPECT_EQ(op.response_mode, endpoint.response.body_mode);
			ASSERT_EQ(op.parameters.size(), endpoint.request.parameters.size());
			for (std::size_t i = 0; i < op.parameters.size(); ++i) {
				const auto &param = op.parameters[i];
				const auto &expected = endpoint.request.parameters[i];
				EXPECT_EQ(param.wire_name, expected.source_name);
				EXPECT_EQ(param.member_name, expected.member_name);
				EXPECT_EQ(param.location, expected.location);
				EXPECT_EQ(param.required, expected.required);
				EXPECT_EQ(param.span.line, expected.span.line);
				EXPECT_EQ(param.span.column, expected.span.column);
			}
		}
	}
	EXPECT_EQ(index, embedded.operations.size());
}

constexpr auto handlers = normalize_embedded_yaml(overloaded);
static_assert(handlers.operation("admin", "health").status == 204);
static_assert(handlers.operation("users", "health").path == "/users/{user_id}/health");
static_assert(normalize_embedded_yaml(primary).operation("health").path == "/users/health");

constexpr auto reports = normalize_embedded_yaml(routing);
using presence = warp::http::query_constraint_presence;
static_assert(reports.operation("fetch_report").constraints.size() == 0);
constexpr auto summary = reports.operation("fetch_report_summary").constraints;
static_assert(summary[0].name == "summary" && summary[0].presence == presence::required);
static_assert(summary[1].name == "fields" && summary[1].presence == presence::forbidden);
static_assert(normalize_embedded_yaml(singleton).operation("search").constraints[0].presence == presence::required);

constexpr auto batches = normalize_embedded_yaml(nested);
constexpr auto threshold = batches.operation("create_batch").parameters[0];
static_assert(!threshold.required && *threshold.type.number.min == 0.12345671 &&
              *threshold.type.number.max == 0.12345679);
constexpr auto rows = batches.operation("import_rows").request_body;
static_assert(rows->element->element->kind == schema_type::kind::object_value);

constexpr unsigned char scalar[] = R"(endpoints:
  - path: /scores
    method: POST
    request:
      parameters:
        - name: mode
          in: query
          type: string
        - name: page
          in: query
          type: int64
          required: false
      body:
        type: array
        items:
          type: int64
          min: -9223372036854775808
          max: 9223372036854775807
    response:
      body:
        type: double
        max: 1.0000000000000002)";
constexpr auto scores = normalize_embedded_yaml({scalar, sizeof(scalar) - 1}).operation("post_scores");
static_assert(scores.constraints[1].name == "page" && scores.constraints[1].presence == presence::optional);
static_assert(*scores.request_body->element->integer.min == INT64_MIN &&
              *scores.request_body->element->integer.max == INT64_MAX);
static_assert(*scores.response_body->number.max == 1.0000000000000002);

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

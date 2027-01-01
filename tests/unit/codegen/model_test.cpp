#include "warp/codegen/detail/model_builder.hpp"
#include "codegen/spec_parser.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>

namespace {

using warp::codegen::build_api_model;
using warp::codegen::diagnostic;
using warp::codegen::diagnostic_error;
using warp::codegen::parse_api_spec;

template <typename Fn>
diagnostic capture_diagnostic(Fn &&fn) {
	try {
		fn();
		ADD_FAILURE() << "expected diagnostic_error";
		return {};
	} catch (const diagnostic_error &error) {
		return error.item();
	}
}

TEST(ApiModelTest, RejectsMissingPathParameterDeclaration) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: fetch_user
        path: /users/{user_id}
        response:
          status: 204
)");

	EXPECT_THROW(static_cast<void>(build_api_model(spec)), diagnostic_error);
}

TEST(ApiModelTest, RejectsOptionalPathParameters) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: fetch_user
        path: /users/{user_id}
        request:
          parameters:
            - name: user_id
              in: path
              type: string
              required: false
        response:
          status: 204
)");

	EXPECT_THROW(static_cast<void>(build_api_model(spec)), diagnostic_error);
}

TEST(ApiModelTest, RejectsDeclaredPathParametersNotPresentInRoute) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: fetch_user
        path: /users
        request:
          parameters:
            - name: user_id
              in: path
              type: string
        response:
          status: 204
)");

	EXPECT_THROW(static_cast<void>(build_api_model(spec)), diagnostic_error);
}

TEST(ApiModelTest, ResolvesForwardReferencesOnceAndPreservesSchemaIdentity) {
	const auto model = build_api_model(parse_api_spec(R"(schemas:
  UserPair:
    type: object
    fields:
      - name: first
        $ref: User
      - name: second
        required: false
        schema:
          $ref: User
  User:
    type: object
    fields:
      - name: id
        type: int64
  OtherUser:
    type: object
    fields:
      - name: id
        type: int64
endpoints:
  - path: /users
    method: POST
    request:
      body:
        $ref: UserPair
    response:
      type: array
      items:
        $ref: User
  - path: /other
    response:
      $ref: OtherUser
)"));
	ASSERT_EQ(model.schemas.size(), 3U);
	EXPECT_EQ(model.schemas[0].name, "user");
	const auto &pair = model.schemas[1];
	EXPECT_EQ(pair.name, "user_pair");
	ASSERT_EQ(pair.fields.size(), 2U);
	EXPECT_EQ(pair.fields[0].type.object_name, "user");
	EXPECT_EQ(pair.fields[1].type.object_name, "user");
	EXPECT_FALSE(pair.fields[1].required);
	EXPECT_EQ(model.schemas[2].name, "other_user");
	const auto &endpoints = model.resources.front().endpoints;
	ASSERT_EQ(endpoints.size(), 2U);
	ASSERT_TRUE(endpoints[0].request.body_type);
	ASSERT_TRUE(endpoints[0].response.body_type && endpoints[0].response.body_type->element_type);
	ASSERT_TRUE(endpoints[1].response.body_type);
	EXPECT_EQ(endpoints[0].request.body_type->object_name, "user_pair");
	EXPECT_EQ(endpoints[0].response.body_type->element_type->object_name, "user");
	EXPECT_EQ(endpoints[1].response.body_type->object_name, "other_user");
}

TEST(ApiModelTest, SharesNamedEnumsThroughAliasesAndNamesInlineEnumsByPosition) {
	const auto model = build_api_model(parse_api_spec(R"(schemas:
  Alias:
    $ref: OrderState
  OrderState:
    type: enum
    values:
      - inProgress
      - class
      - 2-day
  Order:
    type: object
    fields:
      - name: state
        $ref: Alias
      - name: priority
        type: enum
        required: false
        values:
          - normal
name: orders
endpoints:
  - name: echo
    method: POST
    path: /
    request:
      type: enum
      values:
        - normal
    response:
      $ref: OrderState
  - name: list
    path: /list
    response:
      type: array
      items:
        type: enum
        values:
          - normal
)"));
	ASSERT_EQ(model.enums.size(), 4U);
	const auto &state = model.enums.front();
	EXPECT_EQ(state.name, "order_state");
	EXPECT_EQ(state.span.line, 4U);
	ASSERT_EQ(state.values.size(), 3U);
	EXPECT_EQ(state.values[0].wire_name, "inProgress");
	EXPECT_EQ(state.values[0].member_name, "in_progress");
	EXPECT_EQ(state.values[1].member_name, "class_");
	EXPECT_EQ(state.values[2].member_name, "n_2_day");
	const auto &fields = model.schemas.front().fields;
	ASSERT_EQ(fields.size(), 2U);
	EXPECT_EQ(fields[0].type.type, warp::codegen::value_kind::enum_value);
	EXPECT_EQ(fields[0].type.object_name, state.name);
	EXPECT_EQ(fields[1].type.object_name, "order_priority");
	EXPECT_FALSE(fields[1].required);
	const auto &endpoints = model.resources.front().endpoints;
	ASSERT_TRUE(endpoints[0].request.body_type && endpoints[0].response.body_type);
	EXPECT_EQ(endpoints[0].request.body_type->object_name, "orders_echo_request_body");
	EXPECT_EQ(endpoints[0].response.body_type->object_name, state.name);
	ASSERT_TRUE(endpoints[1].response.body_type && endpoints[1].response.body_type->element_type);
	EXPECT_EQ(endpoints[1].response.body_type->element_type->object_name, "orders_list_response_body_item");
}

TEST(ApiModelTest, ReportsInvalidEnumValuesAtTheOffendingScalar) {
	const auto check = [](std::string value, std::string_view code) {
		const auto spec =
		    parse_api_spec("schemas:\n  State:\n    type: enum\n    values:\n      - in-progress\n      - " + value +
		                   "\nendpoints:\n  - path: /");
		const auto error = capture_diagnostic([&] { static_cast<void>(build_api_model(spec)); });
		EXPECT_EQ(error.code, code);
		EXPECT_EQ(error.span.line, 6U);
		EXPECT_EQ(error.span.column, 9U);
	};
	check("''", "model.invalid_enum_value");
	check(std::string("a\0b", 3), "model.invalid_enum_value");
	check("in-progress", "model.duplicate_enum_value");
	check("in_progress", "model.symbol_collision");
}

TEST(ApiModelTest, RejectsValidationRulesAndTypeNameCollisionsOnEnums) {
	const auto check = [](std::string suffix, std::string_view code) {
		const auto spec = parse_api_spec("schemas:\n  OrderState:\n    type: enum\n    values:\n      - open\n" +
		                                 suffix + "\nendpoints:\n  - path: /");
		const auto error = capture_diagnostic([&] { static_cast<void>(build_api_model(spec)); });
		EXPECT_EQ(error.code, code);
		EXPECT_EQ(error.span.line, 6U);
	};
	check("    min_length: 1", "model.invalid_validation_rule");
	check("  order-state:\n    type: object\n    fields:\n      - name: id\n        type: int64",
	      "model.symbol_collision");
}

TEST(ApiModelTest, RejectsDuplicateSchemaNamesAfterUnquoting) {
	const auto spec = parse_api_spec("schemas:\n  User: string\n  'User':\n    $ref: User\nendpoints:\n  - path: /\n");
	const auto error = capture_diagnostic([&] { static_cast<void>(build_api_model(spec)); });
	EXPECT_EQ(error.code, "model.duplicate_schema");
	EXPECT_EQ(error.span.line, 3U);
}

TEST(ApiModelTest, PreservesScalarConstraintsThroughAliasesAndNamedArrays) {
	const auto model = build_api_model(parse_api_spec(R"(schemas:
  Names:
    type: array
    items:
      $ref: Alias
  Alias:
    $ref: Name
  Name:
    type: string
    min_length: 3
endpoints:
  - path: /names
    method: POST
    request:
      $ref: Alias
    response:
      $ref: Names
)"));
	EXPECT_TRUE(model.schemas.empty());
	const auto &endpoint = model.resources.front().endpoints.front();
	ASSERT_TRUE(endpoint.request.body_type);
	ASSERT_TRUE(endpoint.response.body_type && endpoint.response.body_type->element_type);
	EXPECT_EQ(endpoint.request.body_type->validation.min_length, 3U);
	EXPECT_EQ(endpoint.response.body_type->element_type->validation.min_length, 3U);
}

TEST(ApiModelTest, RejectsUnknownAndRecursiveReferencesEvenInUnusedSchemas) {
	for (const auto *name : {"parent", "Parent"}) {
		const auto spec = parse_api_spec(std::string(R"(schemas:
  Parent:
    type: array
    items:
      $ref: Child
  Child:
    type: object
    fields:
      - name: parent
        $ref: )") + name + "\nendpoints:\n  - path: /\n");
		const auto error = capture_diagnostic([&] { static_cast<void>(build_api_model(spec)); });
		EXPECT_EQ(error.code,
		          std::string_view(name) == "Parent" ? "model.recursive_reference" : "model.unknown_reference");
		EXPECT_NE(error.message.find(name), std::string::npos);
		EXPECT_EQ(error.span.line, 10U);
		EXPECT_EQ(error.span.column, 9U);
	}
}

TEST(ApiModelTest, BoundsExpandedSchemaDepthInEitherDeclarationOrder) {
	for (bool reverse : {false, true}) {
		std::string yaml = "schemas:\n  Leaf0: string\n";
		for (int i = 1; i <= 65; ++i) {
			const auto index = reverse ? 66 - i : i;
			yaml += "  Leaf" + std::to_string(index) + ":\n    $ref: Leaf" + std::to_string(index - 1) + "\n";
		}
		const auto spec = parse_api_spec(yaml + "endpoints:\n  - path: /\n");
		const auto error = capture_diagnostic([&] { static_cast<void>(build_api_model(spec)); });
		EXPECT_EQ(error.code, "model.schema_depth");
	}
}

TEST(ApiModelTest, RejectsSchemaTypeNameSymbolCollisions) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: create_user
        path: /users
        request:
          body:
            type: object
            name: SharedPayload
            fields:
              - name: id
                type: int64
        response:
          body:
            type: object
            name: shared_payload
            fields:
              - name: name
                type: string
)");

	EXPECT_THROW(static_cast<void>(build_api_model(spec)), diagnostic_error);
}

TEST(ApiModelTest, ReservesEndpointSpecNamesAgainstSchemaCollisions) {
	const auto spec = parse_api_spec(R"(
name: users
endpoints:
  - name: fetch
    path: /users
    response:
      status: 200
      body:
        type: object
        name: UsersFetchEndpointSpec
        fields:
          - name: id
            type: int64
)");
	const auto error = capture_diagnostic([&] { static_cast<void>(build_api_model(spec)); });
	EXPECT_EQ(error.code, "model.symbol_collision");
	EXPECT_NE(error.message.find("users_fetch_endpoint_spec"), std::string::npos);
}

TEST(ApiModelTest, RejectsNullableSchemas) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: create_user
        path: /users
        request:
          body:
            type: object
            fields:
              - name: nickname
                type: string
                nullable: true
        response:
          status: 204
)");

	EXPECT_THROW(static_cast<void>(build_api_model(spec)), diagnostic_error);
}

TEST(ApiModelTest, RejectsDuplicateNormalizedRouteShapes) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: fetch_user_by_id
        method: GET
        path: /users/{id}
        request:
          parameters:
            - name: id
              in: path
              type: string
      - name: fetch_user_by_name
        method: GET
        path: /users/{name}
        request:
          parameters:
            - name: name
              in: path
              type: string
)");

	EXPECT_THROW(static_cast<void>(build_api_model(spec)), diagnostic_error);
}

TEST(ApiModelTest, AcceptsDistinctOverlappingQueryRouteSets) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: reports
    endpoints:
      - name: fetch_report
        method: GET
        path: /reports/{report_id}
        request:
          parameters:
            - name: report_id
              in: path
              type: string
              required: true
        response:
          status: 204
      - name: fetch_report_summary
        method: GET
        path: /reports/{report_id}
        request:
          parameters:
            - name: report_id
              in: path
              type: string
              required: true
            - name: summary
              in: query
              type: bool
              required: true
        response:
          status: 204
      - name: fetch_report_projection
        method: GET
        path: /reports/{report_id}
        request:
          parameters:
            - name: report_id
              in: path
              type: string
              required: true
            - name: fields
              in: query
              type: string
              required: true
        response:
          status: 204
      - name: fetch_report_summary_projection
        method: GET
        path: /reports/{report_id}
        request:
          parameters:
            - name: report_id
              in: path
              type: string
              required: true
            - name: summary
              in: query
              type: bool
              required: true
            - name: fields
              in: query
              type: string
              required: true
        response:
          status: 204
)");

	const auto model = build_api_model(spec);
	ASSERT_EQ(model.resources.size(), 1U);
	const auto &resource = model.resources.front();
	ASSERT_EQ(resource.endpoints.size(), 4U);
	ASSERT_EQ(resource.route_groups.size(), 1U);
	EXPECT_EQ(resource.route_groups.front().routing_query_parameters, (std::vector<std::string> {"summary", "fields"}));

	ASSERT_TRUE(resource.endpoints[1].query_route.has_value());
	ASSERT_EQ(resource.endpoints[1].query_route->constraints.size(), 1U);
	EXPECT_EQ(resource.endpoints[1].query_route->constraints.front().name, "summary");
	EXPECT_EQ(resource.endpoints[1].query_route->constraints.front().presence,
	          warp::http::query_constraint_presence::required);

	ASSERT_TRUE(resource.endpoints[2].query_route.has_value());
	ASSERT_EQ(resource.endpoints[2].query_route->constraints.size(), 1U);
	EXPECT_EQ(resource.endpoints[2].query_route->constraints.front().name, "fields");
	EXPECT_EQ(resource.endpoints[2].query_route->constraints.front().presence,
	          warp::http::query_constraint_presence::required);

	ASSERT_TRUE(resource.endpoints[3].query_route.has_value());
	ASSERT_EQ(resource.endpoints[3].query_route->constraints.size(), 2U);
	EXPECT_EQ(resource.endpoints[3].query_route->constraints.front().name, "fields");
	EXPECT_EQ(resource.endpoints[3].query_route->constraints.front().presence,
	          warp::http::query_constraint_presence::required);
	EXPECT_EQ(resource.endpoints[3].query_route->constraints.back().name, "summary");
	EXPECT_EQ(resource.endpoints[3].query_route->constraints.back().presence,
	          warp::http::query_constraint_presence::required);
}

TEST(ApiModelTest, AcceptsDeterministicRequiredAndOptionalQueryRouteSets) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: reports
    endpoints:
      - name: fetch_report_summary
        method: GET
        path: /reports/{report_id}
        request:
          parameters:
            - name: report_id
              in: path
              type: string
              required: true
            - name: summary
              in: query
              type: bool
              required: true
        response:
          status: 204
      - name: fetch_report_summary_with_optional_fields
        method: GET
        path: /reports/{report_id}
        request:
          parameters:
            - name: report_id
              in: path
              type: string
              required: true
            - name: summary
              in: query
              type: bool
              required: true
            - name: fields
              in: query
              type: string
              required: false
        response:
          status: 204
)");

	const auto model = build_api_model(spec);
	ASSERT_EQ(model.resources.size(), 1U);
	ASSERT_EQ(model.resources.front().endpoints.size(), 2U);
	ASSERT_EQ(model.resources.front().route_groups.size(), 1U);
	EXPECT_EQ(model.resources.front().route_groups.front().routing_query_parameters,
	          (std::vector<std::string> {"summary", "fields"}));
}

TEST(ApiModelTest, RejectsQueryRoutesThatRemainAmbiguousAfterForbiddenExpansion) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: reports
    endpoints:
      - name: fetch_report_summary_with_optional_fields
        method: GET
        path: /reports/{report_id}
        request:
          parameters:
            - name: report_id
              in: path
              type: string
              required: true
            - name: summary
              in: query
              type: bool
              required: true
            - name: fields
              in: query
              type: string
              required: false
        response:
          status: 204
      - name: fetch_report_summary_with_optional_locale
        method: GET
        path: /reports/{report_id}
        request:
          parameters:
            - name: report_id
              in: path
              type: string
              required: true
            - name: summary
              in: query
              type: bool
              required: true
            - name: locale
              in: query
              type: string
              required: false
        response:
          status: 204
)");

	const auto item = capture_diagnostic([&] { static_cast<void>(build_api_model(spec)); });
	EXPECT_EQ(item.code, "model.ambiguous_query_route");
	EXPECT_NE(item.message.find("query-aware routes"), std::string::npos);
}

TEST(ApiModelTest, KeepsSingletonRequiredQueryEndpointsConstrained) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: reports
    endpoints:
      - name: fetch_report_summary
        method: GET
        path: /reports/{report_id}
        request:
          parameters:
            - name: report_id
              in: path
              type: string
              required: true
            - name: summary
              in: query
              type: bool
              required: true
        response:
          status: 204
)");

	const auto model = build_api_model(spec);

	ASSERT_EQ(model.resources.size(), 1U);
	const auto &resource = model.resources.front();
	ASSERT_EQ(resource.endpoints.size(), 1U);
	ASSERT_EQ(resource.route_groups.size(), 1U);
	ASSERT_TRUE(resource.endpoints.front().query_route.has_value());
	ASSERT_EQ(resource.endpoints.front().query_route->constraints.size(), 1U);
	EXPECT_EQ(resource.endpoints.front().query_route->constraints.front().name, "summary");
	EXPECT_EQ(resource.endpoints.front().query_route->constraints.front().presence,
	          warp::http::query_constraint_presence::required);
	ASSERT_EQ(resource.route_groups.front().query_route_endpoint_indices.size(), 1U);
	EXPECT_EQ(resource.route_groups.front().query_route_endpoint_indices.front(), 0U);
	ASSERT_EQ(resource.route_groups.front().routing_query_parameters.size(), 1U);
	EXPECT_EQ(resource.route_groups.front().routing_query_parameters.front(), "summary");
}

TEST(ApiModelTest, RejectsResponseBodyForNoContentStatuses) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: health
        path: /health
        response:
          status: "204 No Content"
          body:
            type: object
            fields:
              - name: ok
                type: bool
)");

	EXPECT_THROW(static_cast<void>(build_api_model(spec)), diagnostic_error);
}

TEST(ApiModelTest, RejectsRequestBodiesForGetEndpointsWithStructuredDiagnostics) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: fetch_user
        method: GET
        path: /users/{id}
        request:
          parameters:
            - name: id
              in: path
              type: string
          body:
            type: object
            fields:
              - name: include_deleted
                type: bool
        response:
          status: 200
)");

	const auto item = capture_diagnostic([&] { static_cast<void>(build_api_model(spec)); });
	EXPECT_EQ(item.code, "model.request_body_forbidden");
	EXPECT_GT(item.span.line, 0U);
	EXPECT_NE(item.message.find("GET"), std::string::npos);
}

TEST(ApiModelTest, RejectsInvalidNamespacesWithStructuredDiagnostics) {
	const auto spec = parse_api_spec(R"(
cpp_namespace: bad-namespace
resources:
  - name: users
    endpoints:
      - path: /health
        response:
          status: 204
)");

	const auto item = capture_diagnostic([&] { static_cast<void>(build_api_model(spec)); });
	EXPECT_EQ(item.code, "model.invalid_namespace");
	EXPECT_GT(item.span.line, 0U);
	EXPECT_NE(item.message.find("namespace"), std::string::npos);
}

TEST(ApiModelTest, RejectsInvalidNamespaceOverridesWithStructuredDiagnostics) {
	const auto spec = parse_api_spec(R"(
cpp_namespace: generated_api
resources:
  - name: users
    endpoints:
      - path: /health
        response:
          status: 204
)");

	const auto item = capture_diagnostic([&] { static_cast<void>(build_api_model(spec, "invalid-namespace")); });
	EXPECT_EQ(item.code, "model.invalid_namespace");
	EXPECT_NE(item.message.find("valid identifiers"), std::string::npos);
}

TEST(ApiModelTest, NormalizesValidationRulesOnOptionalParametersAndFields) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: create_user
        method: POST
        path: /users
        request:
          parameters:
            - name: page
              in: query
              type: int64
              required: false
              min: 1
              max: 50
            - name: search
              in: query
              type: string
              required: false
              min_length: 2
              max_length: 64
          body:
            type: object
            fields:
              - name: display_name
                type: string
                required: false
                min_length: 3
                max_length: 32
              - name: rating
                type: double
                min: 0.5
                max: 5.0
        response:
          status: 204
)");

	const auto model = build_api_model(spec);
	ASSERT_EQ(model.resources.size(), 1U);
	const auto &endpoint = model.resources.front().endpoints.front();
	ASSERT_EQ(endpoint.request.parameters.size(), 2U);

	const auto &page = endpoint.request.parameters[0];
	EXPECT_FALSE(page.required);
	ASSERT_TRUE(page.type.validation.min.has_value());
	ASSERT_TRUE(page.type.validation.max.has_value());
	EXPECT_EQ(std::get<std::int64_t>(*page.type.validation.min), 1);
	EXPECT_EQ(std::get<std::int64_t>(*page.type.validation.max), 50);

	const auto &search = endpoint.request.parameters[1];
	EXPECT_FALSE(search.required);
	EXPECT_EQ(search.source_name, "search");
	ASSERT_TRUE(search.type.validation.min_length.has_value());
	ASSERT_TRUE(search.type.validation.max_length.has_value());
	EXPECT_EQ(*search.type.validation.min_length, 2U);
	EXPECT_EQ(*search.type.validation.max_length, 64U);

	ASSERT_TRUE(endpoint.request.body_type.has_value());
	const auto *schema = model.find_schema(endpoint.request.body_type->object_name);
	ASSERT_NE(schema, nullptr);
	ASSERT_EQ(schema->fields.size(), 2U);

	const auto &display_name = schema->fields[0];
	EXPECT_FALSE(display_name.required);
	ASSERT_TRUE(display_name.type.validation.min_length.has_value());
	ASSERT_TRUE(display_name.type.validation.max_length.has_value());
	EXPECT_EQ(*display_name.type.validation.min_length, 3U);
	EXPECT_EQ(*display_name.type.validation.max_length, 32U);

	const auto &rating = schema->fields[1];
	ASSERT_TRUE(rating.type.validation.min.has_value());
	ASSERT_TRUE(rating.type.validation.max.has_value());
	EXPECT_DOUBLE_EQ(std::get<double>(*rating.type.validation.min), 0.5);
	EXPECT_DOUBLE_EQ(std::get<double>(*rating.type.validation.max), 5.0);
}

TEST(ApiModelTest, RejectsInvalidParameterValidationRuleCombinations) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: list_users
        method: GET
        path: /users
        request:
          parameters:
            - name: search
              in: query
              type: string
              min: 1
        response:
          status: 204
)");

	const auto item = capture_diagnostic([&] { static_cast<void>(build_api_model(spec)); });
	EXPECT_EQ(item.code, "model.invalid_validation_rule");
	EXPECT_EQ(item.span.line, 13U);
	EXPECT_NE(item.message.find("parameter 'search'"), std::string::npos);
}

TEST(ApiModelTest, RejectsInvalidFieldValidationRuleCombinations) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: create_user
        method: POST
        path: /users
        request:
          body:
            type: object
            fields:
              - name: age
                type: int64
                min_length: 1
        response:
          status: 204
)");

	const auto item = capture_diagnostic([&] { static_cast<void>(build_api_model(spec)); });
	EXPECT_EQ(item.code, "model.invalid_validation_rule");
	EXPECT_EQ(item.span.line, 14U);
	EXPECT_NE(item.message.find("field 'age'"), std::string::npos);
}

TEST(ApiModelTest, RejectsInvertedNumericValidationRanges) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: list_users
        method: GET
        path: /users
        request:
          parameters:
            - name: page
              in: query
              type: int64
              min: 10
              max: 2
        response:
          status: 204
)");

	const auto item = capture_diagnostic([&] { static_cast<void>(build_api_model(spec)); });
	EXPECT_EQ(item.code, "model.invalid_validation_range");
	EXPECT_EQ(item.span.line, 14U);
	EXPECT_NE(item.message.find("parameter 'page'"), std::string::npos);
}

TEST(ApiModelTest, RejectsInvertedStringValidationRanges) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: create_user
        method: POST
        path: /users
        request:
          body:
            type: object
            fields:
              - name: display_name
                type: string
                min_length: 10
                max_length: 2
        response:
          status: 204
)");

	const auto item = capture_diagnostic([&] { static_cast<void>(build_api_model(spec)); });
	EXPECT_EQ(item.code, "model.invalid_validation_range");
	EXPECT_EQ(item.span.line, 15U);
	EXPECT_NE(item.message.find("field 'display_name'"), std::string::npos);
}

} // namespace

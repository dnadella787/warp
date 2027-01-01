#include "codegen/spec_parser.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <variant>

namespace {

using warp::codegen::http_method;
using warp::codegen::parameter_location;
using warp::codegen::parse_api_spec;
using warp::codegen::spec_error;
using warp::codegen::value_kind;

template <typename Fn>
warp::codegen::diagnostic capture_spec_diagnostic(Fn &&fn) {
	try {
		fn();
		ADD_FAILURE() << "expected spec_error";
		return {};
	} catch (const spec_error &error) {
		return error.item();
	}
}

TEST(SpecParserTest, ParsesNestedResourcesEndpointsAndSchemas) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - name: create_user
        method: POST
        path: /users/{user_id}
        request:
          parameters:
            - name: user_id
              in: path
              type: string
            - name: include_deleted
              in: query
              type: bool
              required: false
          body:
            type: object
            fields:
              - name: profile
                type: object
                fields:
                  - name: email
                    type: string
                  - name: tags
                    type: array
                    items:
                      type: string
        response:
          status: 201
          body:
            type: object
            fields:
              - name: id
                type: int64
)");

	ASSERT_EQ(spec.resources.size(), 1U);
	const auto &resource = spec.resources.front();
	EXPECT_EQ(resource.name, "users");
	ASSERT_EQ(resource.endpoints.size(), 1U);

	const auto &endpoint = resource.endpoints.front();
	EXPECT_EQ(endpoint.name, "create_user");
	EXPECT_EQ(endpoint.method, http_method::post);
	EXPECT_EQ(endpoint.path, "/users/{user_id}");
	ASSERT_EQ(endpoint.request.parameters.size(), 2U);
	EXPECT_EQ(endpoint.request.parameters[0].name, "user_id");
	EXPECT_EQ(endpoint.request.parameters[0].location, parameter_location::path);
	EXPECT_EQ(endpoint.request.parameters[1].name, "include_deleted");
	EXPECT_EQ(endpoint.request.parameters[1].kind, value_kind::bool_value);
	EXPECT_FALSE(endpoint.request.parameters[1].required);
	ASSERT_TRUE(endpoint.request.body.has_value());
	EXPECT_EQ(endpoint.request.body->kind, value_kind::object_value);
	ASSERT_EQ(endpoint.request.body->fields.size(), 1U);
	EXPECT_EQ(endpoint.request.body->fields[0].name, "profile");
	ASSERT_NE(endpoint.request.body->fields[0].value, nullptr);
	EXPECT_EQ(endpoint.request.body->fields[0].value->kind, value_kind::object_value);
	ASSERT_EQ(endpoint.request.body->fields[0].value->fields.size(), 2U);
	EXPECT_EQ(endpoint.request.body->fields[0].value->fields[1].value->kind, value_kind::array_value);
	EXPECT_EQ(endpoint.request.body->fields[0].value->fields[1].value->element_type->kind, value_kind::string_value);
	EXPECT_EQ(endpoint.response.status_code, 201);
	ASSERT_TRUE(endpoint.response.body.has_value());
	EXPECT_EQ(endpoint.response.body->fields[0].value->kind, value_kind::int64_value);
}

TEST(SpecParserTest, AppliesTopLevelEndpointGroupingAndDefaults) {
	const auto spec = parse_api_spec(R"(
name: diagnostics
endpoints:
  - path: /health
    response:
      type: object
      fields:
        - name: ok
          type: bool
)");

	ASSERT_EQ(spec.resources.size(), 1U);
	EXPECT_EQ(spec.resources.front().name, "diagnostics");
	ASSERT_EQ(spec.resources.front().endpoints.size(), 1U);
	const auto &endpoint = spec.resources.front().endpoints.front();
	EXPECT_EQ(endpoint.method, http_method::get);
	EXPECT_EQ(endpoint.name, "get_health");
	EXPECT_EQ(endpoint.response.status_code, 200);
	ASSERT_TRUE(endpoint.response.body.has_value());
	EXPECT_EQ(endpoint.response.body->fields[0].name, "ok");
}

TEST(SpecParserTest, KeepsSchemaNamesAndReferenceLocationsAcrossCopies) {
	const auto spec = parse_api_spec(R"(schemas:
  User-List:
    type: array
    items:
      $ref: User
  User:
    type: object
    fields:
      - name: id
        type: int64
endpoints:
  - path: /users
    response:
      $ref: User-List
)");
	const auto copy = spec;
	ASSERT_EQ(copy.schemas.size(), 2U);
	const auto &list = copy.schemas.front();
	EXPECT_EQ(list.name, "User-List");
	EXPECT_EQ(list.span.line, 2U);
	ASSERT_NE(list.element_type, nullptr);
	EXPECT_EQ(list.element_type->reference, "User");
	EXPECT_EQ(list.element_type->span.line, 5U);
	EXPECT_EQ(list.element_type->span.column, 7U);
	const auto &response = copy.resources.front().endpoints.front().response;
	ASSERT_TRUE(response.body);
	EXPECT_EQ(response.body->reference, "User-List");
}

TEST(SpecParserTest, PreservesEnumWireValuesAndLocationsAcrossCopies) {
	const auto spec = parse_api_spec(R"(schemas:
  State:
    type: enum
    values:
      - in-progress
      - "Ready: #1" # comment
      - 001
endpoints:
  - path: /
)");
	const auto copy = spec;
	ASSERT_EQ(copy.schemas.size(), 1U);
	const auto &state = copy.schemas.front();
	EXPECT_EQ(state.kind, value_kind::enum_value);
	ASSERT_EQ(state.values.size(), 3U);
	EXPECT_EQ(state.values[0].wire_name, "in-progress");
	EXPECT_EQ(state.values[1].wire_name, "Ready: #1");
	EXPECT_EQ(state.values[1].span.line, 6U);
	EXPECT_EQ(state.values[1].span.column, 9U);
	EXPECT_EQ(state.values[2].wire_name, "001");
}

TEST(SpecParserTest, RequiresEnumValuesToBeABlockListOfScalars) {
	const auto check = [](std::string schema, std::size_t line, const char *message) {
		const auto error = capture_spec_diagnostic([&] {
			static_cast<void>(parse_api_spec("schemas:\n  State:\n    " + schema + "\nendpoints:\n  - path: /"));
		});
		EXPECT_EQ(error.span.line, line);
		EXPECT_NE(error.message.find(message), std::string::npos);
	};
	check("type: enum", 3, "missing required key 'values'");
	check("type: enum\n    values: []", 4, "enum values must be a list");
	check("type: enum\n    values:\n      - key: value", 5, "enum value must be a scalar");
	check("type: enum\n    items: string", 4, "unknown key 'items'");
	check("type: string\n    values:\n      - open", 4, "unknown key 'values'");
}

TEST(SpecParserTest, RejectsEnumParameters) {
	const auto parameter = capture_spec_diagnostic([] {
		static_cast<void>(parse_api_spec(R"(endpoints:
  - path: /
    request:
      parameters:
        - name: state
          in: query
          type: enum
)"));
	});
	EXPECT_EQ(parameter.span.line, 7U);
}

TEST(SpecParserTest, RejectsConflictingSchemaDeclarations) {
	const auto empty = capture_spec_diagnostic(
	    [] { static_cast<void>(parse_api_spec("schemas:\n  '': string\nendpoints:\n  - path: /\n")); });
	EXPECT_EQ(empty.code, "spec.invalid_schema_name");
	EXPECT_EQ(empty.span.line, 2U);
	const auto duplicate = capture_spec_diagnostic(
	    [] { static_cast<void>(parse_api_spec("schemas:\n  User:\n    type: string\n    name: Other\n")); });
	EXPECT_EQ(duplicate.code, "spec.duplicate_semantic_key");
	EXPECT_EQ(duplicate.span.line, 4U);
	for (const auto *key : {"type: object", "nullable: true", "min: 0", "name: Other", "values:\n        - open"}) {
		const auto error = capture_spec_diagnostic([&] {
			static_cast<void>(
			    parse_api_spec(std::string("endpoints:\n  - path: /\n    response:\n      $ref: User\n      ") + key));
		});
		EXPECT_EQ(error.code, "spec.invalid_reference");
		EXPECT_EQ(error.span.line, 5U);
	}
}

TEST(SpecParserTest, RejectsMissingRequiredKeys) {
	EXPECT_THROW(static_cast<void>(parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - method: GET
        response:
          status: 200
)")),
	             spec_error);
}

TEST(SpecParserTest, ReportsInvalidIndentationWithLocation) {
	try {
		static_cast<void>(parse_api_spec("resources:\n\t- name: users\n"));
		FAIL() << "expected spec_error";
	} catch (const spec_error &error) {
		EXPECT_EQ(error.line(), 2U);
		EXPECT_EQ(error.column(), 1U);
	}
}

TEST(SpecParserTest, PreservesQuotedHashesWhileIgnoringComments) {
	const auto spec = parse_api_spec(R"(
resources: # root comment
  - name: "users#internal" # resource comment
    endpoints:
      - path: /health # endpoint comment
        response:
          status: 204
)");

	ASSERT_EQ(spec.resources.size(), 1U);
	EXPECT_EQ(spec.resources.front().name, "users#internal");
	ASSERT_EQ(spec.resources.front().endpoints.size(), 1U);
	EXPECT_EQ(spec.resources.front().endpoints.front().path, "/health");
}

TEST(SpecParserTest, RejectsUnsupportedScalarKinds) {
	EXPECT_THROW(static_cast<void>(parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - path: /users
        response:
          body:
            type: uuid
)")),
	             spec_error);
}

TEST(SpecParserTest, RejectsDuplicateKeys) {
	EXPECT_THROW(static_cast<void>(parse_api_spec(R"(
resources:
  - name: users
    name: duplicate
    endpoints:
      - path: /health
)")),
	             spec_error);
}

TEST(SpecParserTest, RejectsUnknownKeys) {
	EXPECT_THROW(static_cast<void>(parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - path: /health
        typo_key: true
)")),
	             spec_error);
}

TEST(SpecParserTest, RejectsInvalidStatusStrings) {
	EXPECT_THROW(static_cast<void>(parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - path: /health
        response:
          status: ok
)")),
	             spec_error);
}

TEST(SpecParserTest, ReportsDuplicateKeysWithStableDiagnostics) {
	const auto item = capture_spec_diagnostic([&] {
		static_cast<void>(parse_api_spec(R"(
resources:
  - name: users
    name: duplicate
    endpoints:
      - path: /health
)"));
	});

	EXPECT_EQ(item.code, "spec.duplicate_key");
	EXPECT_EQ(item.span.line, 4U);
	EXPECT_NE(item.message.find("duplicate key 'name'"), std::string::npos);
}

TEST(SpecParserTest, ReportsUnknownKeysWithStableDiagnostics) {
	const auto item = capture_spec_diagnostic([&] {
		static_cast<void>(parse_api_spec(R"(
resources:
  - name: users
    endpoints:
      - path: /health
        typo_key: true
)"));
	});

	EXPECT_EQ(item.code, "spec.unknown_key");
	EXPECT_EQ(item.span.line, 6U);
	EXPECT_NE(item.message.find("unknown key 'typo_key'"), std::string::npos);
}

TEST(SpecParserTest, ParsesValidationRulesOnParametersAndFields) {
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

	ASSERT_EQ(spec.resources.size(), 1U);
	const auto &endpoint = spec.resources.front().endpoints.front();
	ASSERT_EQ(endpoint.request.parameters.size(), 1U);
	EXPECT_FALSE(endpoint.request.parameters.front().required);
	ASSERT_TRUE(endpoint.request.parameters.front().validation.min.has_value());
	EXPECT_EQ(std::get<std::int64_t>(*endpoint.request.parameters.front().validation.min), 1);
	ASSERT_TRUE(endpoint.request.parameters.front().validation.max.has_value());
	EXPECT_EQ(std::get<std::int64_t>(*endpoint.request.parameters.front().validation.max), 50);
	EXPECT_EQ(endpoint.request.parameters.front().validation.min_span.line, 14U);
	EXPECT_EQ(endpoint.request.parameters.front().validation.max_span.line, 15U);

	ASSERT_TRUE(endpoint.request.body.has_value());
	ASSERT_EQ(endpoint.request.body->fields.size(), 2U);
	const auto &display_name = endpoint.request.body->fields[0];
	ASSERT_NE(display_name.value, nullptr);
	EXPECT_FALSE(display_name.required);
	ASSERT_TRUE(display_name.value->validation.min_length.has_value());
	ASSERT_TRUE(display_name.value->validation.max_length.has_value());
	EXPECT_EQ(*display_name.value->validation.min_length, 3U);
	EXPECT_EQ(*display_name.value->validation.max_length, 32U);
	EXPECT_EQ(display_name.value->validation.min_length_span.line, 22U);
	EXPECT_EQ(display_name.value->validation.max_length_span.line, 23U);

	const auto &rating = endpoint.request.body->fields[1];
	ASSERT_NE(rating.value, nullptr);
	ASSERT_TRUE(rating.value->validation.min.has_value());
	ASSERT_TRUE(rating.value->validation.max.has_value());
	EXPECT_DOUBLE_EQ(std::get<double>(*rating.value->validation.min), 0.5);
	EXPECT_DOUBLE_EQ(std::get<double>(*rating.value->validation.max), 5.0);
}

TEST(SpecParserTest, AcceptsLegacyHexBoundsAndRejectsNonFiniteBounds) {
	const auto parse = [](std::string bound) {
		return parse_api_spec("endpoints:\n  - path: /\n    response:\n      type: double\n      min: " + bound);
	};
	const auto spec = parse("-0x1.8p+1");
	const auto &body = spec.resources.front().endpoints.front().response.body;
	ASSERT_TRUE(body && body->validation.min);
	EXPECT_EQ(std::get<double>(*body->validation.min), -3.0);
	for (auto bound : {"nan", "inf", "-inf"}) {
		const auto item = capture_spec_diagnostic([&] { static_cast<void>(parse(bound)); });
		EXPECT_EQ(item.span.line, 5U);
		EXPECT_NE(item.message.find("finite numeric scalar"), std::string::npos);
	}
}

TEST(SpecParserTest, RejectsInvalidValidationRuleLiterals) {
	const auto item = capture_spec_diagnostic([&] {
		static_cast<void>(parse_api_spec(R"(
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
              min: first
        response:
          status: 204
)"));
	});

	EXPECT_EQ(item.code, "spec.parse");
	EXPECT_EQ(item.span.line, 13U);
	EXPECT_NE(item.message.find("validation rule 'min'"), std::string::npos);
}

} // namespace

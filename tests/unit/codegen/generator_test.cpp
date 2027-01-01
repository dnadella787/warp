#include "warp/codegen/generator.hpp"
#include "warp/codegen/detail/model_builder.hpp"
#include "codegen/spec_parser.hpp"
#include "codegen/stub_generator.hpp"

#include <gtest/gtest.h>

#include <stdexcept>
#include <string>

namespace {

using warp::codegen::api_stub_generator;
TEST(ApiStubGeneratorTest, GeneratesModelAndResourceHeadersWithConsistentNames) {
	static constexpr std::string_view yaml = R"(
cpp_namespace: generated_api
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
            - name: x-trace-id
              in: header
              type: string
          body:
            type: object
            fields:
              - name: name
                type: string
                min_length: 3
        response:
          status: 201
          body:
            type: object
            fields:
              - name: id
                type: int64
)";

	const auto generated = api_stub_generator().generate_from_yaml(
	    yaml, {.namespace_name = "generated_api", .model_header_name = "models.hpp"});
	const auto generated_again = api_stub_generator().generate_from_yaml(
	    yaml, {.namespace_name = "generated_api", .model_header_name = "models.hpp"});

	EXPECT_NE(generated.model_header.find("namespace generated_api {"), std::string::npos);
	EXPECT_NE(generated.model_header.find("struct [[= warp::model{}]] users_create_user_request {"), std::string::npos);
	EXPECT_NE(generated.model_header.find("warp::min_length{3}"), std::string::npos);
	EXPECT_NE(generated.model_header.find("warp::codegen::parameter_location::header"), std::string::npos);
	EXPECT_NE(generated.model_header.find("warp::wire_name{\"x-trace-id\"}"), std::string::npos);
	EXPECT_EQ(generated.model_header.find("class Builder {"), std::string::npos);
	EXPECT_EQ(generated.model_header.find("set_user_id("), std::string::npos);
	EXPECT_NE(generated.resource_header.find("#include \"models.hpp\""), std::string::npos);
	EXPECT_NE(generated.resource_header.find("using users_api_routes = warp::codegen::generated_resource<"),
	          std::string::npos);
	EXPECT_NE(generated.resource_header.find("namespace generated_api::codegen_detail {"), std::string::npos);
	EXPECT_NE(generated.resource_header.find("warp::http::reflected_request<generated_api::users_create_user_request>"),
	          std::string::npos);
	EXPECT_EQ(generated.resource_header.find("_validator"), std::string::npos);
	EXPECT_NE(generated.resource_header.find("using users_create_user_endpoint_spec = warp::http::endpoint<"),
	          std::string::npos);
	EXPECT_NE(generated.resource_header.find("Service, users_create_user_endpoint_spec,"), std::string::npos);
	EXPECT_NE(generated.resource_header.find("using users_create_user_request_endpoint = "
	                                         "warp::codegen::generated_endpoint<"),
	          std::string::npos);
	EXPECT_NE(generated.resource_header.find("using users_create_user_request_handler_result = "
	                                         "warp::http::handler_result<generated_api::users_create_user_response>;"),
	          std::string::npos);
	EXPECT_NE(generated.resource_header.find("struct users_create_user_request_handler_selector {"), std::string::npos);
	EXPECT_NE(
	    generated.resource_header.find("generated_api::codegen_detail::users_create_user_request_handler_selector>;"),
	    std::string::npos);
	EXPECT_EQ(generated.model_header, generated_again.model_header);
	EXPECT_EQ(generated.resource_header, generated_again.resource_header);
}

TEST(ApiStubGeneratorTest, ChoosesExecutionPerOperationIncludingEmptyResponses) {
	const auto generated = api_stub_generator().generate_from_yaml(R"(
name: tasks
endpoints:
  - name: first
    path: /first
  - name: second
    path: /second
    async: false
  - name: third
    path: /third
    async: true
    response:
      status: 204
)");
	const auto &header = generated.resource_header;
	EXPECT_NE(header.find("virtual ::generated::tasks_first_response (first)("), std::string::npos);
	EXPECT_NE(header.find("virtual ::generated::tasks_second_response (second)("), std::string::npos);
	EXPECT_NE(header.find("virtual warp::awaitable<::generated::tasks_third_response> (third)("), std::string::npos);
}

TEST(ApiStubGeneratorTest, ReportsBadAsyncAndInterfaceNameCollision) {
	try {
		(void)api_stub_generator().generate_from_yaml("endpoints:\n  - path: /bad\n    async: later");
		FAIL() << "accepted invalid async value";
	} catch (const warp::codegen::spec_error &error) {
		EXPECT_EQ(error.line(), 3);
		EXPECT_EQ(error.column(), 11);
		EXPECT_NE(error.item().message.find("async"), std::string::npos);
	}
	EXPECT_THROW((void)api_stub_generator().generate_from_yaml(
	                 "name: users\nendpoints:\n  - name: users_resource\n    path: /bad"),
	             warp::codegen::diagnostic_error);
}

TEST(ApiStubGeneratorTest, RejectsSchemaNamedAfterInterface) {
	EXPECT_THROW((void)api_stub_generator().generate_from_yaml(R"(
name: users
endpoints:
  - path: /users
    response:
      type: object
      name: users_resource
      fields:
        - name: id
          type: int64
)"),
	             warp::codegen::diagnostic_error);
}

TEST(ApiStubGeneratorTest, QualifiesSharedTypesEvenWhenFieldsHideTheirNames) {
	const auto generated = api_stub_generator().generate_from_yaml(R"(
cpp_namespace: app::api
schemas:
  Team:
    type: object
    fields:
      - name: user
        $ref: User
      - name: peers
        type: array
        items:
          $ref: User
  User:
    type: object
    fields:
      - name: id
        type: int64
endpoints:
  - path: /team
    method: POST
    request:
      $ref: Team
    response:
      $ref: User
)");
	const auto &header = generated.model_header;
	EXPECT_NE(header.find("::app::api::user user {};"), std::string::npos);
	EXPECT_NE(header.find("std::vector<::app::api::user> peers {};"), std::string::npos);
	EXPECT_NE(header.find("::app::api::user body {};"), std::string::npos);
	EXPECT_NE(header.find("::app::api::team body {};"), std::string::npos);
}

TEST(ApiStubGeneratorTest, RejectsSharedSchemasThatHideGeneratedNames) {
	for (const auto *name : {"codegen_detail", "std", "warp", "generated", "users_get_request_handler_result",
	                         "users_get_request_endpoint", "users_get_request_route"}) {
		SCOPED_TRACE(name);
		const auto spec = std::string("schemas:\n  ") + name + R"(:
    type: object
    fields:
      - name: id
        type: int64
name: users
endpoints:
  - name: get
    path: /users
)";
		EXPECT_THROW((void)api_stub_generator().generate_from_yaml(spec), warp::codegen::diagnostic_error);
	}
}

TEST(ApiStubGeneratorTest, RejectsNamespaceOverrideMismatchForModels) {
	const auto spec = warp::codegen::parse_api_spec(R"(
cpp_namespace: generated_api
resources:
  - name: users
    endpoints:
      - path: /health
        response:
          status: 204
)");

	const auto model = warp::codegen::build_api_model(spec);
	EXPECT_THROW(
	    static_cast<void>(warp::codegen::stub_generator().generate(model, {.namespace_name = "other_namespace"})),
	    std::invalid_argument);
}

} // namespace

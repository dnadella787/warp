#include "codegen/data_class_emitter.hpp"
#include "warp/codegen/detail/model_builder.hpp"
#include "codegen/spec_parser.hpp"

#include <gtest/gtest.h>

#include <string>

namespace {

using warp::codegen::build_api_model;
using warp::codegen::data_class_emitter;
using warp::codegen::parse_api_spec;

std::size_t substring_count(const std::string &text, const std::string &needle) {
	if (needle.empty()) {
		return 0;
	}

	std::size_t count = 0;
	std::size_t pos = 0;
	while ((pos = text.find(needle, pos)) != std::string::npos) {
		++count;
		pos += needle.size();
	}
	return count;
}

TEST(DataClassEmitterTest, EmitsBodySchemasAndEndpointContracts) {
	const auto spec = parse_api_spec(R"(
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
            - name: verbose
              in: query
              type: bool
              required: false
          body:
            type: object
            fields:
              - name: addresses
                type: array
                items:
                  type: object
                  fields:
                    - name: city
                      type: string
              - name: profile
                type: object
                fields:
                  - name: display-name
                    type: string
        response:
          status: 201
          body:
            type: object
            fields:
              - name: id
                type: int64
)");

	const auto output = data_class_emitter().emit_header(build_api_model(spec));
	EXPECT_NE(output.find("namespace generated_api {"), std::string::npos);
	EXPECT_NE(output.find("#include \"warp/json.hpp\""), std::string::npos);
	EXPECT_NE(output.find("struct [[= warp::model{}]] users_create_user_request_body_addresses_item {"),
	          std::string::npos);
	EXPECT_NE(output.find("struct [[= warp::model{}]] users_create_user_request_body_profile {"), std::string::npos);
	EXPECT_NE(output.find("struct [[= warp::model{}]] users_create_user_request_body {"), std::string::npos);
	EXPECT_NE(output.find("struct [[= warp::model{}]] users_create_user_request {"), std::string::npos);
	EXPECT_NE(output.find("std::string user_id {};"), std::string::npos);
	EXPECT_NE(output.find("std::optional<bool> verbose {};"), std::string::npos);
	EXPECT_NE(output.find("users_create_user_request_body body {};"), std::string::npos);
	EXPECT_NE(output.find("struct [[= warp::model{}]] users_create_user_response_body {"), std::string::npos);
	EXPECT_NE(output.find("struct [[= warp::model{}]] users_create_user_response {"), std::string::npos);
	EXPECT_NE(output.find("static constexpr unsigned status_code = 201;"), std::string::npos);
	EXPECT_NE(output.find("warp::wire_name{\"display-name\"}"), std::string::npos);
	EXPECT_NE(output.find("warp::codegen::parameter_location::path"), std::string::npos);
	EXPECT_NE(output.find("warp::codegen::parameter_location::query"), std::string::npos);
	EXPECT_EQ(output.find("tag_invoke"), std::string::npos);
	EXPECT_EQ(output.find("json_object_contract"), std::string::npos);
	EXPECT_EQ(output.find("class Builder {"), std::string::npos);
	EXPECT_EQ(output.find("[[nodiscard]] static Builder builder() {"), std::string::npos);
	EXPECT_EQ(output.find("set_user_id("), std::string::npos);
	EXPECT_EQ(output.find("user_id() const & noexcept"), std::string::npos);
	EXPECT_EQ(output.find("inline users_create_user_request_body tag_invoke("), std::string::npos);
	EXPECT_EQ(output.find("users_create_user_request_body &&input) {"), std::string::npos);
	EXPECT_EQ(substring_count(output, "struct [[= warp::model{}]] users_create_user_request_body_profile"), 1U);
}

TEST(DataClassEmitterTest, DeclaresSharedEnumsOnceBeforeUseAndPreservesWireNames) {
	const auto spec = parse_api_spec(R"(
cpp_namespace: generated_api
schemas:
  State:
    type: enum
    values:
      - in-progress
      - shipped
      - linux
      - unix
name: orders
endpoints:
  - name: update
    method: POST
    path: /orders
    request:
      body:
        type: object
        fields:
          - name: state
            $ref: State
          - name: history
            type: array
            items:
              $ref: State
    response:
      status: 200
      body:
        $ref: State
)");

	const auto output = data_class_emitter().emit_header(build_api_model(spec));
	const auto declaration = "enum class [[= warp::model{}]] state {";
	EXPECT_EQ(substring_count(output, declaration), 1U);
	const auto body =
	    output.find("struct [[= warp::model{}, = warp::codegen::enum_fields{}]] orders_update_request_body");
	ASSERT_NE(body, std::string::npos);
	EXPECT_LT(output.find(declaration), body);
	EXPECT_NE(output.find(R"(in_progress [[= warp::wire_name{"in-progress"}]],)"), std::string::npos);
	EXPECT_NE(output.find(R"(linux_ [[= warp::wire_name{"linux"}]],)"), std::string::npos);
	EXPECT_NE(output.find(R"(unix_ [[= warp::wire_name{"unix"}]],)"), std::string::npos);
	EXPECT_NE(output.find("::generated_api::state state {};"), std::string::npos);
	EXPECT_NE(output.find("std::vector<::generated_api::state> history {};"), std::string::npos);
	EXPECT_NE(output.find("::generated_api::state body {};"), std::string::npos);
}

TEST(DataClassEmitterTest, OmitsBodyMembersWhenRequestOrResponseHasNoBody) {
	const auto spec = parse_api_spec(R"(
resources:
  - name: system
    endpoints:
      - name: health
        path: /health
        response:
          status: 204
)");

	const auto output = data_class_emitter().emit_header(build_api_model(spec));

	EXPECT_NE(output.find("struct [[= warp::model{}]] system_health_request {"), std::string::npos);
	EXPECT_NE(output.find("struct [[= warp::model{}]] system_health_response {"), std::string::npos);
	EXPECT_NE(output.find("static constexpr unsigned status_code = 204;"), std::string::npos);
	EXPECT_EQ(substring_count(output, " body {};"), 0U);
}

} // namespace

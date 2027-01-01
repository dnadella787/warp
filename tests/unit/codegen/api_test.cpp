#include "../../../examples/codegen/embedded_users.hpp"
#include <warp/json.hpp>

#include <boost/json/parse.hpp>
#include <gtest/gtest.h>

namespace {
constexpr unsigned char items[] = {
#embed "../../../examples/codegen/items_api.yaml"
};
constexpr unsigned char other_items[] = {
#embed "../../../examples/codegen/items_api.yaml"
};
constexpr unsigned char nested[] = {
#embed "../../fixtures/codegen/nested_validation_api.yaml"
};
constexpr unsigned char arrays[] = {
#embed "../../fixtures/codegen/scalar_arrays.yaml"
};
constexpr unsigned char overloaded[] = {
#embed "../../fixtures/codegen/overloaded_handler_api.yaml"
};

// Embedded APIs never declare an interface, so its name stays available.
constexpr unsigned char names[] = R"(
name: users
endpoints:
  - name: users_resource
    path: /users
    response:
      type: object
      name: users_resource
      fields:
        - name: id
          type: int64
)";
using named_response = warp::api<names, sizeof(names) - 1>::response<"users_resource">;
static_assert(std::same_as<decltype(named_response::body.id), std::int64_t>);

using users = embedded_users::api;
using request = users::request<"create_user">;
using response = users::response<"create_user">;
static_assert(std::is_aggregate_v<request> && std::is_aggregate_v<response>);
static_assert(std::same_as<request, users::request<"users", "create_user">>);
static_assert(std::same_as<decltype(request::verbose), std::optional<bool>>);
static_assert(std::same_as<decltype(request::body.nickname), std::optional<std::string>>);
static_assert(response {}.body.id == 0 && !response {}.body.active);
static_assert(response {.body = {.id = 42, .active = true}}.body.id == 42);
static_assert(std::is_empty_v<users::response<"health">>);
static_assert(!std::same_as<users::request<"health">, users::response<"health">>);

constexpr auto members = std::define_static_array(
    std::meta::nonstatic_data_members_of(^^request, std::meta::access_context::unprivileged()));
static_assert(members.size() == 5);
static_assert(std::meta::identifier_of(members[0]) == "user_id");
static_assert(std::meta::identifier_of(members[1]) == "verbose");
static_assert(std::meta::identifier_of(members[2]) == "filter");
static_assert(std::meta::identifier_of(members[3]) == "x_trace_id");
static_assert(std::meta::identifier_of(members[4]) == "body");
using location = warp::codegen::parameter_location;
consteval location binding(std::meta::info member) {
	return std::meta::extract<location>(std::meta::annotations_of_with_type(member, ^^location).at(0));
}
static_assert(binding(members[0]) == location::path && binding(members[1]) == location::query &&
              binding(members[3]) == location::header);
constexpr auto trace = std::get<3>(warp::codegen::json_object_contract<request>::fields);
static_assert(std::string_view(trace.wire_name) == "x-trace-id" && trace.validation.min_length == 3);

using health = warp::api<overloaded>;
static_assert(std::is_empty_v<health::request<"admin", "health">>);
static_assert(std::same_as<decltype(health::request<"users", "health">::user_id), std::string>);
using create = warp::api<items>::request<"create">;
static_assert(!std::same_as<create, warp::api<other_items>::request<"create">>);
static_assert(std::same_as<decltype(create::body), std::string>);
static_assert(std::same_as<decltype(warp::api<items>::response<"create">::body), std::string>);

TEST(EmbeddedApi, NestedModelsKeepWireNamesAndValidateSeparately) {
	using batch = warp::api<nested>::request<"create_batch">;
	const auto json = boost::json::parse(R"({"items":[],"counts":[],"extras":[{"profile":{"display-name":"Al"}}]})");
	batch input {.body = boost::json::value_to<decltype(batch::body)>(json)};
	EXPECT_EQ(boost::json::value_from(input.body), json);
	auto error = warp::validate(input);
	ASSERT_TRUE(error);
	EXPECT_EQ(error->field_path, "body.extras[0].profile.display-name");
	input.body.extras.reset();
	input.threshold = 0.12345670;
	error = warp::validate(input);
	ASSERT_TRUE(error);
	EXPECT_EQ(error->field_path, "threshold");
	input.threshold = 0.12345671;
	EXPECT_FALSE(warp::validate(input));

	warp::api<nested>::request<"import_rows"> rows {.body = {{{.count = 1}, {.count = 0}}}};
	error = warp::validate(rows);
	ASSERT_TRUE(error);
	EXPECT_EQ(error->field_path, "body[0][1].count");
}

TEST(EmbeddedApi, ScalarLeavesPreserveBoundsAndIndices) {
	using submit = warp::api<arrays>::request<"submit">;
	using body = decltype(submit::body);
	static_assert(std::same_as<decltype(body::contract_assert_), std::optional<bool>>);
	static_assert(std::same_as<decltype(body::row_values), std::optional<std::vector<std::vector<std::int64_t>>>>);
	const auto json = boost::json::parse(R"({"row-values":[[],[9007199254740993,9007199254740992]],"tags":["long"]})");
	auto value = boost::json::value_to<body>(json);
	EXPECT_EQ(boost::json::value_from(value), json);
	auto error = warp::validate(value);
	ASSERT_TRUE(error);
	EXPECT_EQ(error->field_path, "row-values[1][1]");
	value.row_values.reset();
	error = warp::validate(value);
	ASSERT_TRUE(error);
	EXPECT_EQ(error->field_path, "tags[0]");
	warp::api<arrays>::response<"submit"> result {.body = 0.12345680};
	EXPECT_TRUE(warp::validate(result));
	result.body = 0.12345679;
	EXPECT_FALSE(warp::validate(result));
}
} // namespace

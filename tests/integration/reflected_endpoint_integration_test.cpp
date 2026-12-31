#include "codegen/embedded_users.hpp"
#include "support/integration/http_integration_harness.hpp"
#include "warp/http/embedded.hpp"

#include <gtest/gtest.h>

#include <atomic>

namespace {

namespace http = warp::http;
namespace support = warp::tests::integration_support;
using boost::beast::http::status;

struct[[= warp::model {}]] user {
	[[= warp::min_length {3}]] std::string name;
	[[= warp::max_length {5}]] std::optional<std::string> nickname;
};

struct create_request {
	// Body first exercises the ordering guarantee for handwritten inputs.
	user body;
	[[ = http::path_param, = warp::min_length {3} ]] std::string user_id;
	[[= http::query_param]] std::optional<bool> verbose;
	[[ = http::query_param, = warp::min_length {2} ]] std::optional<std::string> filter;
	[[ = http::header_param, = warp::wire_name {"x-trace-id"}, = warp::min_length {3} ]] std::string x_trace_id;
};

struct[[= warp::model {}]] created_user {
	int id;
	bool active;
};

struct create_response {
	static constexpr unsigned status_code = 201;
	created_user body;
};

template <typename Create>
void check_users() {
	std::atomic<int> calls {};
	warp::server::server_builder builder;
	builder.route<Create>([&](typename Create::request_type req) {
		++calls;
		return typename Create::response_type {.body = {.id = 42,
		                                                .active = req.verbose.value_or(false) && req.filter == "all" &&
		                                                          req.user_id == "alice" && req.x_trace_id == "abc" &&
		                                                          req.body.name == "Alice"}};
	});
	support::server_fixture fixture(std::move(builder));
	auto client = support::connect_client(fixture.port);
	auto post = [&](std::string target, std::string body, std::string trace = "abc",
	                std::string type = "application/json") {
		support::send_requests(*client, "POST /users/" + target + " HTTP/1.1\r\nHost: localhost\r\nx-trace-id: " +
		                                    trace + "\r\nContent-Type: " + type +
		                                    "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body);
		return support::read_response(*client);
	};
	auto violation = [](const auto &response, std::string_view message) {
		ASSERT_EQ(response.result(), status::bad_request);
		const auto json = support::parse_object_body(response);
		EXPECT_EQ(json.at("code").as_string(), "constraint_violation");
		EXPECT_EQ(json.at("error").as_string(), message);
	};
	const std::string invalid = R"({"name":"Al"})";
	violation(post("x?filter=x", invalid, "x"), "invalid path parameter 'user_id': length must be >= 3");
	violation(post("alice?filter=x", invalid, "x"), "invalid query parameter 'filter': length must be >= 2");
	violation(post("alice", invalid, "x"), "invalid header 'x-trace-id': length must be >= 3");
	violation(post("alice", invalid), "invalid JSON body field 'name': length must be >= 3");
	violation(post("alice", R"({"name":"Alice","nickname":"too long"})"),
	          "invalid JSON body field 'nickname': length must be <= 5");
	// Structural errors precede all constraint checks.
	EXPECT_EQ(support::parse_object_body(post("x", "{")).at("code").as_string(), "invalid_json");
	EXPECT_EQ(support::parse_object_body(post("x", "{}")).at("code").as_string(), "json_schema_mismatch");
	EXPECT_EQ(post("x", invalid, "abc", "text/plain").result(), status::unsupported_media_type);
	EXPECT_EQ(calls.load(), 0);
	auto created = post("alice?verbose=true&filter=all", R"({"name":"Alice"})", "abc", "application/vnd.warp+json");
	ASSERT_EQ(created.result(), status::created);
	auto json = support::parse_object_body(created);
	EXPECT_EQ(json.at("id").as_int64(), 42);
	EXPECT_TRUE(json.at("active").as_bool());
	EXPECT_EQ(calls.load(), 1);
}

TEST(ReflectedEndpointIntegrationTest, HandwrittenUsers) {
	using create =
	    http::endpoint<http::route_spec<http::method::post, "/users/{user_id}">,
	                   http::reflected_request<create_request>, http::json_response_contract<create_response>>;
	check_users<create>();
}

TEST(ReflectedEndpointIntegrationTest, EmbeddedUsers) {
	check_users<http::embedded_endpoint<embedded_users::api, "users", "create_user">>();
}

} // namespace

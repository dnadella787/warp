#include "generated_nested_validation_api_resources.hpp"
#include "support/integration/http_integration_harness.hpp"

#include <gtest/gtest.h>

#include <boost/beast/http.hpp>

#include <concepts>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "warp/warp.hpp"
#include "warp/http/embedded.hpp"

namespace warp::tests {

namespace http = boost::beast::http;
namespace support = integration_support;
namespace generated = ::generated_nested_api;

constexpr unsigned char nested_yaml[] = {
#embed "../fixtures/codegen/nested_validation_api.yaml"
};
using nested_api = warp::api<nested_yaml>;

static_assert(
    std::same_as<decltype(generated::batches_create_batch_request::body.counts), std::vector<generated::count_entry>>);
static_assert(std::same_as<decltype(generated::batches_import_rows_request::body),
                           std::vector<std::vector<generated::count_entry>>>);
static_assert(std::same_as<decltype(nested_api::request<"import_rows">::body),
                           std::vector<decltype(nested_api::request<"create_batch">::body.counts)>>);

template <typename contract>
void check_double_bounds() {
	auto parse = [](std::string threshold, std::string score) {
		warp::request req(warp::method::post, "/batches?threshold=" + threshold, 11);
		req.set(http::field::content_type, "application/json");
		req.body() = R"({"counts":[],"items":[],"score":)" + score + "}";
		return contract::parse(req);
	};
	EXPECT_TRUE(parse("0.12345671", "0.12345679").has_value());
	EXPECT_TRUE(parse("0.12345679", "0.12345671").has_value());
	EXPECT_FALSE(parse("0.12345670", "0.12345675").has_value());
	EXPECT_FALSE(parse("0.12345680", "0.12345675").has_value());
	EXPECT_FALSE(parse("0.12345675", "0.12345670").has_value());
	EXPECT_FALSE(parse("0.12345675", "0.12345680").has_value());
}

TEST(GeneratedNestedValidationIntegrationTest, PreservesDoubleBoundsForParametersAndFields) {
	check_double_bounds<generated::batches_create_batch_endpoint_spec::request_contract_type>();
	check_double_bounds<warp::http::embedded_endpoint<nested_api, "create_batch">::request_contract_type>();
}

template <typename endpoint>
void check_rows() {
	int calls = 0;
	auto handler = endpoint::bind([&](typename endpoint::request_type) {
		++calls;
		return typename endpoint::response_type {};
	});
	warp::request req(warp::method::post, "/rows", 11);
	req.set(http::field::content_type, "application/json");
	req.body() = R"([[],[{"count":2},{"count":0}]])";
	const auto response = handler(req);
	EXPECT_EQ(calls, 0);
	ASSERT_EQ(response.result(), http::status::bad_request);
	const auto body = boost::json::parse(response.body()).as_object();
	EXPECT_EQ(body.at("code").as_string(), "constraint_violation");
	EXPECT_EQ(body.at("error").as_string(), "invalid JSON body field '[1][1].count': must be >= 1");
}

TEST(GeneratedNestedValidationIntegrationTest, ValidatesTopLevelNestedArraysBeforeInvokingHandler) {
	check_rows<generated::batches_import_rows_endpoint_spec>();
	check_rows<warp::http::embedded_endpoint<nested_api, "import_rows">>();
}

template <typename contract>
void check_batch() {
	warp::request req(warp::method::post, "/batches", 11);
	req.set(http::field::content_type, "application/json");
	req.body() = R"({"counts":[],"items":[]})";
	EXPECT_TRUE(contract::parse(req).has_value());
	req.body() =
	    R"({"counts":[],"items":[],"extras":[{"profile":{"display-name":"Ada"}},{"profile":{"display-name":"A"}}]})";
	auto parsed = contract::parse(req);
	ASSERT_FALSE(parsed.has_value());
	EXPECT_EQ(parsed.error().message, "invalid JSON body field 'extras[1].profile.display-name': length must be >= 3");
	req.body() = R"({"items":[],"counts":[{"count":11}],"extras":[{"profile":{"display-name":"A"}}]})";
	parsed = contract::parse(req);
	ASSERT_FALSE(parsed.has_value());
	EXPECT_EQ(parsed.error().message, "invalid JSON body field 'counts[0].count': must be <= 10");
	req.target("/batches?threshold=0");
	req.refresh_target_metadata();
	parsed = contract::parse(req);
	ASSERT_FALSE(parsed.has_value());
	EXPECT_TRUE(parsed.error().message.starts_with("invalid query parameter 'threshold'"));
}

TEST(GeneratedNestedValidationIntegrationTest, ValidatesOptionalArrayAfterRequiredArrayAndParameters) {
	check_batch<generated::batches_create_batch_endpoint_spec::request_contract_type>();
	check_batch<warp::http::embedded_endpoint<nested_api, "create_batch">::request_contract_type>();
}

class generated_nested_validation_resource {
public:
	generated::batches_import_rows_response import_rows(generated::batches_import_rows_request) {
		return {};
	}

	generated::batches_create_batch_response create_batch(generated::batches_create_batch_request) {
		generated::batches_create_batch_response response;
		response.body.accepted = true;
		return response;
	}
};

TEST(GeneratedNestedValidationIntegrationTest, ReportsNestedArrayObjectValidationPaths) {
	auto service = std::make_shared<generated_nested_validation_resource>();
	generated::batches_api_routes<generated_nested_validation_resource> routes(service);

	std::optional<support::server_fixture> fixture;
	try {
		fixture.emplace(warp::server::server_builder().register_resource(routes));
	} catch (const std::exception &ex) {
		if (std::string(ex.what()).find("Operation not permitted") != std::string::npos) {
			GTEST_SKIP() << ex.what();
		}
		throw;
	}

	auto client = support::connect_client(fixture->port);
	const std::string request_body = R"({"counts":[],"items":[{"name":"x"}]})";
	const std::string payload = "POST /batches HTTP/1.1\r\n"
	                            "Host: 127.0.0.1\r\n"
	                            "Connection: close\r\n"
	                            "Content-Type: application/json\r\n"
	                            "Content-Length: " +
	                            std::to_string(request_body.size()) +
	                            "\r\n"
	                            "\r\n" +
	                            request_body;
	support::send_requests(*client, payload);

	const auto response = support::read_response(*client);
	const auto body = support::parse_object_body(response);

	EXPECT_EQ(response.result(), http::status::bad_request);
	EXPECT_EQ(std::string(body.at("error").as_string()),
	          "invalid JSON body field 'items[0].name': length must be >= 3");
}

} // namespace warp::tests

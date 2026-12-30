#include "typed_items.hpp"
#include "support/integration/http_integration_harness.hpp"
#include "typed_endpoints_resources.hpp"

#include <boost/asio/post.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <stdexcept>
#include <string>

namespace {

namespace http = warp::http;
namespace support = warp::tests::integration_support;
using boost::beast::http::status;

template <typename Endpoint>
struct items {
	mutable std::atomic<int> calls {0};

	warp::awaitable<http::handler_result<typename Endpoint::response_type>>
	create(const typename Endpoint::request_type &req) const {
		co_await boost::asio::post(boost::asio::use_awaitable);
		++calls;
		if (!req.publish) {
			co_return warp::response::conflict("unpublished");
		}
		if (req.id == 13) {
			throw std::runtime_error("handler failed");
		}
		co_return typename Endpoint::response_type {std::to_string(req.id) + "-" + req.x_trace + "-" + req.body};
	}
};

template <typename Create, typename Health, warp::event_loop_mode Mode>
void check_endpoints() {
	warp::server::server_builder builder;
	auto service = std::make_shared<items<Create>>();
	std::weak_ptr observed = service;
	builder.route<Create>(std::move(service), &items<Create>::create);
	builder.route<Health>([](typename Health::request_type) noexcept { return typename Health::response_type {}; });
	support::server_fixture fixture(std::move(builder), support::event_loop_mode_tag<Mode> {});
	auto client = support::connect_client(fixture.port);
	auto post = [&](std::string target, std::string body = R"("book")", std::string type = "application/json",
	                std::string trace = "x-trace: abc\r\n") {
		support::send_requests(*client, "POST /items/" + target + " HTTP/1.1\r\nHost: localhost\r\n" + trace +
		                                    "Content-Type: " + type +
		                                    "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body);
		return support::read_response(*client);
	};

	EXPECT_EQ(post("bad?publish=true").result(), status::bad_request);
	EXPECT_EQ(post("42").result(), status::not_found);
	EXPECT_EQ(post("42?publish=true", R"("book")", "application/json", "").result(), status::bad_request);
	EXPECT_EQ(post("42?publish=true", "{").result(), status::bad_request);
	EXPECT_EQ(post("42?publish=true", "book", "text/plain").result(), status::unsupported_media_type);
	const auto invalid = post("0?publish=true");
	EXPECT_EQ(invalid.result(), status::bad_request);
	EXPECT_EQ(support::parse_object_body(invalid).at("code").as_string(), "constraint_violation");
	ASSERT_FALSE(observed.expired());
	EXPECT_EQ(observed.lock()->calls.load(), 0);

	const auto created = post("42?publish=true");
	EXPECT_EQ(created.result(), status::created);
	EXPECT_EQ(created.body(), R"("42-abc-book")");
	EXPECT_TRUE(created.keep_alive());
	const auto raw = post("42?publish=false");
	EXPECT_EQ(raw.result(), status::conflict);
	EXPECT_EQ(raw.body(), warp::response::conflict("unpublished").body());
	EXPECT_EQ(post("13?publish=true").result(), status::internal_server_error);
	EXPECT_EQ(observed.lock()->calls.load(), 3);

	support::send_requests(*client, "GET /health HTTP/1.0\r\nConnection: close\r\n\r\n");
	const auto health = support::read_response(*client);
	EXPECT_EQ(health.result(), status::no_content);
	EXPECT_TRUE(health.body().empty());
	EXPECT_EQ(health.version(), 10u);
	EXPECT_FALSE(health.keep_alive());
}

template <typename Mode>
class TypedEndpointIntegrationTest : public ::testing::Test {};
using modes = ::testing::Types<support::event_loop_mode_tag<warp::event_loop_mode::callbacks>,
                               support::event_loop_mode_tag<warp::event_loop_mode::coroutines>>;
TYPED_TEST_SUITE(TypedEndpointIntegrationTest, modes);

TYPED_TEST(TypedEndpointIntegrationTest, Handwritten) {
	check_endpoints<handwritten_items::items_create_endpoint_spec, handwritten_items::items_health_endpoint_spec,
	                TypeParam::value>();
}

TYPED_TEST(TypedEndpointIntegrationTest, Generated) {
	check_endpoints<generated_items::items_create_endpoint_spec, generated_items::items_health_endpoint_spec,
	                TypeParam::value>();
}

} // namespace

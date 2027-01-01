#include "orders_resources.hpp"
#include "support/integration/http_integration_harness.hpp"

#include <boost/json/parse.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <concepts>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace api = generated_orders;
namespace support = warp::tests::integration_support;
using boost::beast::http::status;

static_assert(std::same_as<decltype(api::order::history), std::vector<api::order_state>>);
static_assert(std::same_as<decltype(api::orders_echo_response::body), api::order_state>);

constexpr auto order_json = R"({"state":"shipped","priority":"next-day","history":["in-progress"]})";

TEST(GeneratedOrders, PreservesWireNamesForNamedAndInlineEnums) {
	const auto input = boost::json::parse(order_json);
	const auto order = boost::json::value_to<api::order>(input);
	EXPECT_EQ(order.state, api::order_state::shipped);
	EXPECT_EQ(order.priority, api::order_priority::next_day);
	ASSERT_EQ(order.history.size(), 1);
	EXPECT_EQ(order.history.front(), api::order_state::in_progress);
	EXPECT_EQ(boost::json::value_from(order), input);
}

TEST(GeneratedOrders, RejectsUndeclaredWireAndUnderlyingValues) {
	using api::order_state;
	EXPECT_THROW((void)boost::json::value_to<order_state>(boost::json::value("in_progress")), std::invalid_argument);
	EXPECT_THROW((void)boost::json::value_to<order_state>(boost::json::value(0)), std::invalid_argument);
	EXPECT_THROW((void)boost::json::value_from(static_cast<order_state>(42)), std::invalid_argument);
}

template <typename T>
void expect_unknown_state(const char *json) {
	try {
		(void)boost::json::value_to<T>(boost::json::parse(json));
		FAIL() << "accepted an unknown state";
	} catch (const std::invalid_argument &error) {
		EXPECT_TRUE(std::string_view(error.what()).contains("unknown order_state value: lost"));
	}
}

TEST(GeneratedOrders, PreservesUnknownValueDiagnosticsThroughOuterArrays) {
	expect_unknown_state<std::vector<api::order>>(R"([{"state":"lost","priority":"normal","history":[]}])");
	expect_unknown_state<std::vector<std::vector<api::order_state>>>(R"([["lost"]])");
}

struct[[= warp::model {}]] handwritten_order {
	api::order_state state;
};

struct order_context {
	api::order_state state;
};

handwritten_order tag_invoke(boost::json::value_to_tag<handwritten_order>, const boost::json::value &,
                             const order_context &context) {
	return {context.state};
}

TEST(GeneratedOrders, PreservesHandwrittenArrayConversionContext) {
	const auto input = boost::json::parse(R"([{"state":"in-progress"}])");
	const auto orders =
	    boost::json::value_to<std::vector<handwritten_order>>(input, order_context {api::order_state::shipped});
	ASSERT_EQ(orders.size(), 1U);
	EXPECT_EQ(orders.front().state, api::order_state::shipped);
}

struct orders final : api::orders_resource {
	std::atomic<int> calls {};

	api::orders_create_response create(api::orders_create_request request) override {
		++calls;
		return {.body = std::move(request.body)};
	}

	api::orders_echo_response echo(api::orders_echo_request request) override {
		++calls;
		return {.body = request.body == api::orders_echo_request_body::ship ? api::order_state::shipped
		                                                                    : api::order_state::in_progress};
	}
};

TEST(GeneratedOrders, ChecksEnumMembershipBeforeDispatch) {
	auto service = std::make_shared<orders>();
	warp::server::server_builder builder;
	builder.register_resource(service);
	support::server_fixture fixture(std::move(builder));
	auto client = support::connect_client(fixture.port);
	auto post = [&](std::string path, std::string body) {
		support::send_requests(*client, "POST " + path +
		                                    " HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/json\r\n"
		                                    "Content-Length: " +
		                                    std::to_string(body.size()) + "\r\n\r\n" + body);
		return support::read_response(*client);
	};

	const auto invalid = post("/orders", R"({"state":"shipped","priority":"normal","history":["in-progress","lost"]})");
	ASSERT_EQ(invalid.result(), status::bad_request);
	const auto error = support::parse_object_body(invalid);
	EXPECT_EQ(error.at("code").as_string(), "json_schema_mismatch");
	EXPECT_TRUE(invalid.body().contains("invalid field 'history'"));
	EXPECT_TRUE(invalid.body().contains("unknown order_state value: lost"));
	const auto unknown = post("/orders/state", R"("SHIP")");
	ASSERT_EQ(unknown.result(), status::bad_request);
	EXPECT_TRUE(unknown.body().contains("unknown orders_echo_request_body value: SHIP"));
	const auto nul = post("/orders/state", R"("ship\u0000x")");
	ASSERT_EQ(nul.result(), status::bad_request);
	EXPECT_TRUE(nul.body().contains("unknown orders_echo_request_body value"));
	EXPECT_FALSE(nul.body().contains("value: ship"));
	EXPECT_EQ(post("/orders/state", "1").result(), status::bad_request);
	EXPECT_EQ(service->calls.load(), 0);

	const auto created = post("/orders", order_json);
	ASSERT_EQ(created.result(), status::created);
	EXPECT_EQ(boost::json::parse(created.body()), boost::json::parse(order_json));
	const auto echoed = post("/orders/state", R"("start")");
	ASSERT_EQ(echoed.result(), status::ok);
	EXPECT_EQ(echoed.body(), R"("in-progress")");
	EXPECT_EQ(service->calls.load(), 2);
}

} // namespace

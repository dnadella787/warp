#include "interfaces.hpp"
#include "support/integration/http_integration_harness.hpp"

#include <boost/asio/post.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/this_coro.hpp>
#include <future>
#include <gtest/gtest.h>

namespace {
namespace support = warp::tests::integration_support;
using boost::beast::http::status;

struct jobs final : interfaces::jobs_resource {
	warp::awaitable<interfaces::jobs_submit_response> submit(interfaces::jobs_submit_request input) override {
		co_await boost::asio::post(boost::asio::use_awaitable);
		co_return interfaces::jobs_submit_response {.body = input.body + offset};
	}

	interfaces::jobs_ready_response ready(interfaces::jobs_ready_request) override {
		return {};
	}

	int offset = 2;
};

struct admin final : interfaces::admin_resource {
	interfaces::admin_assert_response(assert)(interfaces::admin_assert_request) override {
		return {.body = {.value = "ok"}};
	}

	interfaces::admin_ready_response ready(interfaces::admin_ready_request) override {
		return {};
	}
};

TEST(GeneratedInterface, RegistersOwnersAndChecksScalarBodiesBeforeSuspension) {
	static_assert(std::has_virtual_destructor_v<interfaces::jobs_resource>);
	std::weak_ptr<jobs> owner;
	{
		warp::server::server_builder builder;
		EXPECT_THROW(builder.register_resource(std::shared_ptr<jobs> {}), std::invalid_argument);
		auto service = std::make_shared<jobs>();
		owner = service;
		builder.register_resource(service).register_resource(std::make_shared<admin>());
		service.reset();
		support::server_fixture fixture(std::move(builder));
		ASSERT_FALSE(owner.expired());
		auto client = support::connect_client(fixture.port);
		auto post = [&](std::string_view body) {
			const std::string request = "POST /jobs HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/json\r\n"
			                            "Content-Length: 2\r\n\r\n" +
			                            std::string(body);
			support::send_requests(*client, request);
			return support::read_response(*client);
		};
		const auto invalid = post("-1");
		EXPECT_EQ(invalid.result(), status::bad_request);
		EXPECT_TRUE(invalid.body().contains("constraint_violation"));
		EXPECT_EQ(post("40").body(), "42");
		support::send_requests(*client, support::make_get_request("/admin/assert"));
		EXPECT_EQ(support::read_response(*client).body(), R"({"":"ok"})");
		for (auto path : {"/ready", "/admin/ready"}) {
			support::send_requests(*client, support::make_get_request(path));
			EXPECT_EQ(support::read_response(*client).result(), status::no_content);
		}
	}
	EXPECT_TRUE(owner.expired());
}
TEST(GeneratedInterface, OwnsServiceWhileDestroyingSuspendedHandler) {
	struct pending final : interfaces::jobs_resource, std::enable_shared_from_this<pending> {
		std::promise<void> started;
		bool &alive_at_cleanup;

		explicit pending(bool &alive) : alive_at_cleanup(alive) {
		}

		warp::awaitable<interfaces::jobs_submit_response> submit(interfaces::jobs_submit_request) override {
			struct lifetime_probe {
				std::weak_ptr<pending> owner;
				bool &alive;
				~lifetime_probe() {
					alive = !owner.expired();
				}
			} cleanup {weak_from_this(), alive_at_cleanup};
			boost::asio::steady_timer timer(co_await boost::asio::this_coro::executor, std::chrono::hours(1));
			started.set_value();
			co_await timer.async_wait(boost::asio::use_awaitable);
			co_return interfaces::jobs_submit_response {};
		}

		interfaces::jobs_ready_response ready(interfaces::jobs_ready_request) override {
			return {};
		}
	};

	bool alive_at_cleanup = false;
	{
		auto service = std::make_shared<pending>(alive_at_cleanup);
		auto started = service->started.get_future();
		warp::server::server_builder builder;
		builder.register_resource(service);
		service.reset();
		support::server_fixture fixture(std::move(builder));
		auto client = support::connect_client(fixture.port);
		support::send_requests(*client, "POST /jobs HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/json\r\n"
		                                "Content-Length: 1\r\n\r\n1");
		ASSERT_EQ(started.wait_for(std::chrono::seconds(5)), std::future_status::ready);
	}
	EXPECT_TRUE(alive_at_cleanup);
}

} // namespace

#include "support/integration/http_integration_harness.hpp"
#include "warp/http/embedded.hpp"

#include <boost/asio/post.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <gtest/gtest.h>

#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {
namespace http = warp::http;
namespace support = warp::tests::integration_support;
using boost::beast::http::status;

constexpr unsigned char health_yaml[] = {
#embed "../fixtures/codegen/overloaded_handler_api.yaml"
};
using health_api = warp::api<health_yaml>;
using user_request = health_api::request<"users", "health">;
using user_response = health_api::response<"users", "health">;
using admin_request = health_api::request<"admin", "health">;
using admin_response = health_api::response<"admin", "health">;

struct health_service {
	// Ordinary overload resolution would prefer this non-const overload.
	admin_response health(user_request) {
		throw std::logic_error("wrong response type");
	}

	warp::awaitable<http::handler_result<user_response>> health(const user_request &req) const {
		co_await boost::asio::post(boost::asio::use_awaitable);
		if (req.user_id != active) {
			auto error = warp::response::not_found("inactive");
			error.set("X-Reason", "inactive");
			co_return error;
		}
		co_return user_response {};
	}

	warp::awaitable<admin_response> health(admin_request &&) & {
		co_return admin_response {};
	}

	consteval admin_response health(admin_request) const {
		return {};
	}

	std::string active = "alice";
};

constexpr unsigned char search_yaml[] = R"(
name: catalog
endpoints:
  - name: list
    path: /catalog
    response:
      status: 204
  - name: find-by-tag
    path: /catalog
    request:
      parameters:
        - name: tag
          in: query
          type: string
    response:
      body: string
)";
using catalog = warp::api<search_yaml, sizeof(search_yaml) - 1>;

struct catalog_service {
	catalog::response<"list"> list(const catalog::request<"list"> &&) const & noexcept {
		return {};
	}

	using found = catalog::response<"find-by-tag">;
	http::handler_result<found> find_by_tag(catalog::request<"find-by-tag"> req) const {
		if (req.tag == "hidden")
			return warp::response::conflict("hidden");
		return found {.body = std::move(req.tag)};
	}
};

TEST(EmbeddedResource, ComposesNamedResourcesWithOverloadsAndQueryVariants) {
	std::weak_ptr<health_service> observed;
	{
		auto service = std::make_shared<health_service>();
		observed = service;
		warp::server::server_builder builder;
		builder.register_resource<health_api, "users">(service)
		    .register_resource<health_api, "admin">(service)
		    .register_resource<catalog>(std::make_shared<const catalog_service>())
		    .get<"/ping">([](const warp::request &) { return warp::response::ok("pong"); });
		service.reset();
		support::server_fixture fixture(std::move(builder));
		ASSERT_FALSE(observed.expired());
		auto client = support::connect_client(fixture.port);
		auto get = [&](std::string_view path) {
			support::send_requests(*client, support::make_get_request(path));
			return support::read_response(*client);
		};
		EXPECT_EQ(get("/users/alice/health").result(), status::ok);
		const auto error = get("/users/bob/health");
		EXPECT_EQ(error.result(), status::not_found);
		EXPECT_EQ(error["X-Reason"], "inactive");
		EXPECT_TRUE(error.keep_alive());
		EXPECT_EQ(get("/admin/health").result(), status::no_content);
		EXPECT_EQ(get("/catalog?tag=red").body(), R"("red")");
		EXPECT_EQ(get("/catalog?tag=hidden").result(), status::conflict);
		EXPECT_EQ(get("/catalog?tag=a&tag=b").result(), status::bad_request);
		EXPECT_EQ(get("/catalog?extra=1").result(), status::no_content);
		EXPECT_EQ(get("/ping").body(), "pong");
	}
	EXPECT_TRUE(observed.expired());
}

TEST(EmbeddedResource, RejectsNullOwnersAndDuplicateRoutes) {
	warp::server::server_builder builder;
	EXPECT_THROW(builder.register_resource<catalog>(std::shared_ptr<catalog_service> {}), std::invalid_argument);
	builder.register_resource<health_api, "admin">(std::make_shared<health_service>());
	builder.get<"/admin/health">([](const warp::request &) { return warp::response::ok(); });
	EXPECT_THROW((void)builder.build(), std::invalid_argument);
}
} // namespace

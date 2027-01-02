#include "support/integration/http_integration_harness.hpp"
#include "support/integration/http_db_test_support.hpp"
#include "warp/server/server_builder.hpp"

#include "warp/db/postgres/connection_pool.hpp"

#include <gtest/gtest.h>

#include <boost/asio/system_executor.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace warp::tests {

namespace asio = boost::asio;
namespace http = boost::beast::http;
namespace support = integration_support;

class HttpDbIntegrationTest : public ::testing::Test {
protected:
	void SetUp() override {
		const auto env = support::load_db_env();
		if (!env) {
			GTEST_SKIP() << "Skipping DB integration test: WARP_DB_USER / WARP_DB_PASSWORD / WARP_DB_NAME not set";
		}
		if (const auto probe_error = support::probe_db_connection(*env)) {
			GTEST_SKIP() << "Skipping DB integration test: " << *probe_error;
		}
		config = support::make_db_config(*env);
	}

	db::postgres::connection_config config;
};

TEST_F(HttpDbIntegrationTest, ResultCopyKeepsViewsAliveAfterPoolDestruction) {
	db::postgres::result copy;
	std::string_view name;
	std::string_view value;
	{
		db::postgres::connection_pool pool(asio::system_executor {}, config, 1, 1);
		const auto original = pool.sync_query("select 'Ada' as username, null::text as nickname");
		name = original.column_name(0);
		value = original.value(0, 0);
		copy = original;
	}
	const auto moved = std::move(copy);
	EXPECT_EQ(moved.rows(), 1);
	EXPECT_EQ(moved.columns(), 2);
	EXPECT_EQ(name, "username");
	EXPECT_EQ(value, "Ada");
	EXPECT_FALSE(moved.value_is_null(0, 0));
	EXPECT_TRUE(moved.value_is_null(0, 1));
	EXPECT_TRUE(moved.value(0, 1).empty());
}

TEST_F(HttpDbIntegrationTest, DbRouteReturnsRequestedIdAndDatabaseNameWhenEnvironmentIsConfigured) {
	auto db_pool = std::make_shared<db::postgres::connection_pool>(asio::system_executor {}, config, 4, 2);

	support::server_fixture fixture(
	    warp::server::server_builder().get<"/db/{id}">([db_pool](warp::request req) -> warp::awaitable<warp::response> {
		    const auto id = std::string(req.path_param("id").value_or("0"));
		    const auto result = co_await db_pool->query(std::string("select ") + id +
		                                                "::int as requested_id, current_database() as database_name");
		    co_return warp::response::ok(
		        warp::body_builder()
		            .set("requested_id", result.rows() > 0 ? std::string(result.value(0, 0)) : id)
		            .set("database_name", result.rows() > 0 ? std::string(result.value(0, 1)) : std::string {})
		            .build());
	    }));

	auto client = support::connect_client(fixture.port);
	support::send_requests(*client, support::make_get_request("/db/7", "close"));

	const auto response = support::read_response(*client);
	const auto body = support::parse_object_body(response);
	EXPECT_EQ(response.result(), http::status::ok);
	EXPECT_EQ(std::string(body.at("requested_id").as_string()), "7");
	EXPECT_FALSE(body.at("database_name").as_string().empty());
	EXPECT_TRUE(support::read_until_eof(*client));

	db_pool->close();
}

} // namespace warp::tests

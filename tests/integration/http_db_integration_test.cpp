#include "support/integration/http_integration_harness.hpp"
#include "support/integration/http_db_test_support.hpp"
#include "warp/server/server_builder.hpp"

#include "warp/db/postgres/connection_pool.hpp"

#include <gtest/gtest.h>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/system_executor.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/asio/use_future.hpp>

#include <chrono>
#include <exception>
#include <future>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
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

	asio::awaitable<void> expect_query_failure(asio::awaitable<db::postgres::result> query,
	                                           std::string_view diagnostic) {
		try {
			co_await std::move(query);
			ADD_FAILURE() << "Expected query to fail";
		} catch (const std::exception &error) {
			EXPECT_TRUE(context.get_executor().running_in_this_thread());
			EXPECT_TRUE(std::string_view(error.what()).contains(diagnostic)) << error.what();
		}
		co_await asio::post(asio::use_awaitable);
	}

	void run(asio::awaitable<void> check) {
		auto done = asio::co_spawn(context, std::move(check), asio::use_future);
		context.run();
		done.get();
	}

	asio::io_context context;
	db::postgres::connection_config config;
};

TEST_F(HttpDbIntegrationTest, InvalidSqlReachesAwaiterAndPoolCanRunAnotherQuery) {
	db::postgres::connection_pool pool(asio::system_executor {}, config, 1, 1);
	auto exercise = [&]() -> asio::awaitable<void> {
		co_await expect_query_failure(pool.query("warp_invalid_sql"), "warp_invalid_sql");
		EXPECT_EQ(pool.size(), 0U);
		const auto result = co_await pool.query("select 42");
		EXPECT_TRUE(context.get_executor().running_in_this_thread());
		EXPECT_EQ(result.value(0, 0), "42");
		EXPECT_EQ(pool.size(), 1U);
	};
	run(exercise());
	pool.close();
	EXPECT_EQ(pool.size(), 0U);
}

TEST_F(HttpDbIntegrationTest, FailedConnectionReachesAwaiterAndReleasesSlot) {
	config.database = "warp_missing_database_for_failure_test";
	db::postgres::connection_pool pool(asio::system_executor {}, config, 1, 1);
	run(expect_query_failure(pool.query("select 1"), config.database));
	EXPECT_EQ(pool.size(), 0U);
}

TEST_F(HttpDbIntegrationTest, QueryAwaitedAfterPoolDestructionReportsClosure) {
	auto pending = [&] {
		db::postgres::connection_pool pool(asio::system_executor {}, config, 1, 1);
		return pool.query("select 1");
	}();
	run(expect_query_failure(std::move(pending), "connection pool is closed"));
}

TEST_F(HttpDbIntegrationTest, ClosingPoolFailsWaiterBeforeActiveQueryFinishes) {
	db::postgres::connection_pool pool(asio::system_executor {}, config, 1, 2);
	db::postgres::connection_pool holder(asio::system_executor {}, config, 1, 1);
	// A session lock keeps the only slot occupied until the waiter observes close().
	const auto lock = holder.sync_query("select pg_backend_pid(), pg_advisory_lock(pg_backend_pid())");
	const auto sql = "select pg_advisory_xact_lock(" + std::string(lock.value(0, 0)) + ")";
	auto active = asio::co_spawn(context, pool.query(sql), asio::use_future);
	context.poll();
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while (pool.size() == 0) {
		ASSERT_LT(std::chrono::steady_clock::now(), deadline);
		std::this_thread::yield();
	}

	auto wait = [&]() -> asio::awaitable<void> {
		co_await expect_query_failure(pool.query("select 1"), "connection pool is closed");
		EXPECT_EQ(pool.size(), 1U);
		holder.close();
	};
	auto waiter = asio::co_spawn(context, wait(), asio::use_future);
	// Give the second worker a turn while the slot is held. Posting close
	// immediately can race ahead of the worker and miss the wake-up path.
	context.run_for(std::chrono::milliseconds(100));
	ASSERT_EQ(waiter.wait_for(std::chrono::seconds(0)), std::future_status::timeout);
	pool.close();
	context.run();
	waiter.get();
	active.get();
	EXPECT_EQ(pool.size(), 0U);
}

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

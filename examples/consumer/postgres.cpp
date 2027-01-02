#include "../db_config.hpp"
#include <warp/db/postgres/connection_pool.hpp>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/use_future.hpp>

#include <exception>
#include <iostream>

namespace asio = boost::asio;

asio::awaitable<int> check_database(warp::db::postgres::connection_pool &pool) {
	try {
		const auto rows = co_await pool.query("select 42 as answer");
		co_return rows.rows() == 1 && rows.column_name(0) == "answer" && rows.value(0, 0) == "42" ? 0 : 1;
	} catch (const std::exception &error) {
		std::cerr << "Query failed: " << error.what() << '\n';
		co_return 1;
	}
}

int main() {
	asio::io_context io;
	warp::db::postgres::connection_pool pool(io.get_executor(), example::make_db_config(), 1, 1);
	auto done = asio::co_spawn(io, check_database(pool), asio::use_future);
	io.run();
	return done.get();
}

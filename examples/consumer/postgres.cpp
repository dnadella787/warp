#include "../db_config.hpp"
#include <warp/db/postgres/connection_pool.hpp>

#include <boost/asio/system_executor.hpp>

int main() {
	warp::db::postgres::connection_pool pool(boost::asio::system_executor {}, example::make_db_config(), 1, 1);
	const auto rows = pool.sync_query("select 42 as answer");
	return rows.rows() == 1 && rows.column_name(0) == "answer" && rows.value(0, 0) == "42" ? 0 : 1;
}

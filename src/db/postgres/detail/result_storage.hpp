#pragma once

#include "warp/db/postgres/result.hpp"

#include <pqxx/result>

namespace warp::db::postgres {

struct result::storage {
	pqxx::result rows;
};

} // namespace warp::db::postgres

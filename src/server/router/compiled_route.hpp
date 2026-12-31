#pragma once

#include "warp/http/http.hpp"
#include "warp/server/router/detail/compiled_query_constraint.hpp"
#include "warp/server/router/detail/route_pattern.hpp"

namespace warp::http {

struct compiled_route {
	method verb {};
	route_pattern pattern;
	std::vector<compiled_query_constraint> query_constraints;
};

} // namespace warp::http

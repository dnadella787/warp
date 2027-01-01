#pragma once

#include "warp/json.hpp"
#include "warp/codegen/parameter_location.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace generated_orders {

enum class[[= warp::model {}]] order_state {
	in_progress[[= warp::wire_name {"in-progress"}]],
	shipped,
};

enum class[[= warp::model {}]] order_priority {
	normal,
	next_day[[= warp::wire_name {"next-day"}]],
};

enum class[[= warp::model {}]] orders_echo_request_body {
	start,
	ship,
};

struct[[ = warp::model {}, = warp::codegen::enum_fields {} ]] order {
	::generated_orders::order_state state {};
	::generated_orders::order_priority priority {};
	std::vector<::generated_orders::order_state> history {};
};

struct[[= warp::model {}]] orders_create_request {
	::generated_orders::order body {};
};

struct[[= warp::model {}]] orders_create_response {
	::generated_orders::order body {};
	static constexpr unsigned status_code = 201;
};

struct[[= warp::model {}]] orders_echo_request {
	::generated_orders::orders_echo_request_body body {};
};

struct[[= warp::model {}]] orders_echo_response {
	::generated_orders::order_state body {};
	static constexpr unsigned status_code = 200;
};

} // namespace generated_orders

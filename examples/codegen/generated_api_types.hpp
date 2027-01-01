#pragma once

#include "warp/json.hpp"
#include "warp/codegen/parameter_location.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace generated_api {

struct[[= warp::model {}]] user {
	[[= warp::min_length {3}]] std::string name {};
	[[= warp::max_length {5}]] std::optional<std::string> nickname {};
};

struct[[= warp::model {}]] users_create_user_response_body {
	std::int64_t id {};
	bool active {};
	std::optional<::generated_api::user> user {};
};

struct[[= warp::model {}]] users_create_user_request {
	[[ = warp::codegen::parameter_location::path, = warp::min_length {3} ]] std::string user_id {};
	[[= warp::codegen::parameter_location::query]] std::optional<bool> verbose {};
	[[ = warp::codegen::parameter_location::query, = warp::min_length {2} ]] std::optional<std::string> filter {};
	[[ = warp::codegen::parameter_location::header, = warp::wire_name {"x-trace-id"},
	   = warp::min_length {3} ]] std::string x_trace_id {};
	::generated_api::user body {};
};

struct[[= warp::model {}]] users_create_user_response {
	::generated_api::users_create_user_response_body body {};
	static constexpr unsigned status_code = 201;
};

struct[[= warp::model {}]] users_health_request {};

struct[[= warp::model {}]] users_health_response {
	static constexpr unsigned status_code = 204;
};

} // namespace generated_api

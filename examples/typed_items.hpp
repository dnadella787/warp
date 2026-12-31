#pragma once

#include "warp/http/reflected.hpp"

#include <cstdint>
#include <string>
#include <utility>

namespace handwritten_items {

namespace http = warp::http;

struct create_request {
	[[ = http::path_param, = warp::minimum {1} ]] std::int64_t id;
	[[= http::query_param]] bool publish;
	[[ = http::header_param, = warp::wire_name {"x-trace"} ]] std::string x_trace;
	std::string body;
};

struct create_response {
	std::string body;
};

} // namespace handwritten_items

template <>
struct warp::http::response_contract_traits<handwritten_items::create_response> {
	using response_type = handwritten_items::create_response;
	static constexpr unsigned status_code = 201;
	static constexpr bool has_body = true;
	static std::string &&body(response_type &&value) {
		return std::move(value.body);
	}
};

namespace handwritten_items {

using items_create_endpoint_spec =
    http::endpoint<http::route_spec<http::method::post, "/items/{id}", http::required_query<"publish">>,
                   http::reflected_request<create_request>, http::response_contract_traits<create_response>>;

struct health_request {};
struct health_response {
	static constexpr unsigned status_code = 204;
};
using items_health_endpoint_spec =
    http::endpoint<http::route_spec<http::method::get, "/health">, http::reflected_request<health_request>,
                   http::empty_response_contract<health_response>>;

} // namespace handwritten_items

#pragma once

#include "orders_types.hpp"
#include "warp/codegen/http_adapter.hpp"

namespace generated_orders::codegen_detail {

struct orders_create_request_handler_selector {
	template <typename Signature, typename Service>
	static consteval bool matches() {
		return requires { static_cast<Signature>(&Service::create); };
	}
	template <typename Signature, typename Service>
	static constexpr Signature get() {
		return static_cast<Signature>(&Service::create);
	}
};

struct orders_echo_request_handler_selector {
	template <typename Signature, typename Service>
	static consteval bool matches() {
		return requires { static_cast<Signature>(&Service::echo); };
	}
	template <typename Signature, typename Service>
	static constexpr Signature get() {
		return static_cast<Signature>(&Service::echo);
	}
};

} // namespace generated_orders::codegen_detail

namespace generated_orders {

using orders_create_request_route = warp::http::route_spec<warp::method::post, "/orders">;
using orders_echo_request_route = warp::http::route_spec<warp::method::post, "/orders/state">;

using orders_create_request_handler_result = warp::http::handler_result<generated_orders::orders_create_response>;
using orders_echo_request_handler_result = warp::http::handler_result<generated_orders::orders_echo_response>;

using orders_create_request_contract = warp::http::reflected_request<generated_orders::orders_create_request>;
using orders_create_endpoint_spec =
    warp::http::endpoint<orders_create_request_route, orders_create_request_contract,
                         warp::http::json_response_contract<generated_orders::orders_create_response>>;

template <typename Service>
using orders_create_request_endpoint =
    warp::codegen::generated_endpoint<Service, orders_create_endpoint_spec,
                                      generated_orders::codegen_detail::orders_create_request_handler_selector>;

using orders_echo_request_contract = warp::http::reflected_request<generated_orders::orders_echo_request>;
using orders_echo_endpoint_spec =
    warp::http::endpoint<orders_echo_request_route, orders_echo_request_contract,
                         warp::http::json_response_contract<generated_orders::orders_echo_response>>;

template <typename Service>
using orders_echo_request_endpoint =
    warp::codegen::generated_endpoint<Service, orders_echo_endpoint_spec,
                                      generated_orders::codegen_detail::orders_echo_request_handler_selector>;

template <typename Service>
using orders_api_routes = warp::codegen::generated_resource<Service, orders_create_request_endpoint<Service>,
                                                            orders_echo_request_endpoint<Service>>;

struct orders_resource {
	using WarpRoutes = warp::codegen::interface_routes<orders_resource>;
	virtual ~orders_resource() = default;
	[[= ::generated_orders::orders_create_endpoint_spec {}]] virtual ::generated_orders::orders_create_response(create)(
	    ::generated_orders::orders_create_request request) = 0;
	[[= ::generated_orders::orders_echo_endpoint_spec {}]] virtual ::generated_orders::orders_echo_response(echo)(
	    ::generated_orders::orders_echo_request request) = 0;
};

} // namespace generated_orders

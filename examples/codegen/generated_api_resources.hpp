#pragma once

#include "generated_api_types.hpp"
#include "warp/codegen/http_adapter.hpp"

namespace generated_api::codegen_detail {

struct users_create_user_request_handler_selector {
	template <typename Signature, typename Service>
	static consteval bool matches() {
		return requires { static_cast<Signature>(&Service::create_user); };
	}
	template <typename Signature, typename Service>
	static constexpr Signature get() {
		return static_cast<Signature>(&Service::create_user);
	}
};

struct users_health_request_handler_selector {
	template <typename Signature, typename Service>
	static consteval bool matches() {
		return requires { static_cast<Signature>(&Service::health); };
	}
	template <typename Signature, typename Service>
	static constexpr Signature get() {
		return static_cast<Signature>(&Service::health);
	}
};

} // namespace generated_api::codegen_detail

namespace generated_api {

using users_create_user_request_route = warp::http::route_spec<warp::method::post, "/users/{user_id}">;
using users_health_request_route = warp::http::route_spec<warp::method::get, "/health">;

using users_create_user_request_handler_result = warp::http::handler_result<generated_api::users_create_user_response>;
using users_health_request_handler_result = warp::http::handler_result<generated_api::users_health_response>;

using users_create_user_request_contract = warp::http::reflected_request<generated_api::users_create_user_request>;
using users_create_user_endpoint_spec =
    warp::http::endpoint<users_create_user_request_route, users_create_user_request_contract,
                         warp::http::json_response_contract<generated_api::users_create_user_response>>;

template <typename Service>
using users_create_user_request_endpoint =
    warp::codegen::generated_endpoint<Service, users_create_user_endpoint_spec,
                                      generated_api::codegen_detail::users_create_user_request_handler_selector>;

using users_health_request_contract = warp::http::reflected_request<generated_api::users_health_request>;
using users_health_endpoint_spec =
    warp::http::endpoint<users_health_request_route, users_health_request_contract,
                         warp::http::empty_response_contract<generated_api::users_health_response>>;

template <typename Service>
using users_health_request_endpoint =
    warp::codegen::generated_endpoint<Service, users_health_endpoint_spec,
                                      generated_api::codegen_detail::users_health_request_handler_selector>;

template <typename Service>
using users_api_routes = warp::codegen::generated_resource<Service, users_create_user_request_endpoint<Service>,
                                                           users_health_request_endpoint<Service>>;

struct users_resource {
	using WarpRoutes = warp::codegen::interface_routes<users_resource>;
	virtual ~users_resource() = default;
	[[= ::generated_api::users_create_user_endpoint_spec {}]] virtual warp::awaitable<
	    ::generated_api::users_create_user_response>(create_user)(
	    ::generated_api::users_create_user_request request) = 0;
	[[= ::generated_api::users_health_endpoint_spec {}]] virtual ::generated_api::users_health_response(health)(
	    ::generated_api::users_health_request request) = 0;
};

} // namespace generated_api

#pragma once

#include "warp/http/contracts.hpp"
#include "warp/server/router/route_spec.hpp"

namespace warp::http {

namespace detail {

template <typename Result, typename Response>
concept sync_endpoint_result = std::same_as<Result, Response> || std::same_as<Result, handler_result<Response>>;

template <typename Result, typename Response>
concept endpoint_result = sync_endpoint_result<Result, Response> || std::same_as<Result, awaitable<Response>> ||
                          std::same_as<Result, awaitable<handler_result<Response>>>;

template <typename Handler, typename Response, typename... Args>
concept endpoint_invocable = requires(std::decay_t<Handler> &handler, Args &&...args) {
	{ std::invoke(handler, std::forward<Args>(args)...) } -> endpoint_result<Response>;
};

inline response binding_failure(const request &req, const binding_error &error) {
	return normalize_handler_response(to_error_response(error, req.version()), req.version(), req.keep_alive());
}

template <typename Response, auto Serialize, typename Result>
response finish_endpoint(const request &req, Result &&result) {
	if constexpr (std::same_as<Result, handler_result<Response>>) {
		if (result.has_raw_response()) {
			return normalize_handler_response(std::move(result).raw_response(), req.version(), req.keep_alive());
		}
		return finish_endpoint<Response, Serialize>(req, std::move(result).typed_response());
	} else {
		return normalize_handler_response(Serialize(std::move(result), req.version()), req.version(), req.keep_alive());
	}
}

// The serializer is a compile-time argument so legacy dynamic-status responses
// and fixed contracts share the same two invocation boundaries.
template <request_contract Input, typename Response, auto Serialize, typename Handler>
    requires endpoint_invocable<Handler, Response, typename Input::request_type>
auto bind_handler(Handler &&handler) {
	using result = std::invoke_result_t<std::decay_t<Handler> &, typename Input::request_type>;
	if constexpr (sync_endpoint_result<result, Response>) {
		return [fn = std::forward<Handler>(handler)](const request &req) mutable -> response {
			auto parsed = Input::parse(req);
			if (!parsed.has_value()) {
				return binding_failure(req, parsed.error());
			}
			return finish_endpoint<Response, Serialize>(req, std::invoke(fn, std::move(parsed).value()));
		};
	} else {
		return [fn = std::forward<Handler>(handler)](request req) mutable -> awaitable<response> {
			// Keep both the raw request and the parsed object alive for handlers
			// that borrow fields across suspension.
			auto parsed = Input::parse(req);
			if (!parsed.has_value()) {
				co_return binding_failure(req, parsed.error());
			}
			auto value = co_await std::invoke(fn, std::move(parsed).value());
			co_return finish_endpoint<Response, Serialize>(req, std::move(value));
		};
	}
}

template <request_contract Input, typename Output, typename Handler>
    requires endpoint_invocable<Handler, typename Output::response_type, typename Input::request_type>
auto bind_contract(Handler &&handler) {
	using response_type = typename Output::response_type;
	return bind_handler<Input, response_type, serialize_contract_response<Output, response_type>>(
	    std::forward<Handler>(handler));
}

} // namespace detail

template <route_registration_spec Route, request_contract Input, typename Output>
struct endpoint {
	using route_type = Route;
	using request_contract_type = Input;
	using response_contract_type = Output;
	using request_type = typename Input::request_type;
	using response_type = typename Output::response_type;

	template <typename Handler>
	    requires detail::endpoint_invocable<Handler, response_type, request_type>
	static auto bind(Handler &&handler) {
		return detail::bind_contract<Input, Output>(std::forward<Handler>(handler));
	}
};

template <typename Endpoint>
concept endpoint_spec = route_registration_spec<typename Endpoint::route_type> &&
                        request_contract<typename Endpoint::request_contract_type> && requires {
	                        typename Endpoint::request_type;
	                        typename Endpoint::response_type;
	                        typename Endpoint::response_contract_type;
                        };

} // namespace warp::http

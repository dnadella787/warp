//
// Created by Dhanush Nadella on 4/4/26.
//

#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "warp/server/detail/interceptor_definition.hpp"
#include "warp/server/detail/route_definition.hpp"
#include "warp/server/job.hpp"
#include "warp/server/router/route_types.h"
#include "warp/http/endpoint.hpp"
#include "warp/http/http.hpp"
#include "warp/logging/logger.hpp"
#include "warp/server/router/route_spec.hpp"
#include "warp/server/server.hpp"
#include "warp/ssl/ssl_config.hpp"

namespace warp::http::detail {
template <typename Api, fixed_string... Resource>
struct embedded_resource;
}

namespace warp::server {

class server_builder {
public:
	server_builder() = default;

	server_builder &address(std::string address);
	server_builder &port(std::uint16_t port);
	server_builder &worker_threads(std::size_t count);
	server_builder &logger(log::logger logger);
	server_builder &ssl_config(warp::ssl::ssl_config config);
	server_builder &add_job(job::background_job job);

	template <job::job Job>
	server_builder &add_job(Job job) {
		return add_job(job::make_background_job(std::move(job)));
	}

	/*
	 * `register_resource` accepts lvalue
	 *
	 * Foo f; // lvalue
	 * server_builder().register_resource(f);
	 *
	 * template deduction for forwarding ref gives `Resource = Foo&`
	 * so the parameter type `Resource&&` collapses to `Foo&`
	 *
	 * Foo& &&foo -> Foo &foo from reference collapse (T& && -> T&, T& & -> T&)
	 *
	 * we don't have to worry about rvalue lifetime issues
	 * because the resource_registrable concept requires lvalue
	 */
	template <resource_registrable Resource>
	server_builder &register_resource(Resource &&resource) {
		std::forward<Resource>(resource).register_routes(*this);
		return *this;
	}

	template <typename Service>
	    requires requires { typename Service::WarpRoutes; }
	server_builder &register_resource(const std::shared_ptr<Service> &service) {
		Service::WarpRoutes::register_routes(*this, service);
		return *this;
	}

	// Include <warp/http/embedded.hpp> for registration from an embedded contract.
	template <typename Api, http::fixed_string... Resource, typename Service>
	server_builder &register_resource(const std::shared_ptr<Service> &service) {
		http::detail::embedded_resource<Api, Resource...>::register_routes(*this, service);
		return *this;
	}

	template <http::fixed_string Path, http::query_constraint... QueryConstraints, route_handler H>
	server_builder &get(H &&handler) {
		return route<http::method::get, Path, QueryConstraints...>(std::forward<H>(handler));
	}

	template <http::fixed_string Path, http::query_constraint... QueryConstraints, route_handler H>
	server_builder &post(H &&handler) {
		return route<http::method::post, Path, QueryConstraints...>(std::forward<H>(handler));
	}

	template <http::fixed_string Path, http::query_constraint... QueryConstraints, route_handler H>
	server_builder &put(H &&handler) {
		return route<http::method::put, Path, QueryConstraints...>(std::forward<H>(handler));
	}

	template <http::fixed_string Path, http::query_constraint... QueryConstraints, route_handler H>
	server_builder &delete_(H &&handler) {
		return route<http::method::delete_, Path, QueryConstraints...>(std::forward<H>(handler));
	}

	template <http::endpoint_spec Endpoint, typename H>
	    requires std::is_copy_constructible_v<std::decay_t<H>> &&
	             http::detail::endpoint_invocable<H, typename Endpoint::response_type, typename Endpoint::request_type>
	server_builder &route(H &&handler) {
		return route<typename Endpoint::route_type>(Endpoint::bind(std::forward<H>(handler)));
	}

	template <http::endpoint_spec Endpoint, typename Service, typename Member>
	    requires std::is_member_function_pointer_v<Member> &&
	             http::detail::endpoint_invocable<Member, typename Endpoint::response_type, Service &,
	                                              typename Endpoint::request_type>
	server_builder &route(std::shared_ptr<Service> service, Member member) {
		if (!service) {
			throw std::invalid_argument("service must not be null");
		}
		if (member == nullptr) {
			throw std::invalid_argument("member function must not be null");
		}
		return route<Endpoint>(std::bind_front(member, std::move(service)));
	}

	template <http::route_registration_spec Spec, route_handler H>
	server_builder &route(H &&handler) {
		return route_typed(Spec::verb,
		                   std::string(Spec::path_view()), // our concept guarantees query_constraints is a std::array
		                   std::vector<http::query_constraint_descriptor>(Spec::query_constraints.begin(),
		                                                                  Spec::query_constraints.end()),
		                   make_route_handler(std::forward<H>(handler)));
	}

	/**
	 * we normalize the interceptor using make_interceptor and make_response_interceptor
	 * and wrap the interceptor into a function that calls the ::intercept(...) method
	 * depending on which kind of interceptor it is. This works because they are pushed
	 * into separate vectors so we can normalize into the appropriate type using the
	 * concept as input filter and then output to the correct vector using the method
	 */
	template <int Priority, http::request_interceptor Interceptor>
	server_builder &interceptor(Interceptor &&interceptor_obj) {
		req_interceptors_.push_back(detail::interceptor_definition<detail::type_erased_req_interceptor> {
		    .priority = Priority, .callback = make_interceptor(std::forward<Interceptor>(interceptor_obj))});
		return *this;
	}

	template <int Priority, http::response_interceptor Interceptor>
	server_builder &interceptor(Interceptor &&interceptor_obj) {
		resp_interceptors_.push_back(detail::interceptor_definition<detail::type_erased_resp_interceptor> {
		    .priority = Priority, .callback = make_response_interceptor(std::forward<Interceptor>(interceptor_obj))});
		return *this;
	}

	[[nodiscard]] server build() const;

private:
	template <http::method Verb, http::fixed_string Path, http::query_constraint... QueryConstraints, route_handler H>
	server_builder &route(H &&handler) {
		// this is where the compile time validations happen and end
		// before it is passed off to runtime behavior, i.e. std::vector::push_back(...)
		return route<http::route_spec<Verb, Path, QueryConstraints...>>(std::forward<H>(handler));
	}

	server_builder &route_typed(http::method verb, std::string path,
	                            std::vector<http::query_constraint_descriptor> query_constraints,
	                            http::handler handler) {
		routes_.push_back(detail::route_definition {.verb = verb,
		                                            .path = std::move(path),
		                                            .typed_query_constraints = std::move(query_constraints),
		                                            .callback = std::move(handler)});
		return *this;
	}

	template <route_handler H>
	static http::handler make_route_handler(H &&handler) {
		using fn_type = std::decay_t<H>;
		auto fn = fn_type(std::forward<H>(handler));

		// sync_handler for request& and const request& (rvalue can bind to const request&)
		if constexpr (is_lvalue_sync_route_handler<fn_type>) {
			return http::sync_handler {
			    [fn = std::move(fn)](http::request req) mutable -> http::response { return std::invoke(fn, req); }};
		}
		// sync_handler for request (by value) which needs std::move for zero allocations
		else if constexpr (is_movable_sync_route_handler<fn_type>) {
			return http::sync_handler {[fn = std::move(fn)](http::request req) mutable -> http::response {
				return std::invoke(fn, std::move(req));
			}};
		}
		// async handlers
		else {
			return http::async_handler {
			    [fn = std::move(fn)](http::request req) mutable -> http::awaitable<http::response> {
				    return std::invoke(fn, std::move(req));
			    }};
		}
	}

	template <http::request_interceptor Interceptor>
	static detail::type_erased_req_interceptor make_interceptor(Interceptor &&interceptor) {
		/**
		 * Lambda captures are normally by value so we forward it to maintain its
		 * user semantics via template forwarding. Note that we do not "consume" the
		 * interceptor via std::move, we just reference it.
		 */
		return [interceptor =
		            std::forward<Interceptor>(interceptor)](request &req) mutable -> http::req_interceptor_result {
			using result_t = decltype(interceptor.intercept(req));
			if constexpr (std::is_void_v<result_t>) {
				interceptor.intercept(req);
				return std::nullopt;
			} else {
				return interceptor.intercept(req);
			}
		};
	}

	template <http::response_interceptor Interceptor>
	static detail::type_erased_resp_interceptor make_response_interceptor(Interceptor &&interceptor) {
		return [interceptor = std::forward<Interceptor>(interceptor)](response &resp) mutable -> void {
			interceptor.intercept(resp);
		};
	}

	std::string address_ {"0.0.0.0"};
	std::uint16_t port_ {8080};
	std::size_t workers_ {1};
	std::optional<log::logger> logger_;
	warp::ssl::ssl_config ssl_config_ {};
	std::vector<detail::route_definition> routes_;
	std::vector<job::background_job> jobs_;
	std::vector<detail::interceptor_definition<detail::type_erased_req_interceptor>> req_interceptors_;
	std::vector<detail::interceptor_definition<detail::type_erased_resp_interceptor>> resp_interceptors_;
};

} // namespace warp::server

#pragma once

#include "warp/http/reflected.hpp"
#include "warp/server/server_builder.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace warp::codegen {

// Read annotations from the interface. Overrides need no annotations, and the
// virtual member pointer dispatches through the owner retained by route().
template <typename Interface>
struct interface_routes {
	static void register_routes(server::server_builder &builder, const std::shared_ptr<Interface> &service) {
		static constexpr auto members =
		    std::define_static_array(std::meta::members_of(^^Interface, std::meta::access_context::unprivileged()));
		template for (constexpr auto member : members) {
			template for (constexpr auto annotation : std::define_static_array(std::meta::annotations_of(member))) {
				using endpoint = [:std::meta::remove_cv(std::meta::type_of(annotation)):];
				if constexpr (http::endpoint_spec<endpoint>)
					builder.route<endpoint>(service, &[:member:]);
			}
		}
	}
};

namespace detail {

template <typename... Members>
struct type_list {};

// A noexcept member converts to the corresponding potentially throwing pointer.
// Expand all four result types against the same set of request and service qualifiers.
template <typename Service, typename Request, typename... Result>
using endpoint_member_signatures =
    type_list<Result (Service::*)(Request)..., Result (Service::*)(Request) & ..., Result (Service::*)(Request &&)...,
              Result (Service::*)(Request &&) & ..., Result (Service::*)(const Request &)...,
              Result (Service::*)(const Request &) & ..., Result (Service::*)(const Request &&)...,
              Result (Service::*)(const Request &&) & ..., Result (Service::*)(Request) const...,
              Result (Service::*)(Request) const &..., Result (Service::*)(Request &&) const...,
              Result (Service::*)(Request &&) const &..., Result (Service::*)(const Request &) const...,
              Result (Service::*)(const Request &) const &..., Result (Service::*)(const Request &&) const...,
              Result (Service::*)(const Request &&) const &...>;

template <typename Selector, typename Service, http::endpoint_spec Endpoint>
consteval auto resolve_endpoint_member() {
	using response = typename Endpoint::response_type;
	using mixed = http::handler_result<response>;
	using candidates = endpoint_member_signatures<Service, typename Endpoint::request_type, response, mixed,
	                                              awaitable<response>, awaitable<mixed>>;
	return []<typename... Members>(type_list<Members...>) {
		constexpr std::array matches {Selector::template matches<Members, Service>()...};
		constexpr auto count = std::count(matches.begin(), matches.end(), true);
		static_assert(count > 0, "generated endpoint handler resolution could not find a matching overload");
		static_assert(count <= 1, "generated endpoint handler resolution is ambiguous: multiple overloads match");
		if constexpr (count == 1) {
			constexpr auto index = std::find(matches.begin(), matches.end(), true) - matches.begin();
			using member = std::tuple_element_t<index, std::tuple<Members...>>;
			return Selector::template get<member, Service>();
		}
	}(candidates {});
}

} // namespace detail

template <typename Service, http::endpoint_spec Endpoint, typename Selector>
struct generated_endpoint {
	static void register_route(server::server_builder &builder, const std::shared_ptr<Service> &service) {
		constexpr auto member = detail::resolve_endpoint_member<Selector, Service, Endpoint>();
		builder.route<Endpoint>(service, member);
	}
};

template <typename Service, typename... Endpoints>
class generated_resource {
public:
	explicit generated_resource(std::shared_ptr<Service> service) : service_(std::move(service)) {
		if (!service_) {
			throw std::invalid_argument("service must not be null");
		}
	}

	void register_routes(server::server_builder &builder) const {
		(Endpoints::register_route(builder, service_), ...);
	}

private:
	std::shared_ptr<Service> service_;
};

template <typename... Resources>
void register_resources(server::server_builder &builder, Resources &...resources) {
	(builder.register_resource(resources), ...);
}

} // namespace warp::codegen

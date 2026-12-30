#pragma once

#include "warp/codegen/detail/type_traits.hpp"
#include "warp/http/endpoint.hpp"
#include "warp/server/server_builder.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <tuple>

namespace warp::codegen {

// Keep the original specialization points for existing SDK output.
template <typename T>
struct request_contract_traits;

template <typename T>
struct response_contract_traits;

using http::binding_error;
using http::empty_response_contract;
using http::handler_result;
using http::header_binding;
using http::header_field_binding;
using http::header_member_binding;
using http::header_setter_binding;
using http::json_body;
using http::json_body_binding;
using http::json_body_field_binding;
using http::json_body_member_binding;
using http::json_body_setter_binding;
using http::normalize_handler_response;
using http::optional_header_param;
using http::optional_query_param;
using http::parse_result;
using http::path_binding;
using http::path_field_binding;
using http::path_member_binding;
using http::path_setter_binding;
using http::query_binding;
using http::query_field_binding;
using http::query_member_binding;
using http::query_setter_binding;
using http::request_contract;
using http::request_validator;
using http::required_header_param;
using http::required_path_param;
using http::required_query_param;
using http::serialize_contract_response;
using http::validate_max_length;
using http::validate_max_value;
using http::validate_min_length;
using http::validate_min_value;
using http::validated_request_contract;

template <typename Request, typename... Bindings>
using generated_request_contract = http::request_fields<Request, Bindings...>;

namespace detail {

using http::detail::always_false_type;
using http::detail::make_bad_request;
using http::detail::request_target_binding_error;
using http::detail::status_forbids_body;
using http::detail::to_bad_request_response;
using http::detail::to_error_response;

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

template <typename RequestContract>
parse_result<RequestContract> parse_http_request(const request &req) {
	if (const auto target_error = detail::request_target_binding_error(req); target_error.has_value()) {
		return parse_result<RequestContract>::failure(*target_error);
	}
	return request_contract_traits<RequestContract>::parse(req);
}

template <typename ResponseContract, typename Response>
    requires requires { typename ResponseContract::response_type; } &&
             std::same_as<typename ResponseContract::response_type, std::remove_cvref_t<Response>>
response to_http_response(Response &&typed, unsigned version = 11);

template <typename ResponseContract>
    requires(!std::is_lvalue_reference_v<ResponseContract>)
response to_http_response(ResponseContract &&typed, unsigned version = 11);

template <typename ResponseType>
response to_http_response(handler_result<ResponseType> typed, unsigned version = 11) {
	if (typed.has_raw_response()) {
		return std::move(typed).raw_response();
	}
	return codegen::to_http_response(std::move(typed).typed_response(), version);
}

template <typename ResponseContract, typename ResponseType>
    requires requires { typename ResponseContract::response_type; } &&
             std::same_as<typename ResponseContract::response_type, ResponseType>
response to_http_response(handler_result<ResponseType> typed, unsigned version = 11) {
	if (typed.has_raw_response()) {
		return std::move(typed).raw_response();
	}
	return codegen::to_http_response<ResponseContract>(std::move(typed).typed_response(), version);
}

template <typename ResponseContract>
response to_http_response(const ResponseContract &typed, unsigned version = 11) {
	using traits = response_contract_traits<ResponseContract>;
	return serialize_contract_response<traits>(typed, version);
}

template <typename ResponseContract, typename Response>
    requires requires { typename ResponseContract::response_type; } &&
             std::same_as<typename ResponseContract::response_type, std::remove_cvref_t<Response>>
response to_http_response(Response &&typed, unsigned version) {
	return serialize_contract_response<ResponseContract>(std::forward<Response>(typed), version);
}

template <typename ResponseContract>
    requires(!std::is_lvalue_reference_v<ResponseContract>)
response to_http_response(ResponseContract &&typed, unsigned version) {
	using response_type = std::remove_cvref_t<ResponseContract>;
	using traits = response_contract_traits<response_type>;
	return serialize_contract_response<traits>(std::forward<ResponseContract>(typed), version);
}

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

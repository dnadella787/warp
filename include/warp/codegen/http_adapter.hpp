#pragma once

#include "warp/codegen/detail/type_traits.hpp"
#include "warp/http/endpoint.hpp"
#include "warp/server/server_builder.hpp"

#include <memory>

namespace warp::codegen {

// Keep the original specialization points for existing SDK output.
template <typename T>
struct request_contract_traits;

template <typename T>
struct response_contract_traits;

using http::append_validation_index;
using http::append_validation_path;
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

template <typename Selector, typename Service, typename Signature>
consteval bool member_signature_matches() {
	return Selector::template matches<Signature, Service>();
}

template <typename Selector, typename Service, typename... Signatures>
consteval std::size_t matching_member_signature_count(type_list<Signatures...>) {
	return (static_cast<std::size_t>(member_signature_matches<Selector, Service, Signatures>()) + ... + 0U);
}

template <typename Selector, typename Service, typename Request, typename Signature>
decltype(auto) invoke_matching_member(Service &service, Request &&request, type_list<Signature>) {
	static_assert(member_signature_matches<Selector, Service, Signature>());
	return std::invoke(Selector::template get<Signature, Service>(), service, std::forward<Request>(request));
}

template <typename Selector, typename Service, typename Request, typename Signature, typename... Signatures>
decltype(auto) invoke_matching_member(Service &service, Request &&request, type_list<Signature, Signatures...>) {
	if constexpr (member_signature_matches<Selector, Service, Signature>()) {
		return std::invoke(Selector::template get<Signature, Service>(), service, std::forward<Request>(request));
	} else {
		return invoke_matching_member<Selector>(service, std::forward<Request>(request), type_list<Signatures...> {});
	}
}

template <typename Service, typename Result, typename Request>
using endpoint_member_signatures =
    type_list<Result (Service::*)(Request), Result (Service::*)(Request) &, Result (Service::*)(Request &&),
              Result (Service::*)(Request &&) &, Result (Service::*)(const Request &),
              Result (Service::*)(const Request &) &, Result (Service::*)(const Request &&),
              Result (Service::*)(const Request &&) &, Result (Service::*)(Request) const,
              Result (Service::*)(Request) const &, Result (Service::*)(Request &&) const,
              Result (Service::*)(Request &&) const &, Result (Service::*)(const Request &) const,
              Result (Service::*)(const Request &) const &, Result (Service::*)(const Request &&) const,
              Result (Service::*)(const Request &&) const &>;

template <typename Service, typename Result, typename Request>
using endpoint_member_noexcept_signatures = type_list<
    Result (Service::*)(Request) noexcept, Result (Service::*)(Request) & noexcept,
    Result (Service::*)(Request &&) noexcept, Result (Service::*)(Request &&) & noexcept,
    Result (Service::*)(const Request &) noexcept, Result (Service::*)(const Request &) & noexcept,
    Result (Service::*)(const Request &&) noexcept, Result (Service::*)(const Request &&) & noexcept,
    Result (Service::*)(Request) const noexcept, Result (Service::*)(Request) const & noexcept,
    Result (Service::*)(Request &&) const noexcept, Result (Service::*)(Request &&) const & noexcept,
    Result (Service::*)(const Request &) const noexcept, Result (Service::*)(const Request &) const & noexcept,
    Result (Service::*)(const Request &&) const noexcept, Result (Service::*)(const Request &&) const & noexcept>;

} // namespace detail

template <typename RequestContract>
parse_result<RequestContract> parse_http_request(const request &req) {
	if (const auto target_error = detail::request_target_binding_error(req); target_error.has_value()) {
		return parse_result<RequestContract>::failure(*target_error);
	}
	return request_contract_traits<RequestContract>::parse(req);
}

template <typename T>
struct endpoint_response {
	boost::beast::http::status status {boost::beast::http::status::ok};
	T body;
};

template <>
struct endpoint_response<void> {
	boost::beast::http::status status {boost::beast::http::status::no_content};
};

template <typename ResponseContract, typename Response>
    requires requires { typename ResponseContract::response_type; } &&
             std::same_as<typename ResponseContract::response_type, std::remove_cvref_t<Response>>
response to_http_response(Response &&typed, unsigned version = 11);

template <typename ResponseContract>
    requires(!std::is_lvalue_reference_v<ResponseContract>)
response to_http_response(ResponseContract &&typed, unsigned version = 11);

template <typename T>
response to_http_response(endpoint_response<T> typed, unsigned version = 11) {
	if (detail::status_forbids_body(typed.status)) {
		throw std::invalid_argument("response status must not include a body");
	}
	return response_builder().status(typed.status).version(version).body(boost::json::value_from(typed.body)).build();
}

inline response to_http_response(endpoint_response<void> typed, unsigned version = 11) {
	response resp(typed.status, version);
	return resp;
}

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

template <typename ResponseType, typename Invocable>
awaitable<ResponseType> invoke_user_handler(Invocable &&invocable) {
	using result_type = std::remove_cvref_t<std::invoke_result_t<Invocable>>;
	if constexpr (std::is_same_v<result_type, ResponseType>) {
		co_return std::invoke(std::forward<Invocable>(invocable));
	} else if constexpr (std::is_same_v<result_type, awaitable<ResponseType>>) {
		co_return co_await std::invoke(std::forward<Invocable>(invocable));
	} else {
		static_assert(detail::always_false_type<result_type>,
		              "handler must return ResponseType or warp::awaitable<ResponseType>");
	}
}

template <typename ResponseType, typename RequestType, typename Service, typename Selector>
decltype(auto) invoke_endpoint_handler_overload(Service &service, RequestType &&request) {
	using sync_signatures = detail::endpoint_member_signatures<Service, ResponseType, RequestType>;
	using sync_noexcept_signatures = detail::endpoint_member_noexcept_signatures<Service, ResponseType, RequestType>;
	using async_signatures = detail::endpoint_member_signatures<Service, awaitable<ResponseType>, RequestType>;
	using async_noexcept_signatures =
	    detail::endpoint_member_noexcept_signatures<Service, awaitable<ResponseType>, RequestType>;
	using mixed_sync_signatures =
	    detail::endpoint_member_signatures<Service, handler_result<ResponseType>, RequestType>;
	using mixed_sync_noexcept_signatures =
	    detail::endpoint_member_noexcept_signatures<Service, handler_result<ResponseType>, RequestType>;
	using mixed_async_signatures =
	    detail::endpoint_member_signatures<Service, awaitable<handler_result<ResponseType>>, RequestType>;
	using mixed_async_noexcept_signatures =
	    detail::endpoint_member_noexcept_signatures<Service, awaitable<handler_result<ResponseType>>, RequestType>;

	constexpr auto sync_match_count = detail::matching_member_signature_count<Selector, Service>(sync_signatures {});
	constexpr auto sync_noexcept_match_count =
	    detail::matching_member_signature_count<Selector, Service>(sync_noexcept_signatures {});
	constexpr auto async_match_count = detail::matching_member_signature_count<Selector, Service>(async_signatures {});
	constexpr auto async_noexcept_match_count =
	    detail::matching_member_signature_count<Selector, Service>(async_noexcept_signatures {});
	constexpr auto mixed_sync_match_count =
	    detail::matching_member_signature_count<Selector, Service>(mixed_sync_signatures {});
	constexpr auto mixed_sync_noexcept_match_count =
	    detail::matching_member_signature_count<Selector, Service>(mixed_sync_noexcept_signatures {});
	constexpr auto mixed_async_match_count =
	    detail::matching_member_signature_count<Selector, Service>(mixed_async_signatures {});
	constexpr auto mixed_async_noexcept_match_count =
	    detail::matching_member_signature_count<Selector, Service>(mixed_async_noexcept_signatures {});
	constexpr auto total_match_count =
	    sync_match_count + async_match_count + mixed_sync_match_count + mixed_async_match_count;

	static_assert(total_match_count > 0,
	              "generated endpoint handler resolution could not find an overload matching the endpoint request/"
	              "response contract or warp::codegen::handler_result<ResponseType>");
	static_assert(total_match_count == 1,
	              "generated endpoint handler resolution is ambiguous: multiple overloads match the endpoint request/"
	              "response contract or warp::codegen::handler_result<ResponseType>");

	if constexpr (sync_match_count == 1) {
		if constexpr (sync_noexcept_match_count == 1) {
			return detail::invoke_matching_member<Selector>(service, std::forward<RequestType>(request),
			                                                sync_noexcept_signatures {});
		} else {
			return detail::invoke_matching_member<Selector>(service, std::forward<RequestType>(request),
			                                                sync_signatures {});
		}
	} else if constexpr (async_match_count == 1) {
		if constexpr (async_noexcept_match_count == 1) {
			return detail::invoke_matching_member<Selector>(service, std::forward<RequestType>(request),
			                                                async_noexcept_signatures {});
		} else {
			return detail::invoke_matching_member<Selector>(service, std::forward<RequestType>(request),
			                                                async_signatures {});
		}
	} else if constexpr (mixed_sync_match_count == 1) {
		if constexpr (mixed_sync_noexcept_match_count == 1) {
			return detail::invoke_matching_member<Selector>(service, std::forward<RequestType>(request),
			                                                mixed_sync_noexcept_signatures {});
		} else {
			return detail::invoke_matching_member<Selector>(service, std::forward<RequestType>(request),
			                                                mixed_sync_signatures {});
		}
	} else {
		if constexpr (mixed_async_noexcept_match_count == 1) {
			return detail::invoke_matching_member<Selector>(service, std::forward<RequestType>(request),
			                                                mixed_async_noexcept_signatures {});
		} else {
			return detail::invoke_matching_member<Selector>(service, std::forward<RequestType>(request),
			                                                mixed_async_signatures {});
		}
	}
}

template <typename ResponseType, typename Service, typename HandlerFn, typename RequestType>
concept endpoint_handler = http::detail::endpoint_invocable<HandlerFn, ResponseType, Service &, RequestType>;

template <request_contract RequestContract, typename ResponseType, typename Service, typename MemberFn>
    requires endpoint_handler<ResponseType, Service, MemberFn, typename RequestContract::request_type>
auto bind_endpoint(std::shared_ptr<Service> service, MemberFn member_fn) {
	if (!service) {
		throw std::invalid_argument("service must not be null");
	}
	constexpr auto serialize = [](ResponseType &&value, unsigned version) {
		return codegen::to_http_response(std::move(value), version);
	};
	return http::detail::bind_handler<RequestContract, ResponseType, serialize>(
	    [service = std::move(service), member_fn](typename RequestContract::request_type &&req) mutable {
		    return std::invoke(member_fn, *service, std::move(req));
	    });
}

template <request_contract RequestContract, typename ResponseContract, typename Service, typename Selector>
auto bind_generated_endpoint(std::shared_ptr<Service> service) {
	if (!service) {
		throw std::invalid_argument("service must not be null");
	}
	using request_type = typename RequestContract::request_type;
	using response_type = typename ResponseContract::response_type;
	return http::detail::bind_contract<RequestContract, ResponseContract>(
	    [service = std::move(service)](request_type &&req) {
		    return invoke_endpoint_handler_overload<response_type, request_type, Service, Selector>(*service,
		                                                                                            std::move(req));
	    });
}

template <typename Service, typename Route, request_contract RequestContract, typename ResponseType, auto MemberFn>
struct endpoint_binding {
	static void register_route(server::server_builder &builder, const std::shared_ptr<Service> &service) {
		builder.route<Route>(bind_endpoint<RequestContract, ResponseType>(service, MemberFn));
	}
};

template <typename Service, http::endpoint_spec Endpoint, typename Selector>
struct generated_endpoint {
	static void register_route(server::server_builder &builder, const std::shared_ptr<Service> &service) {
		builder.route<typename Endpoint::route_type>(
		    bind_generated_endpoint<typename Endpoint::request_contract_type, typename Endpoint::response_contract_type,
		                            Service, Selector>(service));
	}
};

template <typename Service, typename Route, request_contract Input, typename Output, typename Selector>
using generated_endpoint_binding = generated_endpoint<Service, http::endpoint<Route, Input, Output>, Selector>;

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

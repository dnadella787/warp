#pragma once

#include "warp/http/endpoint.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace handwritten_items {

namespace http = warp::http;

struct create_request {
	std::int64_t id;
	bool publish;
	std::string x_trace;
	std::string body;
};

struct validate_create {
	using request_type = create_request;

	static std::optional<http::binding_error> validate(const create_request &req) {
		return http::validate_min_value("path parameter", "id", req.id, 1);
	}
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

using create_fields = http::request_fields<create_request, http::path_field_binding<&create_request::id, "id">,
                                           http::query_field_binding<&create_request::publish, "publish">,
                                           http::header_field_binding<&create_request::x_trace, "x-trace">,
                                           http::json_body_field_binding<&create_request::body>>;
using items_create_endpoint_spec =
    http::endpoint<http::route_spec<http::method::post, "/items/{id}", http::required_query<"publish">>,
                   http::validated_request_contract<create_fields, validate_create>,
                   http::response_contract_traits<create_response>>;

struct health_request {};
struct health_response {
	static constexpr unsigned status_code = 204;
};
using items_health_endpoint_spec =
    http::endpoint<http::route_spec<http::method::get, "/health">, http::request_fields<health_request>,
                   http::empty_response_contract<health_response>>;

} // namespace handwritten_items

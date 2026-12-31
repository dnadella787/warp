#pragma once

#include "warp/api.hpp"
#include "warp/http/reflected.hpp"

namespace warp::http {
namespace detail {

consteval method embedded_method(codegen::http_method verb) {
	switch (verb) {
	case codegen::http_method::get:
		return method::get;
	case codegen::http_method::post:
		return method::post;
	case codegen::http_method::put:
		return method::put;
	case codegen::http_method::patch:
		return method::patch;
	case codegen::http_method::delete_:
		return method::delete_;
	}
	throw "Unknown embedded HTTP method";
}

template <typename Api, fixed_string... Name>
struct embedded_operation {
	static constexpr auto &op = Api::contract.operation(Name...);
	using response = typename Api::template response<Name...>;
	using output = std::conditional_t<op.response_body != nullptr, json_response_contract<response, op.status>,
	                                  empty_response_contract<response, op.status>>;

	template <std::size_t I>
	static constexpr auto constraint = op.constraints[I];

	template <std::size_t I>
	using query =
	    basic_query_constraint<binding_name<constraint<I>.name.size>(constraint<I>.name), constraint<I>.presence,
	                           binding_name<constraint<I>.exact_value.size>(constraint<I>.exact_value)>;

	template <std::size_t... I>
	static auto route(std::index_sequence<I...>)
	    -> route_spec<embedded_method(op.method), binding_name<op.path.size>(op.path), query<I>...>;

	using type = endpoint<decltype(route(std::make_index_sequence<op.constraints.size()> {})),
	                      reflected_request<typename Api::template request<Name...>>, output>;
};

} // namespace detail

template <typename Api, fixed_string... Name>
using embedded_endpoint = typename detail::embedded_operation<Api, Name...>::type;

} // namespace warp::http

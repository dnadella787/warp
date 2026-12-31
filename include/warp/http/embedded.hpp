#pragma once

#include "warp/api.hpp"
#include "warp/http/reflected.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <type_traits>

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

// Status belongs to the operation. Keep the contract independent of the lookup spelling.
template <typename Response, unsigned Status, bool HasBody>
struct embedded_output
    : std::conditional_t<HasBody, json_response_contract<Response>, empty_response_contract<Response>> {
	static constexpr unsigned status_code = Status;
};

template <typename Api, fixed_string... Name>
struct embedded_operation {
	static constexpr auto &op = Api::contract.operation(Name...);
	using output = embedded_output<typename Api::template response<Name...>, op.status, op.response_body != nullptr>;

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

// An immediate function's address may be formed during constant evaluation,
// but cannot escape as its result. Probe only otherwise matching overloads.
template <std::meta::info Member>
using runtime_member = std::integral_constant<decltype(&[:Member:]), [] consteval {
	return &[:Member:];
}()>;

template <typename Service, typename Endpoint>
consteval std::meta::info resolve_handler(const codegen::contract_operation &op) {
	using namespace std::meta;
	using request = typename Endpoint::request_type;
	using response = typename Endpoint::response_type;
	using mixed = handler_result<response>;
	// Match declarations exactly. Invocability alone would also accept conversions.
	constexpr std::array inputs {dealias(^^request), ^^const request &, ^^request &&, ^^const request &&};
	constexpr std::array outputs {dealias(^^response), dealias(^^mixed), dealias(^^awaitable<response>),
	                              dealias(^^awaitable<mixed>)};
	info match {};
	bool named = false;
	auto fail = [&](std::string reason) {
		const auto names = "\"" + std::string(op.resource_name) + "\", \"" + std::string(op.name) + "\"";
		codegen::detail::fail(op.span, "handler.resolution",
		                      reason + " for " + names + ", expected api::response<" + names + "> " +
		                          std::string(op.handler_name) + "(api::request<" + names +
		                          ">) or a supported variant");
	};
	for (auto member : members_of(^^Service, access_context::unprivileged())) {
		if (!has_identifier(member) || identifier_of(member) != op.handler_name)
			continue;
		named = true;
		if (!is_function(member) || is_static_member(member) || is_deleted(member) || is_vararg_function(member) ||
		    std::is_volatile_v<Service> || is_volatile(member) || is_rvalue_reference_qualified(member) ||
		    (std::is_const_v<Service> && !is_const(member)))
			continue;
		const auto params = parameters_of(member);
		if (params.size() != 1 || is_explicit_object_parameter(params.front()))
			continue;
		if (!std::ranges::contains(inputs, dealias(type_of(params.front()))) ||
		    !std::ranges::contains(outputs, dealias(return_type_of(member))) ||
		    !can_substitute((^^runtime_member), {reflect_constant(member)}))
			continue;
		if (match != info {})
			fail("ambiguous handler");
		match = member;
	}
	if (match == info {})
		fail(named ? "incompatible handler" : "missing handler");
	return match;
}

} // namespace detail

template <typename Api, fixed_string... Name>
using embedded_endpoint = typename detail::embedded_operation<Api, Name...>::type;

namespace detail {
template <typename Api, fixed_string... Resource>
struct embedded_resource {
	static_assert(sizeof...(Resource) <= 1, "Select one resource per registration");
	static constexpr auto resource = [] consteval -> std::string_view {
		const auto &operations = Api::contract.operations;
		if constexpr (sizeof...(Resource) == 0) {
			const std::string_view name = operations[0].resource_name;
			for (const auto &op : operations)
				if (op.resource_name != name)
					throw std::invalid_argument("multiple resources, use register_resource<Api, \"name\">");
			return name;
		} else {
			const std::string_view name = (Resource.view(), ...);
			for (const auto &op : operations)
				if (op.resource_name == name)
					return name;
			throw std::invalid_argument("unknown resource '" + std::string(name) + "'");
		}
	}();

	template <typename Service>
	static void register_routes(auto &builder, const std::shared_ptr<Service> &service) {
		template for (constexpr auto op : Api::contract.operations) {
			if constexpr (op.resource_name == resource) {
				using endpoint = embedded_endpoint<Api, binding_name<op.resource_name.size>(resource),
				                                   binding_name<op.name.size>(op.name)>;
				constexpr auto handler = resolve_handler<Service, endpoint>(op);
				builder.template route<endpoint>(service, &[:handler:]);
			}
		}
	}
};
} // namespace detail
} // namespace warp::http

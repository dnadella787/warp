#pragma once

#include "warp/codegen/parameter_location.hpp"
#include "warp/http/endpoint.hpp"
#include "warp/json.hpp"

namespace warp::http {

inline constexpr auto path_param = codegen::parameter_location::path;
inline constexpr auto query_param = codegen::parameter_location::query;
inline constexpr auto header_param = codegen::parameter_location::header;

namespace detail {

template <std::size_t Size>
consteval auto binding_name(std::string_view text) {
	char name[Size + 1] {};
	std::ranges::copy(text, name);
	return fixed_string(name);
}

consteval std::optional<codegen::parameter_location> parameter_source(std::meta::info member) {
	const auto sources = std::meta::annotations_of_with_type(member, ^^codegen::parameter_location);
	if (sources.empty()) {
		if (std::meta::identifier_of(member) != "body")
			throw "HTTP request members need a parameter location or must be named body";
		return std::nullopt;
	}
	if (sources.size() != 1)
		throw "Repeated HTTP parameter location";
	return std::meta::extract<codegen::parameter_location>(sources.front());
}

template <std::meta::info Member>
consteval auto member_binding() {
	constexpr auto source = parameter_source(Member);
	constexpr auto pointer = &[:Member:];
	if constexpr (!source) {
		return json_body_field_binding<pointer> {};
	} else {
		constexpr std::string_view wire = warp::detail::reflected_field<Member>().wire_name;
		constexpr auto name = binding_name<wire.size()>(wire);
		if constexpr (source == path_param)
			return path_field_binding<pointer, name> {};
		else if constexpr (source == query_param)
			return query_field_binding<pointer, name> {};
		else
			return header_field_binding<pointer, name> {};
	}
}

template <typename Request>
struct reflected_input {
	using request_type = Request;
	static_assert(std::is_aggregate_v<Request> &&
	                  std::meta::bases_of(^^Request, std::meta::access_context::unprivileged()).empty(),
	              "Reflected HTTP requests must be aggregates without bases");

	// Bind and validate in parameter declaration order, even when body is declared first.
	static constexpr auto members = [] consteval {
		auto fields = std::meta::nonstatic_data_members_of(^^Request, std::meta::access_context::unprivileged());
		auto body = std::ranges::find_if(fields, [](auto member) { return !parameter_source(member); });
		if (body != fields.end())
			std::rotate(body, body + 1, fields.end());
		return std::define_static_array(fields);
	}();

	template <std::size_t... I>
	static auto bindings(std::index_sequence<I...>)
	    -> request_fields<Request, decltype(member_binding<members[I]>())...>;

	using fields = decltype(bindings(std::make_index_sequence<members.size()> {}));

	static constexpr auto constrained = [] consteval {
		std::vector<std::meta::info> checks;
		template for (constexpr auto member : members) {
			constexpr auto field = warp::detail::reflected_field<member>();
			if constexpr (!field.validation.empty() ||
			              warp::detail::has_validation<typename decltype(field)::value_type>())
				checks.push_back(member);
		}
		return std::define_static_array(checks);
	}();

	static std::optional<binding_error> validate(const Request &value) {
		template for (constexpr auto member : constrained) {
			constexpr auto field = warp::detail::reflected_field<member>();
			if (auto error = warp::detail::validate_field(field, value)) {
				constexpr auto source = parameter_source(member);
				if constexpr (source) {
					constexpr auto location = source == path_param    ? "path parameter"
					                          : source == query_param ? "query parameter"
					                                                  : "header";
					return make_validation_error(location, field.wire_name, error->message);
				} else {
					if (error->field_path.empty())
						error->field_path = "body";
					return json_binding_error(*error);
				}
			}
		}
		return std::nullopt;
	}

	using type = std::conditional_t<constrained.empty(), fields, validated_request_contract<fields, reflected_input>>;
};

} // namespace detail

template <typename Request>
    requires std::is_class_v<Request>
using reflected_request = typename detail::reflected_input<Request>::type;

} // namespace warp::http

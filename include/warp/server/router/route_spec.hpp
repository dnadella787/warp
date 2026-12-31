#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <optional>
#include <string_view>

#include "warp/http/http.hpp"
#include "detail/query_ambiguity.hpp"
#include "route_path.hpp"

namespace warp::http {

namespace detail {

[[nodiscard]] constexpr bool route_shape_matches(std::string_view lhs, std::string_view rhs) noexcept {
	if (lhs == "/" || rhs == "/") {
		return lhs == rhs;
	}

	std::size_t lhs_offset = 1;
	std::size_t rhs_offset = 1;
	for (;;) {
		const auto lhs_segment = route_segment_at(lhs, lhs_offset);
		const auto rhs_segment = route_segment_at(rhs, rhs_offset);
		if (lhs_segment.empty() || rhs_segment.empty()) {
			return lhs_segment.empty() && rhs_segment.empty();
		}

		const auto lhs_parameter = is_possible_parameter_segment(lhs_segment);
		const auto rhs_parameter = is_possible_parameter_segment(rhs_segment);
		if (lhs_parameter != rhs_parameter) {
			return false;
		}
		if (!lhs_parameter && lhs_segment != rhs_segment) {
			return false;
		}

		const auto lhs_end = lhs.find('/', lhs_offset);
		const auto rhs_end = rhs.find('/', rhs_offset);
		if ((lhs_end == std::string_view::npos) != (rhs_end == std::string_view::npos)) {
			return false;
		}
		if (lhs_end == std::string_view::npos) {
			return true;
		}
		lhs_offset = lhs_end + 1;
		rhs_offset = rhs_end + 1;
	}
}

/**
 * how to read:
 * - let U := typename std::remove_cvref_t<T>::value_type and U == query_constraint_descriptor
 * - std::tuple_size_v<T> (after stripping T down) must be well defined for T
 */
template <typename T>
concept query_constraint_descriptor_array = requires {
	typename std::remove_cvref_t<T>::value_type;
	std::tuple_size_v<std::remove_cvref_t<T>>;
} && std::same_as<typename std::remove_cvref_t<T>::value_type, query_constraint_descriptor>;

template <typename Spec>
concept route_registration_spec_impl = requires {
	{ Spec::verb } -> std::convertible_to<method>;
	{ Spec::path_view() } -> std::same_as<std::string_view>;
	requires query_constraint_descriptor_array<decltype(Spec::query_constraints)>;
	requires std::tuple_size_v<std::remove_cvref_t<decltype(Spec::query_constraints)>> == Spec::query_constraint_count;
	{ Spec::base_specificity } -> std::convertible_to<std::size_t>;
	{ Spec::query_constraint_count } -> std::convertible_to<std::size_t>;
	{ Spec::required_exact_constraints } -> std::convertible_to<std::size_t>;
	{ Spec::exact_constraint_count } -> std::convertible_to<std::size_t>;
};

template <route_registration_spec_impl Lhs, route_registration_spec_impl Rhs>
[[nodiscard]] consteval bool route_specs_are_ambiguous() {
	if (Lhs::verb != Rhs::verb) {
		return false;
	}
	if (!route_shape_matches(Lhs::path_view(), Rhs::path_view())) {
		return false;
	}
	return query_routes_are_ambiguous(Lhs::query_constraints, Rhs::query_constraints);
}

template <route_registration_spec_impl... Specs>
struct deterministic_route_definitions_helper {
	static constexpr bool value = true;
};

template <route_registration_spec_impl Head, route_registration_spec_impl... Tail>
struct deterministic_route_definitions_helper<Head, Tail...> {
	static constexpr bool value =
	    ((!route_specs_are_ambiguous<Head, Tail>()) && ...) && deterministic_route_definitions_helper<Tail...>::value;
};

} // namespace detail

template <method Verb, fixed_string Path, query_constraint... QueryConstraints>
struct route_spec {
private:
	static constexpr bool validated_ = []() consteval {
		static_cast<void>(route_path<Path>::segment_count);
		static_assert(!detail::has_duplicate_query_constraints<QueryConstraints...>(),
		              "route query constraint names must be unique");
		return true;
	}();

public:
	static constexpr method verb = Verb;
	static constexpr std::size_t query_constraint_count = sizeof...(QueryConstraints);
	static constexpr std::array<query_constraint_descriptor, sizeof...(QueryConstraints)> query_constraints {
	    QueryConstraints::descriptor()...};
	static constexpr std::size_t base_specificity =
	    ((QueryConstraints::descriptor().presence == query_constraint_presence::optional ? 0U : 1U) + ... + 0U);
	static constexpr std::size_t exact_constraint_count =
	    ((QueryConstraints::descriptor().exact_value.has_value() ? 1U : 0U) + ... + 0U);
	static constexpr std::size_t required_exact_constraints =
	    ((QueryConstraints::descriptor().presence == query_constraint_presence::optional ||
	              !QueryConstraints::descriptor().exact_value.has_value()
	          ? 0U
	          : 1U) +
	     ... + 0U);

	[[nodiscard]] static constexpr std::string_view path_view() noexcept {
		static_cast<void>(validated_);
		return Path.view();
	}
};

// external wrapper
template <typename T>
concept route_registration_spec = detail::route_registration_spec_impl<T>;

template <route_registration_spec... Specs>
[[nodiscard]] consteval bool deterministic_route_definitions() {
	return detail::deterministic_route_definitions_helper<Specs...>::value;
}

} // namespace warp::http

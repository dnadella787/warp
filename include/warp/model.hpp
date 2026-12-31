#pragma once

#include "warp/validation.hpp"

#include <algorithm>
#include <array>
#include <meta>

namespace warp {

struct model {};

struct wire_name {
	const char *value;

	template <std::size_t N>
	consteval explicit wire_name(const char (&name)[N]) : value(std::define_static_string(name)) {
		if (std::string_view(name, N - 1).contains('\0')) {
			throw "Warp wire names cannot contain a null byte";
		}
	}
};

struct min_length {
	std::size_t value;
};

struct max_length {
	std::size_t value;
};

template <detail::validated_numeric_type T>
struct minimum {
	T value;
};

template <detail::validated_numeric_type T>
struct maximum {
	T value;
};

namespace detail {

template <typename T>
concept reflected_model = std::is_class_v<T> && !std::meta::annotations_of_with_type(^^T, ^^model).empty();

template <std::meta::info Member>
consteval auto reflected_field() {
	using pointer = decltype(&[:Member:]);
	using storage = typename member_object_pointer_traits<pointer>::value_type;
	using traits = optional_value_traits<storage>;
	using value = typename traits::value_type;
	codegen::json_field_descriptor<!traits::is_optional, pointer> field {nullptr, &[:Member:]};
	auto set_once = [](auto &slot, auto input) {
		if (slot) {
			throw "Repeated Warp field annotation";
		}
		slot = input;
	};
	auto &rules = field.validation;
	template for (constexpr auto annotation : std::define_static_array(std::meta::annotations_of(Member))) {
		constexpr auto type = std::meta::remove_cv(std::meta::type_of(annotation));
		if constexpr (type == ^^wire_name) {
			set_once(field.wire_name, std::meta::extract<wire_name>(annotation).value);
		} else if constexpr (type == ^^min_length) {
			set_once(rules.min_length, std::meta::extract<min_length>(annotation).value);
		} else if constexpr (type == ^^max_length) {
			set_once(rules.max_length, std::meta::extract<max_length>(annotation).value);
		} else if constexpr (std::meta::has_template_arguments(type)) {
			using rule = [:type:];
			if constexpr (std::meta::template_of(type) == ^^minimum) {
				set_once(rules.min, value {std::meta::extract<rule>(annotation).value});
			} else if constexpr (std::meta::template_of(type) == ^^maximum) {
				set_once(rules.max, value {std::meta::extract<rule>(annotation).value});
			}
		}
	}
	if (!field.wire_name) {
		field.wire_name = std::define_static_string(std::meta::identifier_of(Member));
	}
	if constexpr (std::same_as<value, std::string>) {
		if (rules.min_length && rules.max_length && *rules.min_length > *rules.max_length) {
			throw "Warp min_length exceeds max_length";
		}
	} else if constexpr (validated_numeric_type<value>) {
		if (rules.min && rules.max && *rules.min > *rules.max) {
			throw "Warp minimum exceeds maximum";
		}
	}
	return field;
}

consteval auto checked_fields(auto... fields) {
	// Check a copy of the names so the descriptors retain declaration order.
	std::array<std::string_view, sizeof...(fields)> names {fields.wire_name...};
	std::sort(names.begin(), names.end());
	if (std::adjacent_find(names.begin(), names.end()) != names.end()) {
		throw "Duplicate Warp wire name";
	}
	return std::make_tuple(fields...);
}

} // namespace detail

namespace codegen {

template <warp::detail::reflected_model T>
struct json_object_contract<T> {
	static_assert(std::is_aggregate_v<T>, "Warp models must be aggregates");
	static_assert(std::meta::bases_of(^^T, std::meta::access_context::unprivileged()).empty(),
	              "Warp models cannot have base classes");
	static constexpr auto type_name = std::meta::identifier_of(^^T);
	static constexpr auto fields = [] consteval {
		constexpr auto members = std::define_static_array(
		    std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::unprivileged()));
		return [&]<std::size_t... I>(std::index_sequence<I...>) {
			return warp::detail::checked_fields(warp::detail::reflected_field<members[I]>()...);
		}(std::make_index_sequence<members.size()> {});
	}();
};

} // namespace codegen
} // namespace warp

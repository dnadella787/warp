#pragma once

#include "warp/codegen/json_object_contract.hpp"
#include "warp/model.hpp"

#include <array>
#include <cstddef>
#include <meta>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace warp::codegen {
// The generator marks objects that need throwing conversion through enclosing arrays.
struct enum_fields {};
} // namespace warp::codegen

namespace warp::detail {

template <typename T>
concept reflected_enum = std::is_enum_v<T> && !std::meta::annotations_of_with_type(^^T, ^^model).empty();

template <typename T>
inline constexpr bool contains_enum =
    reflected_enum<T> ||
    (std::is_class_v<T> && !std::meta::annotations_of_with_type(^^T, ^^codegen::enum_fields).empty());

template <typename T>
inline constexpr bool contains_enum<std::vector<T>> = contains_enum<T>;

template <reflected_enum T>
inline constexpr auto enum_values = [] consteval {
	constexpr auto members = std::define_static_array(std::meta::enumerators_of(^^T));
	std::array<std::pair<T, std::string_view>, members.size()> values {};
	std::size_t index = 0;
	for (auto member : members) {
		auto names = std::meta::annotations_of_with_type(member, ^^wire_name);
		if (names.size() > 1)
			throw "Repeated Warp wire name";
		auto name = names.empty() ? std::meta::identifier_of(member)
		                          : std::string_view(std::meta::extract<wire_name>(names.front()).value);
		values[index++] = {std::meta::extract<T>(member), name};
	}
	return values;
}();

} // namespace warp::detail

namespace boost::json {

template <warp::detail::reflected_enum T>
    requires(!requires(const value &v) { tag_invoke(try_value_to_tag<T> {}, v); })
T tag_invoke(value_to_tag<T>, const value &input) {
	constexpr auto type = std::meta::identifier_of(^^T);
	const auto *text = input.if_string();
	if (!text)
		throw std::invalid_argument("expected string for " + std::string(type));
	for (const auto &[item, name] : warp::detail::enum_values<T>)
		if (*text == name)
			return item;
	// HTTP binding can expose this diagnostic. Avoid echoing large inputs or splitting UTF-8.
	auto message = "unknown " + std::string(type) + " value";
	if (text->size() <= 64 && text->find('\0') == string::npos)
		message += ": " + std::string(*text);
	throw std::invalid_argument(message);
}

template <warp::detail::reflected_enum T>
void tag_invoke(value_from_tag, value &out, T input) {
	for (const auto &[item, name] : warp::detail::enum_values<T>) {
		if (input == item) {
			out = name;
			return;
		}
	}
	throw std::invalid_argument("invalid " + std::string(std::meta::identifier_of(^^T)) + " value");
}

// Boost's sequence conversion uses try_value_to, which discards the offending wire value.
template <typename T>
    requires warp::detail::contains_enum<T> &&
             (!requires(const value &v) { tag_invoke(try_value_to_tag<std::vector<T>> {}, v); })
std::vector<T> tag_invoke(value_to_tag<std::vector<T>>, const value &input) {
	const auto &items = input.as_array();
	std::vector<T> result;
	result.reserve(items.size());
	for (const auto &item : items)
		result.push_back(value_to<T>(item));
	return result;
}

// Let Boost adapt a user-provided nonthrowing conversion to value_to.
template <warp::detail::reflected_model T>
    requires warp::codegen::json_contract_type<T> &&
             (!requires(const value &v) { tag_invoke(try_value_to_tag<T> {}, v); })
T tag_invoke(value_to_tag<T>, const value &input) {
	return warp::codegen::parse_json_object<T>(input);
}

// A model's own non-template overload takes precedence, including for mutable lvalues.
template <warp::detail::reflected_model T>
void tag_invoke(value_from_tag, value &out, const T &input) {
	warp::codegen::serialize_json_object(out, input);
}

} // namespace boost::json

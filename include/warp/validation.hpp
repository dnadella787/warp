#pragma once

#include "warp/detail/type_traits.hpp"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace warp::detail {

template <typename T>
concept validated_numeric_type = (std::integral<T> || std::floating_point<T>) && !std::same_as<T, bool>;

} // namespace warp::detail

namespace warp::codegen {

template <typename T>
struct json_object_contract;

template <typename T>
struct json_field_validation {
	[[nodiscard]] constexpr bool empty() const noexcept {
		return true;
	}
};

template <>
struct json_field_validation<std::string> {
	std::optional<std::size_t> min_length {};
	std::optional<std::size_t> max_length {};

	[[nodiscard]] constexpr bool empty() const noexcept {
		return !min_length.has_value() && !max_length.has_value();
	}
};

template <warp::detail::validated_numeric_type T>
struct json_field_validation<T> {
	using scalar_type = T;
	std::optional<T> min {};
	std::optional<T> max {};

	[[nodiscard]] constexpr bool empty() const noexcept {
		return !min && !max;
	}
};

// Constraints on an array field apply to each scalar leaf.
template <typename T, typename Allocator>
struct json_field_validation<std::vector<T, Allocator>> : json_field_validation<T> {};

template <bool Required, typename MemberPtr>
struct json_field_descriptor {
	using member_traits = warp::detail::member_object_pointer_traits<MemberPtr>;
	using storage_type = typename member_traits::value_type;
	using value_type = typename warp::detail::optional_value_traits<storage_type>::value_type;
	using validation_type = json_field_validation<value_type>;

	static constexpr bool required = Required;
	static_assert(std::is_member_object_pointer_v<MemberPtr>);
	static_assert(required == !warp::detail::optional_value_traits<storage_type>::is_optional);

	const char *wire_name;
	MemberPtr member;
	validation_type validation {};

	[[nodiscard]] const value_type *get(const typename member_traits::class_type &model) const {
		const auto &field = model.*member;
		if constexpr (required) {
			return &field;
		} else {
			return field ? &*field : nullptr;
		}
	}
};

template <typename MemberPtr>
constexpr auto
make_required_json_field(const char *wire_name, MemberPtr member,
                         typename json_field_descriptor<true, MemberPtr>::validation_type validation = {}) {
	return json_field_descriptor<true, MemberPtr> {wire_name, member, validation};
}

template <typename MemberPtr>
constexpr auto
make_optional_json_field(const char *wire_name, MemberPtr member,
                         typename json_field_descriptor<false, MemberPtr>::validation_type validation = {}) {
	return json_field_descriptor<false, MemberPtr> {wire_name, member, validation};
}

template <typename T>
concept json_contract_type = requires {
	json_object_contract<std::remove_cvref_t<T>>::type_name;
	json_object_contract<std::remove_cvref_t<T>>::fields;
};

} // namespace warp::codegen

namespace warp {

struct validation_error {
	std::string field_path;
	std::string message;
};

namespace detail {

template <validated_numeric_type Value, validated_numeric_type Limit>
std::optional<std::string> check_min(Value value, Limit limit, std::string_view prefix = {}) {
	using common = std::common_type_t<Value, Limit>;
	if (static_cast<common>(value) >= static_cast<common>(limit)) {
		return std::nullopt;
	}
	return std::string(prefix) + "must be >= " + std::to_string(limit);
}

template <validated_numeric_type Value, validated_numeric_type Limit>
std::optional<std::string> check_max(Value value, Limit limit, std::string_view prefix = {}) {
	using common = std::common_type_t<Value, Limit>;
	if (static_cast<common>(value) <= static_cast<common>(limit)) {
		return std::nullopt;
	}
	return std::string(prefix) + "must be <= " + std::to_string(limit);
}

template <validated_numeric_type T>
std::optional<std::string> check_range(T value, std::optional<T> min, std::optional<T> max,
                                       std::string_view prefix = {}) {
	if (min) {
		if (auto message = check_min(value, *min, prefix)) {
			return message;
		}
	}
	return max ? check_max(value, *max, prefix) : std::nullopt;
}

template <typename T, typename Rules>
std::optional<validation_error> validate_scalar(const T &item, const Rules &rules) {
	if constexpr (std::same_as<T, std::string>) {
		if (auto message = check_range(item.size(), rules.min_length, rules.max_length, "length "))
			return validation_error {{}, std::move(*message)};
	} else if constexpr (validated_numeric_type<T>) {
		if (auto message = check_range(item, rules.min, rules.max))
			return validation_error {{}, std::move(*message)};
	} else {
		for (std::size_t i = 0; i < item.size(); ++i) {
			if (auto error = validate_scalar(item[i], rules)) {
				error->field_path.insert(0, "[" + std::to_string(i) + "]");
				return error;
			}
		}
	}
	return std::nullopt;
}

template <typename T>
inline constexpr bool validatable = codegen::json_contract_type<T>;

template <typename T, typename Allocator>
inline constexpr bool validatable<std::vector<T, Allocator>> = validatable<T>;

template <typename T>
consteval bool has_validation() {
	if constexpr (codegen::json_contract_type<T>) {
		return std::apply(
		    [](const auto &...fields) {
			    return ((!fields.validation.empty() ||
			             has_validation<typename std::remove_cvref_t<decltype(fields)>::value_type>()) ||
			            ...);
		    },
		    codegen::json_object_contract<T>::fields);
	} else if constexpr (validatable<T>) {
		return has_validation<typename T::value_type>();
	}
	return false;
}

} // namespace detail

template <typename T>
    requires detail::validatable<T>
[[nodiscard]] std::optional<validation_error> validate(const T &value);

namespace detail {

// Return a path relative to the field. HTTP bindings supply the parameter
// location or JSON root, while model validation prefixes the wire name.
template <typename Field, typename Model>
std::optional<validation_error> validate_field(const Field &field, const Model &value) {
	const auto *item = field.get(value);
	if (!item)
		return std::nullopt;
	const auto &rules = field.validation;
	if constexpr (requires { rules.min_length; } || requires { rules.min; }) {
		if (!rules.empty())
			return validate_scalar(*item, rules);
	} else if constexpr (has_validation<typename Field::value_type>()) {
		return warp::validate(*item);
	}
	return std::nullopt;
}

} // namespace detail

template <typename T>
    requires detail::validatable<T>
[[nodiscard]] std::optional<validation_error> validate(const T &value) {
	if constexpr (!detail::has_validation<T>()) {
		return std::nullopt;
	} else if constexpr (codegen::json_contract_type<T>) {
		std::optional<validation_error> error;
		auto check = [&]<typename Field>(const Field &field) {
			error = detail::validate_field(field, value);
			// Only build the wire path while unwinding a failed traversal.
			if (error) {
				if constexpr (codegen::json_contract_type<typename Field::value_type>)
					error->field_path.insert(0, ".");
				error->field_path.insert(0, field.wire_name);
			}
			return error.has_value();
		};
		std::apply([&](const auto &...fields) { return (check(fields) || ...); },
		           codegen::json_object_contract<T>::fields);
		return error;
	} else {
		for (std::size_t index = 0; index < value.size(); ++index) {
			if (auto error = warp::validate(value[index])) {
				constexpr auto separator = codegen::json_contract_type<typename T::value_type> ? "]." : "]";
				error->field_path.insert(0, "[" + std::to_string(index) + separator);
				return error;
			}
		}
		return std::nullopt;
	}
}

} // namespace warp

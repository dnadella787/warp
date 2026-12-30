#pragma once

#include <optional>

namespace warp::detail {

template <typename T>
struct optional_value_traits {
	static constexpr bool is_optional = false;
	using value_type = T;
};

template <typename T>
struct optional_value_traits<std::optional<T>> {
	static constexpr bool is_optional = true;
	using value_type = T;
};

template <typename MemberPtr>
struct member_object_pointer_traits;

template <typename Class, typename Value>
struct member_object_pointer_traits<Value Class::*> {
	using class_type = Class;
	using value_type = Value;
};

} // namespace warp::detail

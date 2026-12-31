#pragma once

#include <warp/codegen/embedded_yaml.hpp>

namespace embedded_users {
inline constexpr unsigned char yaml[] = {
#embed "users_api.yaml" suffix(, )
    0};

inline constexpr auto endpoint_count = [] consteval {
	const auto spec = warp::codegen::parse_embedded_yaml({yaml, sizeof(yaml) - 1});
	return spec.resources.front().endpoints.size();
}();
} // namespace embedded_users

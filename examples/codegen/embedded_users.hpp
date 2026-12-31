#pragma once

#include <warp/codegen/contract.hpp>

namespace embedded_users {
inline constexpr unsigned char yaml[] = {
#embed "users_api.yaml" suffix(, )
    0};

inline constexpr auto contract = warp::codegen::normalize_embedded_yaml({yaml, sizeof(yaml) - 1});
static_assert(contract.operation("create_user").status == 201);
} // namespace embedded_users

#pragma once

#include <warp/api.hpp>

namespace embedded_users {
inline constexpr unsigned char yaml[] = {
#embed "users_api.yaml" suffix(, )
    0};

using api = warp::api<yaml, sizeof(yaml) - 1>;
inline constexpr auto contract = api::contract;
static_assert(contract.operation("create_user").status == 201);

api::response<"create_user"> create_user(api::request<"create_user"> request);
} // namespace embedded_users

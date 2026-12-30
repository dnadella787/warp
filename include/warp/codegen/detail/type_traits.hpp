#pragma once

#include "warp/http/detail/type_traits.hpp"

namespace warp::codegen::detail {

using http::detail::member_function_traits;
using http::detail::optional_value_traits;

template <typename... Ts>
struct type_list {};

} // namespace warp::codegen::detail

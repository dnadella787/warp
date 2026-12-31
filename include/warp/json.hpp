#pragma once

#include "warp/codegen/json_object_contract.hpp"
#include "warp/model.hpp"

namespace boost::json {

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

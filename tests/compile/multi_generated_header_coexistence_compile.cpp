#include "generated_multi_header_primary_api_resources.hpp"
#include "generated_multi_header_secondary_api_resources.hpp"

#include <type_traits>

namespace primary = generated_multi_header_primary_api;
namespace secondary = generated_multi_header_secondary_api;

namespace {

using primary_health = primary::users_health_endpoint_spec;
using secondary_health = secondary::users_health_endpoint_spec;
static_assert(warp::http::endpoint_spec<primary_health>);
static_assert(warp::http::endpoint_spec<secondary_health>);
static_assert(std::same_as<primary_health::request_type, primary::users_health_request>);
static_assert(std::same_as<secondary_health::request_type, secondary::users_health_request>);
static_assert(std::same_as<primary_health::response_type, primary::users_health_response>);
static_assert(std::same_as<secondary_health::response_type, secondary::users_health_response>);

} // namespace

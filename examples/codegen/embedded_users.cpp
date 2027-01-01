#include "embedded_users.hpp"

#include <utility>

namespace embedded_users {

api::response<"create_user"> users_resource::create_user(api::request<"create_user"> request) {
	api::response<"create_user"> response {.body = {.id = 42, .active = !request.body.name.empty()}};
	if (request.verbose.value_or(false))
		response.body.user = std::move(request.body);
	return response;
}
} // namespace embedded_users

#include "embedded_users.hpp"

namespace embedded_users {

api::response<"create_user"> create_user(api::request<"create_user"> request) {
	return {.body = {.id = 42, .active = !request.body.name.empty()}};
}
} // namespace embedded_users

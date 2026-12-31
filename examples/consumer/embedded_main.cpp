#include "embedded_users.hpp"
#include <warp/json.hpp>

#include <boost/json/serialize.hpp>
#include <iostream>

int main() {
	using embedded_users::api;
	api::request<"create_user"> request {.user_id = "123", .x_trace_id = "abc", .body = {.name = "Ada"}};
	if (auto error = warp::validate(request)) {
		std::cerr << error->field_path << " " << error->message << '\n';
		return 1;
	}
	auto response = embedded_users::users_resource {}.create_user(std::move(request));
	std::cout << boost::json::serialize(boost::json::value_from(response.body)) << '\n';
	return response.body.id == 42 && response.body.active ? 0 : 1;
}

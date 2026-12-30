#include "generated_api_types.hpp"
#include "warp/validation.hpp"

#include <boost/json/parse.hpp>

#include <iostream>

int main() {
	using user = generated_api::users_create_user_request_body;
	const auto parsed = boost::json::value_to<user>(boost::json::parse(R"({"name":"Al"})"));
	if (auto error = warp::validate(parsed)) {
		std::cout << error->field_path << " " << error->message << '\n';
	}

	const user manual {.name = "Alice"};
	if (auto error = warp::validate(manual)) {
		std::cerr << error->field_path << " " << error->message << '\n';
		return 1;
	}
}

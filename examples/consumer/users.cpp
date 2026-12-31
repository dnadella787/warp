#include <warp/json.hpp>

#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>

#include <iostream>
#include <optional>
#include <string>
#include <vector>

struct[[= warp::model {}]] profile {
	[[ = warp::wire_name {"display-name"}, = warp::min_length {3} ]] std::string display_name;
};

struct[[= warp::model {}]] user {
	[[= warp::minimum {1}]] int id;
	std::optional<profile> profile_data;
};

int main() {
	const auto users = boost::json::value_to<std::vector<user>>(
	    boost::json::parse(R"([{"id":1},{"id":2,"profile_data":{"display-name":"Al"}}])"));
	if (auto error = warp::validate(users)) {
		std::cout << error->field_path << " " << error->message << '\n';
	}

	const user alice {.id = 3, .profile_data = profile {"Alice"}};
	if (warp::validate(alice)) {
		return 1;
	}
	std::cout << boost::json::serialize(boost::json::value_from(alice)) << '\n';
}

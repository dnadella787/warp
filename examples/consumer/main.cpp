#include <warp/codegen/embedded_yaml.hpp>
#include <warp/warp.hpp>

#include <iostream>
#include <meta>
#include <string_view>
#include <utility>

inline constexpr unsigned char yaml[] = {
#embed "message.yaml" suffix(, )
    0};

inline constexpr std::string_view message = [] consteval {
	const auto spec = warp::codegen::parse_embedded_yaml({yaml, sizeof(yaml) - 1});
	return std::define_static_string(spec.resources.front().name);
}();

int main() {
	auto body = warp::body_builder().set(std::meta::identifier_of(^^message), message).build();
	std::cout << warp::response::ok(std::move(body)).body() << '\n';
}

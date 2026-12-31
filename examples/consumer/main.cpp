#include <warp/codegen/contract.hpp>
#include <warp/warp.hpp>

#include <iostream>
#include <meta>
#include <string_view>
#include <utility>

inline constexpr unsigned char yaml[] = {
#embed "message.yaml" suffix(, )
    0};

inline constexpr auto contract = warp::codegen::normalize_embedded_yaml({yaml, sizeof(yaml) - 1});
inline constexpr std::string_view message = contract.operation("get_hello").resource_name;

int main() {
	auto body = warp::body_builder().set(std::meta::identifier_of(^^message), message).build();
	std::cout << warp::response::ok(std::move(body)).body() << '\n';
}

#include <warp/warp.hpp>

#include <iostream>
#include <meta>
#include <string_view>
#include <utility>

constexpr char message[] = {
#embed "message.txt"
};

int main() {
	auto body = warp::body_builder()
	                .set(std::meta::identifier_of(^^message), std::string_view(message, sizeof(message)))
	                .build();
	std::cout << warp::response::ok(std::move(body)).body() << '\n';
}

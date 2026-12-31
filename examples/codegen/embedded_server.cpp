#include "embedded_users.hpp"
#include "warp/http/embedded.hpp"
#include "warp/server/server_builder.hpp"

#include <memory>

int main() {
	using embedded_users::api;
	auto server = warp::server::server_builder()
	                  .address("127.0.0.1")
	                  .port(8080)
	                  .register_resource<api>(std::make_shared<embedded_users::users_resource>())
	                  .build();
	server.run();
}

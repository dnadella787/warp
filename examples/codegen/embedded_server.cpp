#include "embedded_users.hpp"
#include "warp/http/embedded.hpp"
#include "warp/server/server_builder.hpp"

int main() {
	using embedded_users::api;
	using create = warp::http::embedded_endpoint<api, "create_user">;
	using health = warp::http::embedded_endpoint<api, "health">;
	auto server = warp::server::server_builder()
	                  .address("127.0.0.1")
	                  .port(8080)
	                  .route<create>(embedded_users::create_user)
	                  .route<health>([](health::request_type) { return health::response_type {}; })
	                  .build();
	server.run();
}

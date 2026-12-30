#include <memory>

#include "generated_api_resources.hpp"
#include "warp/server/server_builder.hpp"

#include "../helpers.cpp"

class users_resource {
public:
	generated_api::users_create_user_request_handler_result create_user(generated_api::users_create_user_request) {
		generated_api::users_create_user_response response;
		response.body.id = 42;
		response.body.active = true;
		return response;
	}

	generated_api::users_health_request_handler_result health(generated_api::users_health_request) {
		return generated_api::users_health_response {};
	}
};

int main() {
	auto service = std::make_shared<users_resource>();

	auto authz_interceptor = example::authz_interceptor {"Bob"};
	auto log_interceptor = example::response_log_interceptor {};

	auto server = warp::server::server_builder()
	                  .address("127.0.0.1")
	                  .port(8080)
	                  .route<generated_api::users_create_user_endpoint_spec>(service, &users_resource::create_user)
	                  .route<generated_api::users_health_endpoint_spec>(service, &users_resource::health)
	                  .interceptor<1>(authz_interceptor)
	                  .interceptor<1>(log_interceptor)
	                  .build();
	server.run();
	return 0;
}
